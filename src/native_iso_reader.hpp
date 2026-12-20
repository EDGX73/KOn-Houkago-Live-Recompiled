#pragma once
#include "native_disc_integrity.hpp"
#include "platform/png.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

// Shared PSP ISO 9660 and CISO v1 (.cso) disc reader for Windows and Android.
// Own implementation: reads raw .iso or compressed .cso directly (no mounting),
// detects unsupported containers (.zip/.7z/.rar/.xdelta/.pbp/ZISO), PS3 HD discs
// (PS3_GAME/), wrong PSP games via PARAM.SFO, and Prometheus-patched executables
// (EBOOT.OLD / BOOT.BIN) so users always get clear, actionable feedback.
namespace kon {

struct IsoFile {
    std::string path;
    std::uint32_t lba = 0;
    std::uint32_t size = 0;
};

struct DiscInspection {
    const IsoFile* std_cpk = nullptr;
    const IsoFile* snd_cpk = nullptr;
    const IsoFile* executable = nullptr; // best of EBOOT.BIN / EBOOT.OLD / BOOT.BIN
    const IsoFile* param_sfo = nullptr;
    std::string param_sfo_bytes;
    std::string disc_id;
    std::string title;
    disc_integrity::DiscKind kind = disc_integrity::DiscKind::English;
};

class DiscImage {
public:
    explicit DiscImage(const std::filesystem::path& path) {
#ifdef _WIN32
        file_ = _wfopen(path.c_str(), L"rb");
#else
        file_ = std::fopen(path.c_str(), "rb");
#endif
        if (!file_) throw std::runtime_error(tr("No se puede abrir la imagen seleccionada.", "The selected image cannot be opened."));
        try {
            init();
        } catch (...) {
            std::fclose(file_);
            file_ = nullptr;
            throw;
        }
    }

#ifndef _WIN32
    explicit DiscImage(int fd) {
        const int copy = dup(fd);
        if (copy < 0) throw std::runtime_error(tr("No se puede abrir la imagen seleccionada.", "The selected image cannot be opened."));
        file_ = fdopen(copy, "rb");
        if (!file_) {
            close(copy);
            throw std::runtime_error(tr("No se puede abrir la imagen seleccionada.", "The selected image cannot be opened."));
        }
        try {
            init();
        } catch (...) {
            std::fclose(file_);
            file_ = nullptr;
            throw;
        }
    }
#endif

    ~DiscImage() {
        if (file_) std::fclose(file_);
    }

    DiscImage(const DiscImage&) = delete;
    DiscImage& operator=(const DiscImage&) = delete;

    bool is_cso() const noexcept { return cso_; }
    const std::vector<IsoFile>& files() const noexcept { return files_; }

    const IsoFile* find(std::string_view path) const {
        for (const auto& f : files_) {
            if (disc_integrity::ascii_iequals(f.path, path)) return &f;
        }
        return nullptr;
    }

    bool has_directory_prefix(std::string_view prefix) const {
        for (const auto& f : files_) {
            if (f.path.size() >= prefix.size()
                && disc_integrity::ascii_iequals(std::string_view(f.path).substr(0, prefix.size()), prefix)) {
                return true;
            }
        }
        return false;
    }

    std::string read_small(const IsoFile& f, std::size_t limit = 65536u) {
        const auto n = std::min<std::size_t>(f.size, limit);
        std::string out(n, '\0');
        if (n) read_virtual(std::uint64_t(f.lba) * 2048u, reinterpret_cast<std::uint8_t*>(out.data()), n);
        return out;
    }

    bool matches_file(const IsoFile& f, const std::filesystem::path& path) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec) || std::filesystem::file_size(path, ec) != f.size) {
            return false;
        }
        std::ifstream disk(path, std::ios::binary);
        if (!disk) return false;
        std::vector<std::uint8_t> a(1u << 20), b(1u << 20);
        std::uint64_t left = f.size, offset = std::uint64_t(f.lba) * 2048u;
        while (left) {
            const auto n = std::size_t(std::min<std::uint64_t>(left, a.size()));
            try {
                read_virtual(offset, a.data(), n);
            } catch (...) {
                return false;
            }
            if (!disk.read(reinterpret_cast<char*>(b.data()), std::streamsize(n))) return false;
            if (std::memcmp(a.data(), b.data(), n) != 0) return false;
            offset += n;
            left -= n;
        }
        return true;
    }

    void extract(const IsoFile& f, const std::filesystem::path& to) {
        std::filesystem::create_directories(to.parent_path());
        std::ofstream out(to, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error(std::string(tr("No se puede escribir ", "Cannot write ")) + to.string());
        std::vector<std::uint8_t> buf(1u << 20);
        std::uint64_t left = f.size, offset = std::uint64_t(f.lba) * 2048u;
        while (left) {
            const auto n = std::size_t(std::min<std::uint64_t>(left, buf.size()));
            read_virtual(offset, buf.data(), n);
            out.write(reinterpret_cast<const char*>(buf.data()), std::streamsize(n));
            offset += n;
            left -= n;
        }
        out.flush();
        if (!out) throw std::runtime_error(std::string(tr("No hay espacio suficiente para ", "Not enough space for ")) + to.string());
    }

    // Inspect the disc layout and give actionable Spanish errors if the file is
    // a PS3 HD ISO, a different PSP game, or missing K-On! PSP files.
    DiscInspection inspect() {
        DiscInspection info;
        if (has_directory_prefix("PS3_GAME/")) {
            std::string ps3_label;
            if (const auto* ps3_sfo = find("PS3_GAME/PARAM.SFO")) {
                const auto raw = read_small(*ps3_sfo);
                const auto id = disc_integrity::read_sfo_string(raw, "TITLE_ID");
                const auto title = disc_integrity::read_sfo_string(raw, "TITLE");
                if (!id.empty()) ps3_label = id;
                if (!title.empty()) ps3_label += (ps3_label.empty() ? "" : " - ") + title;
            }
            throw std::runtime_error(
                std::string(tr("Has seleccionado la versión HD de PlayStation 3", "You selected the PlayStation 3 HD version"))
                + (ps3_label.empty() ? std::string() : " (" + ps3_label + ")")
                + tr(", que NO es compatible con este port.\n\n", ", which is NOT compatible with this port.\n\n")
                + std::string(disc_integrity::compatible_roms_hint()));
        }

        info.param_sfo = find("PSP_GAME/PARAM.SFO");
        if (info.param_sfo) {
            info.param_sfo_bytes = read_small(*info.param_sfo);
            info.disc_id = disc_integrity::read_sfo_string(info.param_sfo_bytes, "DISC_ID");
            info.title = disc_integrity::read_sfo_string(info.param_sfo_bytes, "TITLE");
        }

        info.std_cpk = find("PSP_GAME/USRDIR/std.cpk");
        info.snd_cpk = find("PSP_GAME/USRDIR/snd.cpk");
        info.executable = choose_executable();

        if (!info.std_cpk || !info.snd_cpk || !info.executable ||
            (!info.disc_id.empty() && !disc_integrity::ascii_iequals(info.disc_id, "ULJM05709"))) {
            if (!info.disc_id.empty() && !disc_integrity::ascii_iequals(info.disc_id, "ULJM05709")) {
                throw std::runtime_error(
                    std::string(tr("Esta ISO de PSP corresponde a otro juego (", "This PSP ISO is from another game (")) + info.disc_id
                    + (info.title.empty() ? std::string() : " - " + info.title)
                    + tr("), no a K-On! Houkago Live!! (ULJM05709).\n\n", "), not K-On! Houkago Live!! (ULJM05709).\n\n")
                    + std::string(disc_integrity::compatible_roms_hint()));
            }
            throw std::runtime_error(
                std::string(tr("Esta imagen no es una ISO válida de K-On! Houkago Live!! de PSP "
                "(faltan std.cpk, snd.cpk o EBOOT.BIN).\n\n",
                "This image is not a valid PSP ISO of K-On! Houkago Live!! "
                "(std.cpk, snd.cpk or EBOOT.BIN missing).\n\n"))
                + std::string(disc_integrity::compatible_roms_hint()));
        }

        // Quick header sanity on the chosen executable before spending minutes extracting.
        const auto head = read_small(*info.executable, 16u);
        const bool size_known = disc_integrity::matches_executable_size(info.executable->size);
        const bool header_plausible = disc_integrity::plausible_psp_executable_header(head, info.executable->size);
        if (!size_known && !header_plausible) {
            throw std::runtime_error(
                std::string(tr("El ejecutable (", "The executable (")) + info.executable->path + ", " + std::to_string(info.executable->size)
                + tr(" bytes) no corresponde a K-On! Houkago Live!! de PSP (ULJM05709).\n\n", " bytes) is not from K-On! Houkago Live!! for PSP (ULJM05709).\n\n")
                + std::string(disc_integrity::compatible_roms_hint()));
        }

        if (info.snd_cpk->size < 100u * 1024u * 1024u) {
            throw std::runtime_error(
                std::string(tr("El archivo snd.cpk de esta imagen parece incompleto o dañado (", "The snd.cpk file in this image looks incomplete or damaged ("))
                + std::to_string(info.snd_cpk->size) + tr(" bytes). Vuelve a volcar tu ISO de PSP (ULJM05709).", " bytes). Dump your PSP ISO (ULJM05709) again."));
        }

        info.kind = disc_integrity::classify_disc(info.std_cpk->size, info.param_sfo_bytes);
        return info;
    }

private:
    FILE* file_ = nullptr;
    std::uint64_t raw_size_ = 0;
    bool cso_ = false;
    std::uint64_t cso_total_bytes_ = 0;
    std::uint32_t cso_block_size_ = 2048u;
    std::uint8_t cso_align_ = 0;
    std::vector<std::uint32_t> cso_index_;
    std::uint32_t cached_block_ = 0xFFFFFFFFu;
    std::vector<std::uint8_t> cached_data_;
    std::vector<IsoFile> files_;
    std::uint64_t directory_bytes_ = 0;
    std::size_t directory_count_ = 0;

    static std::uint32_t u32(const std::uint8_t* p) noexcept {
        return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8)
             | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
    }
    static std::uint64_t u64(const std::uint8_t* p) noexcept {
        return std::uint64_t(u32(p)) | (std::uint64_t(u32(p + 4)) << 32);
    }

    static bool seek_raw(FILE* f, std::uint64_t offset) noexcept {
#ifdef _WIN32
        return _fseeki64(f, static_cast<__int64>(offset), SEEK_SET) == 0;
#else
        return fseeko(f, static_cast<off_t>(offset), SEEK_SET) == 0;
#endif
    }

    static std::uint64_t file_length(FILE* f) noexcept {
#ifdef _WIN32
        if (_fseeki64(f, 0, SEEK_END) != 0) return 0;
        const __int64 end = _ftelli64(f);
        _fseeki64(f, 0, SEEK_SET);
        return end > 0 ? static_cast<std::uint64_t>(end) : 0;
#else
        if (fseeko(f, 0, SEEK_END) != 0) return 0;
        const off_t end = ftello(f);
        fseeko(f, 0, SEEK_SET);
        return end > 0 ? static_cast<std::uint64_t>(end) : 0;
#endif
    }

    void read_raw(std::uint64_t offset, std::uint8_t* dst, std::size_t n) {
        if (!seek_raw(file_, offset) || std::fread(dst, 1, n, file_) != n) {
            throw std::runtime_error(tr("La imagen está incompleta o no se pudo leer.", "The image is incomplete or could not be read."));
        }
    }

    void init() {
        raw_size_ = file_length(file_);
        if (raw_size_ < 24u) {
            throw std::runtime_error(
                std::string(tr("El archivo es demasiado pequeño para ser una imagen de PSP.\n\n", "The file is too small to be a PSP image.\n\n"))
                + std::string(disc_integrity::compatible_roms_hint()));
        }
        std::array<std::uint8_t, 24> head{};
        read_raw(0, head.data(), head.size());
        if (const auto msg = disc_integrity::detect_unsupported_container(
                std::string_view(reinterpret_cast<const char*>(head.data()), head.size())); !msg.empty()) {
            throw std::runtime_error(msg);
        }

        if (std::memcmp(head.data(), "CISO", 4) == 0) {
            init_cso(head);
        }

        std::array<std::uint8_t, 2048> pvd{};
        try {
            read_virtual(16u * 2048u, pvd.data(), pvd.size());
        } catch (...) {
            throw std::runtime_error(
                std::string(tr("No es una imagen ISO 9660 / CSO de PSP válida (el archivo está incompleto o tiene otro formato).\n\n", "This is not a valid PSP ISO 9660 / CSO image (the file is incomplete or has another format).\n\n"))
                + std::string(disc_integrity::compatible_roms_hint()));
        }
        if (pvd[0] != 1u || std::memcmp(pvd.data() + 1, "CD001", 5) != 0) {
            throw std::runtime_error(
                std::string(tr("Este archivo no es una imagen de disco ISO 9660 / CSO de PSP.\n\n", "This file is not a PSP ISO 9660 / CSO disc image.\n\n"))
                + std::string(disc_integrity::compatible_roms_hint()));
        }
        walk(u32(pvd.data() + 156 + 2), u32(pvd.data() + 156 + 10), "", 0);
    }

    void init_cso(const std::array<std::uint8_t, 24>& head) {
        const std::uint64_t total_bytes = u64(head.data() + 8);
        const std::uint32_t block_size = u32(head.data() + 16);
        const std::uint8_t version = head[20];
        const std::uint8_t align = head[21];
        if (version > 1u || block_size == 0u || (block_size & (block_size - 1u)) != 0u
            || block_size > (1u << 20) || align > 15u || total_bytes < 17u * 2048u
            || total_bytes > (4ull << 30)) {
            throw std::runtime_error(
                tr("La cabecera CSO (CISO) no es compatible o está dañada. "
                "Descomprime el archivo a .iso estándar y vuelve a intentarlo.",
                "The CSO (CISO) header is not supported or is damaged. "
                "Decompress the file to a standard .iso and try again."));
        }
        const std::uint64_t blocks = (total_bytes + block_size - 1u) / block_size;
        if (blocks == 0u || blocks > 2097152u) {
            throw std::runtime_error(tr("Índice CSO fuera de rango.", "CSO index out of range."));
        }
        const std::size_t index_count = static_cast<std::size_t>(blocks + 1u);
        const std::uint64_t index_bytes = std::uint64_t(index_count) * 4u;
        if (24u + index_bytes > raw_size_) {
            throw std::runtime_error(tr("El archivo .cso está incompleto o truncado.", "The .cso file is incomplete or truncated."));
        }
        std::vector<std::uint8_t> raw_index(static_cast<std::size_t>(index_bytes));
        read_raw(24u, raw_index.data(), raw_index.size());
        cso_index_.resize(index_count);
        std::uint64_t previous=0;
        for (std::size_t i = 0; i < index_count; ++i) {
            cso_index_[i] = u32(raw_index.data() + i * 4u);
            const auto offset=std::uint64_t(cso_index_[i]&0x7fffffffu)<<align;
            if(offset<24u+index_bytes || offset<=previous ||
               offset>raw_size_+(i==blocks?((1ull<<align)-1):0))
                throw std::runtime_error(tr("Índice CSO dañado. Vuelve a generar la imagen desde tu disco de PSP ULJM05709.", "Damaged CSO index. Create the image again from your PSP disc ULJM05709."));
            previous=offset;
        }
        cso_ = true;
        cso_total_bytes_ = total_bytes;
        cso_block_size_ = block_size;
        cso_align_ = align;
    }

    const std::vector<std::uint8_t>& load_cso_block(std::uint32_t block_idx) {
        if (cached_block_ == block_idx) return cached_data_;
        if (std::size_t(block_idx) + 1u >= cso_index_.size()) {
            throw std::runtime_error(tr("Lectura fuera de rango en el archivo .cso.", "Read out of range in the .cso file."));
        }
        const std::uint32_t entry = cso_index_[block_idx];
        const std::uint32_t next_entry = cso_index_[block_idx + 1u];
        const bool plain = (entry & 0x80000000u) != 0u;
        const std::uint64_t pos = std::uint64_t(entry & 0x7FFFFFFFu) << cso_align_;
        const std::uint64_t next_pos = std::uint64_t(next_entry & 0x7FFFFFFFu) << cso_align_;
        const std::uint64_t block_end = std::min<std::uint64_t>(cso_total_bytes_, std::uint64_t(block_idx + 1u) * cso_block_size_);
        const std::size_t expected_len = static_cast<std::size_t>(block_end - std::uint64_t(block_idx) * cso_block_size_);
        if (pos > raw_size_) throw std::runtime_error(tr("Bloque CSO fuera del archivo (CSO truncado).", "CSO block outside the file (truncated CSO)."));
        if (plain) {
            if (pos + expected_len > std::min(raw_size_, next_pos)) throw std::runtime_error(tr("Bloque CSO sin comprimir truncado.", "Truncated uncompressed CSO block."));
            cached_block_ = 0xFFFFFFFFu;
            cached_data_.resize(cso_block_size_, 0);
            read_raw(pos, cached_data_.data(), expected_len);
        } else {
            const std::uint64_t end_pos = std::min<std::uint64_t>(
                raw_size_, next_pos);
            if (end_pos <= pos) throw std::runtime_error(tr("Bloque CSO comprimido vacío.", "Empty compressed CSO block."));
            const std::size_t comp_len = static_cast<std::size_t>(
                std::min<std::uint64_t>(end_pos - pos, std::uint64_t(cso_block_size_) * 2u + 64u));
            std::vector<std::uint8_t> comp(comp_len);
            read_raw(pos, comp.data(), comp_len);
            std::vector<std::uint8_t> dec;
            try {
                dec = kon::platform::png_detail::inflate_raw(comp.data(), comp.size(), cso_block_size_);
            } catch (const std::exception&) {
                throw std::runtime_error(tr("Error al descomprimir un bloque del archivo .cso (archivo dañado).", "A block of the .cso file could not be decompressed (damaged file)."));
            }
            if (dec.size() < expected_len) {
                throw std::runtime_error(tr("Bloque CSO descomprimido incompleto.", "Incomplete decompressed CSO block."));
            }
            cached_data_ = std::move(dec);
            if (cached_data_.size() < cso_block_size_) cached_data_.resize(cso_block_size_, 0);
        }
        cached_block_ = block_idx;
        return cached_data_;
    }

    void read_virtual(std::uint64_t offset, std::uint8_t* dst, std::size_t n) {
        if (!cso_) {
            if (offset > raw_size_ || n > raw_size_ - offset) {
                throw std::runtime_error(tr("La imagen está incompleta.", "The image is incomplete."));
            }
            read_raw(offset, dst, n);
            return;
        }
        if (offset > cso_total_bytes_ || n > cso_total_bytes_ - offset) {
            throw std::runtime_error(tr("La imagen CSO está incompleta.", "The CSO image is incomplete."));
        }
        std::size_t done = 0;
        while (done < n) {
            const std::uint64_t cur = offset + done;
            const auto blk = static_cast<std::uint32_t>(cur / cso_block_size_);
            const std::size_t in_blk = static_cast<std::size_t>(cur % cso_block_size_);
            const std::size_t chunk = std::min<std::size_t>(n - done, cso_block_size_ - in_blk);
            const auto& data = load_cso_block(blk);
            std::memcpy(dst + done, data.data() + in_blk, chunk);
            done += chunk;
        }
    }

    const IsoFile* choose_executable() {
        const IsoFile* eboot = find("PSP_GAME/SYSDIR/EBOOT.BIN");
        const IsoFile* eboot_old = find("PSP_GAME/SYSDIR/EBOOT.OLD");
        const IsoFile* boot = find("PSP_GAME/SYSDIR/BOOT.BIN");
        const IsoFile* candidates[3]{eboot, eboot_old, boot};
        // First pass: prefer exact/zero-padded size match of original encrypted or decrypted ULJM05709 executable.
        // This cleanly skips tiny Prometheus stubs in EBOOT.BIN and picks the real executable in EBOOT.OLD!
        for (const IsoFile* c : candidates) {
            if (c && disc_integrity::matches_executable_size(c->size)) return c;
        }
        // Second pass: prefer a plausible re-signed ~PSP or ELF executable (3..8 MB).
        for (const IsoFile* c : candidates) {
            if (!c) continue;
            const auto head = read_small(*c, 16u);
            if (disc_integrity::plausible_psp_executable_header(head, c->size)) return c;
        }
        return eboot ? eboot : (eboot_old ? eboot_old : boot);
    }

    void walk(std::uint32_t lba, std::uint32_t size, const std::string& prefix, int depth) {
        if (!size) return;
        directory_bytes_+=size;
        if (depth > 16 || ++directory_count_ > 8192 || directory_bytes_ > (64u << 20))
            throw std::runtime_error(tr("Directorio de la imagen no válido. Usa una imagen de PSP ULJM05709 sin dañar.", "Invalid image directory. Use an undamaged PSP image of ULJM05709."));
        std::vector<std::uint8_t> dir((size + 2047u) / 2048u * 2048u);
        read_virtual(std::uint64_t(lba) * 2048u, dir.data(), dir.size());
        for (std::size_t at = 0; at < size;) {
            const unsigned length = dir[at];
            if (!length) {
                at = (at / 2048u + 1u) * 2048u;
                continue;
            }
            if (at + length > dir.size() || length < 34u) break;
            const auto* r = dir.data() + at;
            const unsigned name_length = r[32];
            if (33u + name_length <= length && !(name_length == 1u && (r[33] == 0u || r[33] == 1u))) {
                std::string name(reinterpret_cast<const char*>(r + 33), name_length);
                if (const auto semi = name.find(';'); semi != std::string::npos) name.resize(semi);
                if (!name.empty() && name.back() == '.') name.pop_back();
                if (name.empty() || name=="." || name.find(':')!=std::string::npos ||
                    name.find('\0')!=std::string::npos || name.find("..") != std::string::npos || name.find('/') != std::string::npos
                    || name.find('\\') != std::string::npos) {
                    throw std::runtime_error(tr("Nombre no válido en la imagen.", "Invalid name in the image."));
                }
                const auto path = prefix.empty() ? name : prefix + "/" + name;
                if (r[25] & 2u) walk(u32(r + 2), u32(r + 10), path, depth + 1);
                else {
                    if(files_.size()>=65536)throw std::runtime_error(tr("Demasiados archivos en la imagen de PSP.", "Too many files in the PSP image."));
                    files_.push_back({path, u32(r + 2), u32(r + 10)});
                }
            }
            at += length;
        }
    }
};

} // namespace kon

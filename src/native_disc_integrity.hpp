#pragma once
#include "psprecomp/sha256.hpp"
#include "cpk_index.hpp"
#include "ui_text.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kon::disc_integrity {
struct FileIdentity { const char* path; std::uint64_t size; const char* sha256; };

enum class DiscKind { Japanese, English };

inline const char* compatible_roms_hint() {
    return tr(
    "ROM compatible: ISO o CSO de PSP de K-On! Houkago Live!! (ULJM05709), "
    "japonesa original o parcheada al inglés para PSP (xdelta o instalador de Frain_Breeze). "
    "No sirve la versión HD de PS3 (BLJM60472/NPJB40002).",
        "Compatible ROM: PSP ISO or CSO of K-On! Houkago Live!! (ULJM05709), "
        "original Japanese or patched to English for PSP (xdelta or Frain_Breeze's installer). "
        "The PS3 HD version (BLJM60472/NPJB40002) does not work.");
}

inline bool ascii_iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i]))
            != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

inline std::string normalize_member_path(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (char ch : input) {
        out.push_back(ch == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    while (!out.empty() && (out.front() == '/' || (out.size() >= 2 && out[0] == '.' && out[1] == '/'))) {
        if (out.front() == '/') out.erase(out.begin());
        else out.erase(0, 2);
    }
    return out;
}

// Compare archive/ISO paths case-insensitively, treating '\' and '/' identically
// and ignoring leading '/' or './' (repacked English std.cpk archives often store
// Windows backslashes or relative prefixes in DirName).
inline bool path_iequals(std::string_view a, std::string_view b) {
    return normalize_member_path(a) == normalize_member_path(b);
}

inline bool path_matches_member(std::string_view member, std::string_view sentinel) {
    const auto m = normalize_member_path(member);
    const auto s = normalize_member_path(sentinel);
    if (m == s) return true;
    // Also tolerate CPK repackers that omit a leading "psp_game/" prefix.
    constexpr std::string_view kPrefix = "psp_game/";
    if (s.rfind(kPrefix, 0) == 0) {
        const auto tail = s.substr(kPrefix.size());
        if (m == tail) return true;
        if (m.size() > tail.size() && m[m.size() - tail.size() - 1] == '/'
            && m.compare(m.size() - tail.size(), tail.size(), tail) == 0) return true;
    }
    return false;
}

inline bool ascii_icontains(std::string_view haystack, std::string_view needle) {
    if (needle.empty() || needle.size() > haystack.size()) return false;
    for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        if (ascii_iequals(haystack.substr(i, needle.size()), needle)) return true;
    }
    return false;
}

// Rebuilt ISOs (UMDGen/mkisofs/patchers) may uppercase filenames such as STD.CPK.
// Canonicalize core PSP paths so case-sensitive filesystems (Android/Linux) always
// match ContentMount and the host installer.
inline std::string canonical_iso_path(std::string_view path) {
    static constexpr const char* kCanonical[]{
        "PSP_GAME/USRDIR/std.cpk",
        "PSP_GAME/USRDIR/snd.cpk",
        "PSP_GAME/SYSDIR/EBOOT.BIN",
        "PSP_GAME/SYSDIR/EBOOT.OLD",
        "PSP_GAME/SYSDIR/BOOT.BIN",
        "PSP_GAME/PARAM.SFO"};
    for (const char* expected : kCanonical) {
        if (ascii_iequals(path, expected)) return expected;
    }
    return std::string(path);
}

// Check both length and hash. A leftover std.cpk alone is not an installation.
inline bool matches(const std::filesystem::path& root, const FileIdentity& file) {
    try {
        const auto path = root / file.path;
        return std::filesystem::is_regular_file(path)
            && std::filesystem::file_size(path) == file.size
            && psprecomp::sha256_file(path) == file.sha256;
    } catch (const std::exception&) {
        return false;
    }
}

// Minimal FIPS 180-4 SHA-256 over a memory buffer (zero external dependencies,
// shared between Windows and Android for prefix/zero-pad verification).
inline std::string sha256_bytes(const std::uint8_t* data, std::size_t len) {
    static constexpr std::array<std::uint32_t, 64> kK = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    std::array<std::uint32_t, 8> h = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    auto rotr = [](std::uint32_t x, unsigned n) -> std::uint32_t { return (x >> n) | (x << (32u - n)); };
    auto compress = [&](const std::uint8_t* blk) {
        std::array<std::uint32_t, 64> w{};
        for (int i = 0; i < 16; ++i) {
            w[i] = (std::uint32_t(blk[i * 4]) << 24) | (std::uint32_t(blk[i * 4 + 1]) << 16)
                 | (std::uint32_t(blk[i * 4 + 2]) << 8) | std::uint32_t(blk[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t t1 = hh + S1 + ch + kK[i] + w[i];
            const std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    };
    std::size_t off = 0;
    while (off + 64u <= len) {
        compress(data + off);
        off += 64u;
    }
    std::array<std::uint8_t, 128> pad{};
    const std::size_t rem = len - off;
    if (rem) std::memcpy(pad.data(), data + off, rem);
    pad[rem] = 0x80u;
    const std::size_t pad_len = (rem + 9u <= 64u) ? 64u : 128u;
    const std::uint64_t bit_len = std::uint64_t(len) * 8u;
    for (int i = 0; i < 8; ++i) pad[pad_len - 8u + i] = static_cast<std::uint8_t>((bit_len >> (56 - i * 8)) & 0xFFu);
    compress(pad.data());
    if (pad_len == 128u) compress(pad.data() + 64u);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(64u, '0');
    for (int i = 0; i < 8; ++i) {
        for (int j = 0; j < 8; ++j) out[std::size_t(i * 8 + j)] = kHex[(h[i] >> (28 - j * 4)) & 0xFu];
    }
    return out;
}

// Check exact file identity OR sector-padded version (trailing zero bytes up to
// 4096 bytes added by ISO builders such as UMDGen/PowerISO).
inline bool matches_file_allowing_zero_pad(const std::filesystem::path& path, const FileIdentity& expected) {
    try {
        if (!std::filesystem::is_regular_file(path)) return false;
        const auto size = std::filesystem::file_size(path);
        if (size == expected.size) return psprecomp::sha256_file(path) == expected.sha256;
        if (size < expected.size || size > expected.size + 4096u) return false;
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        std::vector<std::uint8_t> body(static_cast<std::size_t>(expected.size));
        if (!in.read(reinterpret_cast<char*>(body.data()), static_cast<std::streamsize>(body.size()))) return false;
        std::vector<std::uint8_t> tail(static_cast<std::size_t>(size - expected.size));
        if (!in.read(reinterpret_cast<char*>(tail.data()), static_cast<std::streamsize>(tail.size()))) return false;
        for (std::uint8_t b : tail) if (b != 0u) return false;
        return sha256_bytes(body.data(), body.size()) == expected.sha256;
    } catch (const std::exception&) {
        return false;
    }
}

inline constexpr FileIdentity sound{"PSP_GAME/USRDIR/snd.cpk", 624124344u,
    "32463d48ece9a9dccc46fc8428b73d6a4aae62281aad3a5a3ec959b82b41e0ce"};
inline constexpr FileIdentity executable{"PSP_GAME/SYSDIR/EBOOT.BIN", 4019632u,
    "676ce2a0c9caf276e2bf22511fe46dd0cd6cda8d58b57553a8e4029f4addf29d"};
inline constexpr FileIdentity decrypted_executable{"PSP_GAME/SYSDIR/EBOOT.BIN", 4019288u,
    "eda890135ea4aee1a8d0a82b2f00a7159060c58498a6705df7518b36e46b85b1"};
inline constexpr FileIdentity jp_std{"PSP_GAME/USRDIR/std.cpk", 451382528u,
    "f41890e40bf127bba9a357f6828e4d80c7140db5559180b8c55a11633c9e8a08"};
inline constexpr FileIdentity known_en_std{"PSP_GAME/USRDIR/std.cpk", 756264416u,
    "3dfbffced2b4d1eae7ce2969832e04f55332747018f351a176ae984239e37cfe"};

inline bool matches_executable_size(std::uint64_t size) noexcept {
    return (size >= executable.size && size <= executable.size + 4096u)
        || (size >= decrypted_executable.size && size <= decrypted_executable.size + 4096u);
}

inline bool plausible_psp_executable_header(std::string_view head, std::uint64_t size) noexcept {
    if (size < 3u * 1024u * 1024u || size > 8u * 1024u * 1024u || head.size() < 4) return false;
    return std::memcmp(head.data(), "~PSP", 4) == 0 || std::memcmp(head.data(), "\x7F" "ELF", 4) == 0;
}

inline bool matches_executable_file(const std::filesystem::path& path) {
    return matches_file_allowing_zero_pad(path, executable)
        || matches_file_allowing_zero_pad(path, decrypted_executable);
}

inline bool matches_executable(const std::filesystem::path& root) {
    return matches_executable_file(root / "PSP_GAME/SYSDIR/EBOOT.BIN");
}

// Trim trailing sector padding if an executable file matches with zero padding.
inline bool normalize_verified_executable(const std::filesystem::path& source,
                                          const std::filesystem::path& destination) {
    std::uint64_t exact = 0;
    if (matches_file_allowing_zero_pad(source, executable)) exact = executable.size;
    else if (matches_file_allowing_zero_pad(source, decrypted_executable)) exact = decrypted_executable.size;
    else return false;
    std::error_code ec;
    const auto sz = std::filesystem::file_size(source, ec);
    if (ec) return false;
    if (source == destination && sz == exact) return true;
    std::filesystem::create_directories(destination.parent_path());
    std::ifstream in(source, std::ios::binary);
    if (!in) return false;
    std::vector<char> buf(static_cast<std::size_t>(exact));
    if (!in.read(buf.data(), static_cast<std::streamsize>(exact))) return false;
    in.close();
    auto tmp = destination;
    tmp += ".norm";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(buf.data(), static_cast<std::streamsize>(exact));
        out.flush();
        if (!out) {
            out.close();
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    std::filesystem::rename(tmp, destination, ec);
    if (ec) {
        std::error_code cleanup;
        std::filesystem::remove(tmp, cleanup);
        return false;
    }
    return true;
}

// Detect common mistakes (zip/7z/rar archives, xdelta patches, PS3 EBOOT.PBP)
// from the first 16 bytes of a file so the user gets actionable guidance.
inline std::string detect_unsupported_container(std::string_view head) {
    if (head.size() >= 4 && std::memcmp(head.data(), "PK\x03\x04", 4) == 0) {
        return tr("Has seleccionado un archivo .zip sin descomprimir. Descomprime primero el .zip para obtener el archivo .iso o .cso de PSP (ULJM05709) y vuelve a intentarlo.",
            "You chose a .zip file. Extract it first to get the PSP .iso or .cso file (ULJM05709) and try again.");
    }
    if (head.size() >= 6 && std::memcmp(head.data(), "7z\xBC\xAF\x27\x1C", 6) == 0) {
        return tr("Has seleccionado un archivo .7z comprimido. Descomprímelo primero con 7-Zip o WinRAR para obtener el .iso o .cso de PSP (ULJM05709).",
            "You chose a compressed .7z file. Extract it first with 7-Zip or WinRAR to get the PSP .iso or .cso file (ULJM05709).");
    }
    if (head.size() >= 4 && std::memcmp(head.data(), "Rar!", 4) == 0) {
        return tr("Has seleccionado un archivo .rar comprimido. Descomprímelo primero para obtener el archivo .iso o .cso de PSP (ULJM05709).",
            "You chose a compressed .rar file. Extract it first to get the PSP .iso or .cso file (ULJM05709).");
    }
    if (head.size() >= 3 && static_cast<unsigned char>(head[0]) == 0xD6u
        && static_cast<unsigned char>(head[1]) == 0xC3u && static_cast<unsigned char>(head[2]) == 0xC4u) {
        return tr("Has seleccionado un archivo de parche .xdelta, no una ISO del juego. Aplica primero ese parche sobre tu ISO japonesa limpia de PSP (ULJM05709) con xdelta UI y selecciona la ISO resultante.",
            "You chose an .xdelta patch, not an ISO of the game. Apply the patch to your clean Japanese PSP ISO (ULJM05709) with xdelta UI first, then choose the resulting ISO.");
    }
    if (head.size() >= 4 && std::memcmp(head.data(), "\x00" "PBP", 4) == 0) {
        return tr("Has seleccionado un archivo EBOOT.PBP, que no está soportado directamente. Necesitas la imagen de disco .iso o .cso de PSP de K-On! Houkago Live!! (ULJM05709).",
            "You chose an EBOOT.PBP file, which is not supported. You need the PSP .iso or .cso disc image of K-On! Houkago Live!! (ULJM05709).");
    }
    if (head.size() >= 4 && std::memcmp(head.data(), "ZISO", 4) == 0) {
        return tr("Has seleccionado una imagen comprimida ZSO/ZISO (LZ4). Descomprímela a .iso o .cso estándar antes de instalarla.",
            "You chose a compressed ZSO/ZISO (LZ4) image. Convert it to a standard .iso or .cso before installing it.");
    }
    return {};
}

// Parse UTF-8 string fields (such as DISC_ID and TITLE) from PSP/PS3 PARAM.SFO.
inline std::string read_sfo_string(std::string_view sfo, std::string_view key_name) {
    if (sfo.size() < 20 || std::memcmp(sfo.data(), "\x00PSF", 4) != 0) return {};
    auto u16 = [&](std::size_t o) -> std::uint16_t {
        return static_cast<std::uint16_t>(static_cast<unsigned char>(sfo[o])
            | (static_cast<unsigned char>(sfo[o + 1]) << 8));
    };
    auto u32 = [&](std::size_t o) -> std::uint32_t {
        return static_cast<std::uint32_t>(static_cast<unsigned char>(sfo[o]))
            | (static_cast<std::uint32_t>(static_cast<unsigned char>(sfo[o + 1])) << 8)
            | (static_cast<std::uint32_t>(static_cast<unsigned char>(sfo[o + 2])) << 16)
            | (static_cast<std::uint32_t>(static_cast<unsigned char>(sfo[o + 3])) << 24);
    };
    const std::size_t key_table = u32(8), data_table = u32(12), count = u32(16);
    if (count > 256 || 20u + count * 16u > sfo.size() || key_table >= sfo.size() || data_table >= sfo.size()) return {};
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t entry = 20u + i * 16u;
        const std::uint32_t k_rel = u16(entry);
        const std::uint16_t fmt = u16(entry + 2);
        const std::size_t len = u32(entry + 4);
        const std::uint32_t d_rel = u32(entry + 12);
        if (k_rel >= sfo.size() - key_table) continue;
        const std::size_t k_off = key_table + k_rel;
        std::size_t k_end = k_off;
        while (k_end < sfo.size() && sfo[k_end] != '\0') ++k_end;
        if (sfo.substr(k_off, k_end - k_off) != key_name) continue;
        if (fmt != 0x0204u && fmt != 0x0004u) return {};
        if (d_rel >= sfo.size() - data_table) return {};
        const std::size_t d_off = data_table + d_rel;
        const std::size_t avail = std::min(len, sfo.size() - d_off);
        std::size_t d_end = d_off;
        while (d_end < d_off + avail && sfo[d_end] != '\0') ++d_end;
        return std::string(sfo.substr(d_off, d_end - d_off));
    }
    return {};
}

// Structural CPK check: valid header/TOC, minimum entry count, every member span
// inside the file (catches truncation), and required sentinel entries present.
inline bool valid_cpk_archive(const std::filesystem::path& path,
                              std::size_t min_entries,
                              std::initializer_list<const char*> required_members) {
    try {
        if (!std::filesystem::is_regular_file(path)) return false;
        const auto file_size = std::filesystem::file_size(path);
        const auto index = kon::CpkIndex::load(path);
        if (!index || index->size() < min_entries) return false;
        for (const auto& member : index->members()) {
            if (member.offset > file_size || member.size > file_size - member.offset) return false;
        }
        for (const char* sentinel : required_members) {
            const bool found = std::any_of(index->members().begin(), index->members().end(),
                [sentinel](const kon::CpkIndex::Member& member) { return path_matches_member(member.name, sentinel); });
            if (!found) return false;
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

inline bool valid_kon_std_cpk(const std::filesystem::path& path) {
    return valid_cpk_archive(path, 2000u, {
        "PSP_GAME/USRDIR/bind/menu.bin",
        "PSP_GAME/USRDIR/font/KKS_2D.bin",
        "PSP_GAME/USRDIR/font/KKS_SystemWindows.bin"});
}

inline bool valid_kon_snd_cpk(const std::filesystem::path& path) {
    std::error_code ec;
    const auto sz = std::filesystem::file_size(path, ec);
    if (!ec && sz == sound.size && psprecomp::sha256_file(path) == sound.sha256) return true;
    return valid_cpk_archive(path, 1000u, {
        "PSP_GAME/USRDIR/sound/bgm/bgm00.at3",
        "PSP_GAME/USRDIR/sound/bgm/bgm02.at3",
        "PSP_GAME/USRDIR/sound/bgm/bgm03.at3"});
}

// Original Japanese disc has the exact original std.cpk size and Japanese PARAM.SFO.
// Any English translation patch (custom installer options or xdelta revisions)
// repacks std.cpk and/or changes PARAM.SFO while preserving ULJM05709 EBOOT.BIN and snd.cpk.
inline DiscKind classify_disc(std::uint64_t std_size, std::string_view param_sfo = {}) {
    if (std_size == jp_std.size && !ascii_icontains(param_sfo, "After School")) {
        return DiscKind::Japanese;
    }
    return DiscKind::English;
}

inline const char* disc_folder(DiscKind kind) noexcept {
    return kind == DiscKind::Japanese ? "jp" : "en";
}

inline const char* disc_language(DiscKind kind) noexcept {
    return kind == DiscKind::Japanese ? "ja" : "en";
}

inline const char* disc_label(DiscKind kind) noexcept {
    return kind == DiscKind::Japanese ? tr("japonesa", "Japanese") : tr("inglesa", "English");
}

inline std::string describe_disc_problem(const std::filesystem::path& root, DiscKind kind, bool allow_resigned_eboot = false) {
    const auto eboot_path = root / "PSP_GAME/SYSDIR/EBOOT.BIN";
    bool exec_ok = matches_executable_file(eboot_path);
    if (!exec_ok && allow_resigned_eboot && std::filesystem::is_regular_file(eboot_path)) {
        std::ifstream in(eboot_path, std::ios::binary);
        char head[4]{};
        if (in.read(head, 4) && plausible_psp_executable_header(std::string_view(head, 4), std::filesystem::file_size(eboot_path))) {
            exec_ok = true;
        }
    }
    if (!exec_ok) {
        return tr("El EBOOT.BIN de esta ISO no coincide con K-On! Houkago Live!! de PSP (ULJM05709). "
               "Si usas un parche inglés, aplícalo sobre una ISO japonesa limpia de PSP (ULJM05709) con la versión PSP del parche de Frain_Breeze (no la versión HD de PS3).",
               "The EBOOT.BIN in this ISO does not match K-On! Houkago Live!! for PSP (ULJM05709). "
               "If you use an English patch, apply the PSP version of Frain_Breeze's patch (not the PS3 HD one) to a clean Japanese PSP ISO (ULJM05709).");
    }
    if (!valid_kon_snd_cpk(root / "PSP_GAME/USRDIR/snd.cpk")) {
        return tr("snd.cpk no es un archivo de sonido válido de K-On! Houkago Live!! (ULJM05709): la ISO está dañada o incompleta. Vuelve a volcar tu ISO de PSP.",
            "snd.cpk is not a valid sound file of K-On! Houkago Live!! (ULJM05709): the ISO is damaged or incomplete. Dump your PSP disc again.");
    }
    if (kind == DiscKind::Japanese) {
        if (!matches(root, jp_std) && !valid_kon_std_cpk(root / "PSP_GAME/USRDIR/std.cpk")) {
            return tr("std.cpk no coincide con el disco japonés original ULJM05709 (ISO dañada o incompleta). Vuelve a volcar tu ISO de PSP.",
            "std.cpk does not match the original Japanese disc ULJM05709 (damaged or incomplete ISO). Dump your PSP disc again.");
        }
    } else {
        if (!valid_kon_std_cpk(root / "PSP_GAME/USRDIR/std.cpk")) {
            return tr("std.cpk no es un archivo CPK válido de K-On! Houkago Live!! (ISO dañada, truncada o de otra versión). "
                   "Asegúrate de usar la ISO de PSP ULJM05709 (no la versión HD de PS3) y de que el parcheador haya terminado sin cortes.",
                   "std.cpk is not a valid CPK file of K-On! Houkago Live!! (damaged, truncated or different version). "
                   "Use the PSP ISO ULJM05709 (not the PS3 HD version) and check that the patcher finished without interruptions.");
        }
    }
    return {};
}

inline bool valid_disc(const std::filesystem::path& root, DiscKind kind) {
    return describe_disc_problem(root, kind, false).empty();
}

// Publish verified staging without deleting the old extraction first. This also
// handles jp/ containing only the sound bank after an English-only installation.
inline void publish(const std::filesystem::path& staging,const std::filesystem::path& target){
    namespace fs=std::filesystem;
    if(!fs::exists(staging))throw std::runtime_error(tr("Falta la extracción preparada","The prepared extraction is missing"));
    auto backup=target;
    backup+=".previous-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const bool previous=fs::exists(target);
    if(previous)fs::rename(target,backup);
    try{fs::rename(staging,target);}
    catch(...){if(previous){std::error_code rb;fs::rename(backup,target,rb);}throw;}
    if(previous){std::error_code cleanup;fs::remove_all(backup,cleanup);}
}
}

#include "native_disc_integrity.hpp"
#include "native_iso_reader.hpp"
#include "test_directory.hpp"
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void push_be16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}
void push_be32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<std::uint8_t>((v >> s) & 0xFFu));
}
void push_be64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int s = 56; s >= 0; s -= 8) out.push_back(static_cast<std::uint8_t>((v >> s) & 0xFFu));
}
void push_le64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFu));
}

// Build a minimal valid @UTF table with per-row columns (storage 0x50).
struct UtfCol { const char* name; std::uint8_t type; };
std::vector<std::uint8_t> make_utf_table(const char* table_name,
                                         const std::vector<UtfCol>& cols,
                                         const std::vector<std::vector<std::pair<std::uint64_t, std::string>>>& rows) {
    std::vector<std::uint8_t> strings;
    auto add_str = [&](const std::string& s) -> std::uint32_t {
        const auto off = static_cast<std::uint32_t>(strings.size());
        strings.insert(strings.end(), s.begin(), s.end());
        strings.push_back(0);
        return off;
    };
    const auto table_name_off = add_str(table_name);
    std::vector<std::uint32_t> col_name_offs;
    for (const auto& c : cols) col_name_offs.push_back(add_str(c.name));

    std::vector<std::uint8_t> row_bytes;
    std::uint16_t row_size = 0;
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const auto start = row_bytes.size();
        for (std::size_t c = 0; c < cols.size(); ++c) {
            if (cols[c].type == 6) {
                push_be64(row_bytes, rows[r][c].first);
            } else if (cols[c].type == 4) {
                push_be32(row_bytes, static_cast<std::uint32_t>(rows[r][c].first));
            } else if (cols[c].type == 10) {
                push_be32(row_bytes, add_str(rows[r][c].second));
            }
        }
        if (r == 0) row_size = static_cast<std::uint16_t>(row_bytes.size() - start);
    }

    std::vector<std::uint8_t> schema;
    for (std::size_t c = 0; c < cols.size(); ++c) {
        schema.push_back(static_cast<std::uint8_t>(0x50u | (cols[c].type & 0x0Fu)));
        push_be32(schema, col_name_offs[c]);
    }
    const std::uint32_t row_off = static_cast<std::uint32_t>(24 + schema.size());
    const std::uint32_t str_off = row_off + static_cast<std::uint32_t>(row_bytes.size());
    const std::uint32_t blob_off = str_off + static_cast<std::uint32_t>(strings.size());

    std::vector<std::uint8_t> out;
    out.insert(out.end(), {'@', 'U', 'T', 'F'});
    push_be32(out, blob_off);
    push_be32(out, row_off);
    push_be32(out, str_off);
    push_be32(out, blob_off);
    push_be32(out, table_name_off);
    push_be16(out, static_cast<std::uint16_t>(cols.size()));
    push_be16(out, row_size);
    push_be32(out, static_cast<std::uint32_t>(rows.size()));
    out.insert(out.end(), schema.begin(), schema.end());
    out.insert(out.end(), row_bytes.begin(), row_bytes.end());
    out.insert(out.end(), strings.begin(), strings.end());
    return out;
}

void write_packet(std::vector<std::uint8_t>& buf, std::size_t offset, const char* magic, const std::vector<std::uint8_t>& payload) {
    if (buf.size() < offset + 16 + payload.size()) buf.resize(offset + 16 + payload.size(), 0);
    std::memcpy(buf.data() + offset, magic, 4);
    std::vector<std::uint8_t> len;
    push_le64(len, payload.size());
    std::memcpy(buf.data() + offset + 8, len.data(), 8);
    std::memcpy(buf.data() + offset + 16, payload.data(), payload.size());
}

std::vector<std::uint8_t> make_synthetic_cpk(std::uint64_t member_size, bool wrapped_offset=false) {
    constexpr std::uint64_t kTocOffset = 256;
    constexpr std::uint64_t kContentOffset = 1024;
    const auto header_tbl = make_utf_table("CpkHeader",
        {{"TocOffset", 6}, {"ContentOffset", 6}},
        {{{kTocOffset, ""}, {kContentOffset, ""}}});
    const auto toc_tbl = make_utf_table("CpkTocInfo",
        {{"DirName", 10}, {"FileName", 10}, {"FileOffset", 6}, {"FileSize", 4}},
        {
            {{0, "PSP_GAME\\USRDIR\\bind"}, {0, "menu.bin"}, {wrapped_offset ? UINT64_MAX : kContentOffset - kTocOffset, ""}, {member_size, ""}},
            {{0, "PSP_GAME/USRDIR/font"}, {0, "KKS_2D.bin"}, {kContentOffset - kTocOffset + member_size, ""}, {member_size, ""}},
        });
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(kContentOffset + member_size * 2), 0);
    write_packet(buf, 0, "CPK ", header_tbl);
    write_packet(buf, static_cast<std::size_t>(kTocOffset), "TOC ", toc_tbl);
    return buf;
}
} // namespace

int main(int argc,char** argv){
    namespace fs=std::filesystem;
    using namespace kon::disc_integrity;
    if(argc>1){
        for(int i=1;i<argc;++i){
            kon::DiscImage image{fs::path(argv[i])};
            const auto info=image.inspect();
            const auto installed=fs::path("analysis/extracted")/disc_folder(info.kind);
            if(!image.matches_file(*info.std_cpk,installed/"PSP_GAME/USRDIR/std.cpk") ||
               !image.matches_file(*info.snd_cpk,fs::path("analysis/extracted/jp")/sound.path) ||
               !image.matches_file(*info.executable,installed/executable.path) ||
               !valid_disc(installed,info.kind))return 1;
            std::cout<<"MATCH "<<disc_language(info.kind)<<" "<<info.disc_id
                     <<" executable, graphics and sound\n";
        }
        return 0;
    }
    const kon::test::TestDirectory fixture;
    const auto& root = fixture.path();
    const auto check=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("disc validation: ")+what);};
    {
        const FileIdentity file{"asset.bin",3,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"};
        check(!matches(root,file),"missing");
        {std::ofstream out(root/file.path,std::ios::binary);out<<"abc";}
        check(matches(root,file),"valid");
        {std::ofstream out(root/file.path,std::ios::binary);out<<"abd";}
        check(!matches(root,file),"same-size corrupt");
        {std::ofstream out(root/file.path,std::ios::binary);out<<"ab";}
        check(!matches(root,file),"truncated");
        fs::remove(root/file.path);fs::create_directory(root/file.path);
        check(!matches(root,file),"directory");

        const auto previous=root/"jp",staging=root/"jp.instalando";
        fs::create_directories(previous);fs::create_directories(staging);
        {std::ofstream(previous/"shared-sound")<<"old";std::ofstream(staging/"std.cpk")<<"new";}
        publish(staging,previous);
        check(fs::is_regular_file(previous/"std.cpk") && !fs::exists(staging),"publish");
        bool missing=false;try{publish(staging,previous);}catch(const std::exception&){missing=true;}
        check(missing && fs::is_regular_file(previous/"std.cpk"),"publish missing staging");

        // Canonical paths & disc classification (Issue #1: any English translation variant)
        check(canonical_iso_path("PSP_GAME/USRDIR/STD.CPK")=="PSP_GAME/USRDIR/std.cpk","canonical std.cpk");
        check(canonical_iso_path("psp_game/usrdir/snd.cpk")=="PSP_GAME/USRDIR/snd.cpk","canonical snd.cpk");
        check(canonical_iso_path("psp_game/sysdir/eboot.bin")=="PSP_GAME/SYSDIR/EBOOT.BIN","canonical eboot");
        check(matches_executable_size(executable.size),"encrypted eboot size");
        check(matches_executable_size(decrypted_executable.size),"decrypted eboot size");
        check(!matches_executable_size(12345u),"bogus eboot size");
        check(classify_disc(jp_std.size,"K-On JP") == DiscKind::Japanese,"jp disc");
        check(classify_disc(jp_std.size,"K-On! After School LIVE!!") == DiscKind::English,"same-size en disc");
        check(classify_disc(known_en_std.size,"") == DiscKind::English,"known en disc");
        check(classify_disc(712345678u,"") == DiscKind::English,"custom xdelta/installer en disc");

        // Structural CPK verification: valid, truncated, missing sentinel, corrupt
        const auto cpk_path = root / "test_std.cpk";
        auto cpk = make_synthetic_cpk(64);
        {std::ofstream out(cpk_path,std::ios::binary);out.write(reinterpret_cast<const char*>(cpk.data()),std::streamsize(cpk.size()));}
        check(valid_cpk_archive(cpk_path, 2, {"PSP_GAME/USRDIR/bind/menu.bin","PSP_GAME/USRDIR/font/KKS_2D.bin"}),"valid cpk");
        check(!valid_cpk_archive(cpk_path, 3, {"PSP_GAME/USRDIR/bind/menu.bin"}),"min entries check");
        check(!valid_cpk_archive(cpk_path, 2, {"PSP_GAME/USRDIR/font/MISSING.bin"}),"missing sentinel");
        const auto wrapped=make_synthetic_cpk(64,true);
        {std::ofstream out(cpk_path,std::ios::binary);out.write(reinterpret_cast<const char*>(wrapped.data()),std::streamsize(wrapped.size()));}
        check(!kon::CpkIndex::load(cpk_path),"CPK member offset wrapped into archive header");

        // Truncate by 1 byte -> member extends beyond file size
        cpk.pop_back();
        {std::ofstream out(cpk_path,std::ios::binary|std::ios::trunc);out.write(reinterpret_cast<const char*>(cpk.data()),std::streamsize(cpk.size()));}
        check(!valid_cpk_archive(cpk_path, 2, {"PSP_GAME/USRDIR/bind/menu.bin"}),"truncated cpk");

        // Non-CPK garbage
        {std::ofstream out(cpk_path,std::ios::binary|std::ios::trunc);out<<"NOT A CPK ARCHIVE";}
        check(!valid_cpk_archive(cpk_path, 1, {}),"non-cpk garbage");

        // Inline SHA-256 + zero-padded file check
        check(sha256_bytes(reinterpret_cast<const std::uint8_t*>("abc"), 3) == file.sha256, "sha256_bytes abc");
        const auto pad_path = root / "padded.bin";
        {
            std::ofstream out(pad_path, std::ios::binary);
            out.write("abc", 3);
            std::string zeros(2045, '\0');
            out.write(zeros.data(), std::streamsize(zeros.size()));
        }
        check(matches_file_allowing_zero_pad(pad_path, file), "zero-padded match");
        {
            std::ofstream out(pad_path, std::ios::binary | std::ios::app);
            out.put('\x01');
        }
        check(!matches_file_allowing_zero_pad(pad_path, file), "non-zero tail rejected");

        // Path normalization & relative CPK prefixes
        check(path_matches_member("./PSP_GAME\\USRDIR\\bind\\menu.bin", "PSP_GAME/USRDIR/bind/menu.bin"), "dot-slash backslash cpk");
        check(path_matches_member("USRDIR/font/KKS_2D.bin", "PSP_GAME/USRDIR/font/KKS_2D.bin"), "omitted PSP_GAME prefix");

        // Unsupported container diagnostics (.zip, .7z, .rar, .xdelta, .pbp, ZISO)
        check(detect_unsupported_container(std::string_view("PK\x03\x04\x14\x00", 6)).find(".zip") != std::string::npos, "zip detect");
        check(detect_unsupported_container(std::string_view("7z\xBC\xAF\x27\x1C", 6)).find(".7z") != std::string::npos, "7z detect");
        check(detect_unsupported_container(std::string_view("Rar!\x1A\x07", 6)).find(".rar") != std::string::npos, "rar detect");
        check(detect_unsupported_container(std::string_view("\xD6\xC3\xC4\x00", 4)).find(".xdelta") != std::string::npos, "xdelta detect");
        check(detect_unsupported_container(std::string_view("\x00PBP\x00\x00", 6)).find("PBP") != std::string::npos, "pbp detect");
        check(detect_unsupported_container(std::string_view("ZISO\x00\x00", 6)).find("ZSO") != std::string::npos, "ziso detect");
        check(detect_unsupported_container(std::string_view("CISO\x18\x00", 6)).empty(), "ciso allowed");

        // Synthetic PARAM.SFO parser
        auto make_sfo = [](const std::vector<std::pair<std::string, std::string>>& kv) {
            std::string keys, vals;
            std::vector<std::uint16_t> k_offs;
            std::vector<std::uint32_t> d_offs, d_lens;
            for (const auto& [k, v] : kv) {
                k_offs.push_back(static_cast<std::uint16_t>(keys.size()));
                keys.append(k); keys.push_back('\0');
                d_offs.push_back(static_cast<std::uint32_t>(vals.size()));
                d_lens.push_back(static_cast<std::uint32_t>(v.size() + 1));
                vals.append(v); vals.push_back('\0');
            }
            const std::uint32_t key_tbl = 20u + static_cast<std::uint32_t>(kv.size()) * 16u;
            const std::uint32_t data_tbl = key_tbl + static_cast<std::uint32_t>(keys.size());
            std::string out(data_tbl + vals.size(), '\0');
            std::memcpy(out.data(), "\x00PSF\x01\x01\x00\x00", 8);
            auto put32 = [&](std::size_t o, std::uint32_t v) { std::memcpy(out.data() + o, &v, 4); };
            auto put16 = [&](std::size_t o, std::uint16_t v) { std::memcpy(out.data() + o, &v, 2); };
            put32(8, key_tbl); put32(12, data_tbl); put32(16, static_cast<std::uint32_t>(kv.size()));
            for (std::size_t i = 0; i < kv.size(); ++i) {
                const std::size_t e = 20u + i * 16u;
                put16(e, k_offs[i]); put16(e + 2, 0x0204u);
                put32(e + 4, d_lens[i]); put32(e + 8, d_lens[i]); put32(e + 12, d_offs[i]);
            }
            std::memcpy(out.data() + key_tbl, keys.data(), keys.size());
            std::memcpy(out.data() + data_tbl, vals.data(), vals.size());
            return out;
        };
        const auto sfo_en = make_sfo({{"DISC_ID", "ULJM05709"}, {"TITLE", "K-On! After School LIVE!!"}});
        check(read_sfo_string(sfo_en, "DISC_ID") == "ULJM05709", "sfo DISC_ID");
        check(read_sfo_string(sfo_en, "TITLE") == "K-On! After School LIVE!!", "sfo TITLE");

        // Helper to build a tiny valid ISO 9660 disc image in memory
        struct SynthFile { std::string dir1, dir2, name; std::string data; std::uint32_t fake_size = 0; };
        auto build_iso = [](const std::string& top_dir, const std::vector<SynthFile>& files) {
            // Sectors: 0..15 empty, 16 PVD, 17 root dir, 18 top_dir, 19 subdirs..., then file data
            std::vector<std::uint8_t> iso(24u * 2048u, 0);
            auto put32le = [&](std::size_t o, std::uint32_t v) { std::memcpy(iso.data() + o, &v, 4); };
            auto append_rec = [&](std::size_t sector, std::size_t& off, const std::string& name, std::uint32_t lba, std::uint32_t sz, bool is_dir) {
                const std::size_t len = (33u + name.size() + 1u) & ~std::size_t(1u);
                std::size_t base = sector * 2048u + off;
                iso[base] = static_cast<std::uint8_t>(len);
                put32le(base + 2, lba);
                put32le(base + 10, sz);
                iso[base + 25] = is_dir ? 2u : 0u;
                iso[base + 32] = static_cast<std::uint8_t>(name.size());
                std::memcpy(iso.data() + base + 33, name.data(), name.size());
                off += len;
            };
            // PVD at sector 16
            iso[16u * 2048u] = 1u;
            std::memcpy(iso.data() + 16u * 2048u + 1, "CD001\x01", 6);
            put32le(16u * 2048u + 156 + 2, 17u);
            put32le(16u * 2048u + 156 + 10, 2048u);
            // Root dir (sector 17) -> top_dir at sector 18
            std::size_t r_off = 0;
            append_rec(17, r_off, top_dir, 18, 2048, true);
            std::size_t top_off = 0, usr_off = 0, sys_off = 0;
            append_rec(18, top_off, "USRDIR", 19, 2048, true);
            append_rec(18, top_off, "SYSDIR", 20, 2048, true);
            std::uint32_t next_lba = 21;
            for (const auto& f : files) {
                const std::uint32_t lba = next_lba;
                const std::size_t sectors = std::max<std::size_t>(1u, (f.data.size() + 2047u) / 2048u);
                if (iso.size() < std::size_t(lba + sectors) * 2048u) iso.resize(std::size_t(lba + sectors) * 2048u, 0);
                if (!f.data.empty()) std::memcpy(iso.data() + std::size_t(lba) * 2048u, f.data.data(), f.data.size());
                next_lba += static_cast<std::uint32_t>(sectors);
                const std::uint32_t reported_sz = f.fake_size ? f.fake_size : static_cast<std::uint32_t>(f.data.size());
                if (f.dir2 == "USRDIR") append_rec(19, usr_off, f.name + ";1", lba, reported_sz, false);
                else if (f.dir2 == "SYSDIR") append_rec(20, sys_off, f.name + ";1", lba, reported_sz, false);
                else append_rec(18, top_off, f.name + ";1", lba, reported_sz, false);
            }
            return iso;
        };

        // 1) PS3 HD ISO detection
        {
            const auto ps3_sfo = make_sfo({{"TITLE_ID", "BLJM60472"}, {"TITLE", "K-ON! Houkago Live!! HD Ver."}});
            const auto ps3_iso = build_iso("PS3_GAME", {{"PS3_GAME", "", "PARAM.SFO", ps3_sfo}});
            const auto ps3_path = root / "ps3_hd.iso";
            {std::ofstream out(ps3_path, std::ios::binary); out.write(reinterpret_cast<const char*>(ps3_iso.data()), std::streamsize(ps3_iso.size()));}
            kon::DiscImage img(ps3_path);
            bool caught = false;
            try { (void)img.inspect(); } catch (const std::exception& e) {
                const std::string msg = e.what();
                caught = (msg.find("PlayStation 3") != std::string::npos && msg.find("BLJM60472") != std::string::npos);
            }
            check(caught, "PS3 HD ISO clear error");
        }

        // 2) Wrong PSP game ISO detection
        {
            const auto other_sfo = make_sfo({{"DISC_ID", "ULUS10565"}, {"TITLE", "Other PSP Game"}});
            const auto other_iso = build_iso("PSP_GAME", {{"PSP_GAME", "", "PARAM.SFO", other_sfo}});
            const auto other_path = root / "other_psp.iso";
            {std::ofstream out(other_path, std::ios::binary); out.write(reinterpret_cast<const char*>(other_iso.data()), std::streamsize(other_iso.size()));}
            kon::DiscImage img(other_path);
            bool caught = false;
            try { (void)img.inspect(); } catch (const std::exception& e) {
                const std::string msg = e.what();
                caught = (msg.find("ULUS10565") != std::string::npos && msg.find("ULJM05709") != std::string::npos);
            }
            check(caught, "wrong PSP game clear error");
        }

        // 3) Prometheus ISO (tiny EBOOT.BIN stub + valid EBOOT.OLD) packed inside a CISO v1 (.cso) with compressed + plain blocks
        {
            const auto psp_iso = build_iso("PSP_GAME", {
                {"PSP_GAME", "", "PARAM.SFO", sfo_en},
                {"PSP_GAME", "USRDIR", "std.cpk", "STD_DATA", 712345678u},
                {"PSP_GAME", "USRDIR", "snd.cpk", "SND_DATA", static_cast<std::uint32_t>(sound.size)},
                {"PSP_GAME", "SYSDIR", "EBOOT.BIN", "~PSP_PROMETHEUS_STUB", 65536u},
                {"PSP_GAME", "SYSDIR", "EBOOT.OLD", "~PSP_REAL_EXEC", static_cast<std::uint32_t>(executable.size)},
            });
            // Build CISO v1 where even blocks are raw-deflate stored blocks and odd blocks are uncompressed!
            const std::uint32_t blk_sz = 2048u;
            const std::uint32_t num_blks = static_cast<std::uint32_t>(psp_iso.size() / blk_sz);
            std::vector<std::uint8_t> cso(24u + std::size_t(num_blks + 1u) * 4u, 0);
            std::memcpy(cso.data(), "CISO", 4);
            std::uint32_t hdr_sz = 24u; std::memcpy(cso.data() + 4, &hdr_sz, 4);
            std::uint64_t total_b = psp_iso.size(); std::memcpy(cso.data() + 8, &total_b, 8);
            std::memcpy(cso.data() + 16, &blk_sz, 4);
            cso[20] = 1u; cso[21] = 0u;
            std::vector<std::uint32_t> idx(num_blks + 1u, 0);
            for (std::uint32_t b = 0; b < num_blks; ++b) {
                const auto pos = static_cast<std::uint32_t>(cso.size());
                const std::uint8_t* src = psp_iso.data() + std::size_t(b) * blk_sz;
                if ((b & 1u) == 0u) {
                    // RFC 1951 raw deflate stored block: BFINAL=1, BTYPE=00 (0x01), LEN=2048, NLEN=~2048
                    idx[b] = pos; // compressed flag (bit 31 = 0)
                    cso.push_back(0x01u);
                    cso.push_back(0x00u); cso.push_back(0x08u);
                    cso.push_back(0xFFu); cso.push_back(0xF7u);
                    cso.insert(cso.end(), src, src + blk_sz);
                } else {
                    idx[b] = pos | 0x80000000u; // uncompressed
                    cso.insert(cso.end(), src, src + blk_sz);
                }
            }
            idx[num_blks] = static_cast<std::uint32_t>(cso.size());
            for (std::size_t i = 0; i < idx.size(); ++i) std::memcpy(cso.data() + 24u + i * 4u, &idx[i], 4);
            const auto cso_path = root / "prometheus_en.cso";
            {std::ofstream out(cso_path, std::ios::binary); out.write(reinterpret_cast<const char*>(cso.data()), std::streamsize(cso.size()));}
            kon::DiscImage img(cso_path);
            check(img.is_cso(), "cso detected");
            const auto info = img.inspect();
            check(info.kind == DiscKind::English, "cso english classified");
            check(info.executable && ascii_iequals(info.executable->path, "PSP_GAME/SYSDIR/EBOOT.OLD"), "prometheus EBOOT.OLD picked");
            check(info.disc_id == "ULJM05709", "cso sfo DISC_ID");
            check(img.read_small(*info.executable, 14) == "~PSP_REAL_EXEC", "cso deflate read");
            std::memcpy(cso.data()+28,cso.data()+24,4);
            auto broken=root/"broken.cso";
            {std::ofstream out(broken,std::ios::binary);out.write(reinterpret_cast<const char*>(cso.data()),std::streamsize(cso.size()));}
            bool rejected=false;
            try{kon::DiscImage invalid(broken);}catch(const std::runtime_error&){rejected=true;}
            check(rejected,"overlapping CSO entries must fail");
        }

        std::cout<<"PASS disc integrity: hashes, zero-pad, containers, SFO, ISO/CSO, PS3/wrong-game, Prometheus, CPK\n";
    }
}

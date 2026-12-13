#include "native_disc_integrity.hpp"
#include <chrono>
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

std::vector<std::uint8_t> make_synthetic_cpk(std::uint64_t member_size) {
    constexpr std::uint64_t kTocOffset = 256;
    constexpr std::uint64_t kContentOffset = 1024;
    const auto header_tbl = make_utf_table("CpkHeader",
        {{"TocOffset", 6}, {"ContentOffset", 6}},
        {{{kTocOffset, ""}, {kContentOffset, ""}}});
    const auto toc_tbl = make_utf_table("CpkTocInfo",
        {{"DirName", 10}, {"FileName", 10}, {"FileOffset", 6}, {"FileSize", 4}},
        {
            {{0, "PSP_GAME\\USRDIR\\bind"}, {0, "menu.bin"}, {kContentOffset - kTocOffset, ""}, {member_size, ""}},
            {{0, "PSP_GAME/USRDIR/font"}, {0, "KKS_2D.bin"}, {kContentOffset - kTocOffset + member_size, ""}, {member_size, ""}},
        });
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(kContentOffset + member_size * 2), 0);
    write_packet(buf, 0, "CPK ", header_tbl);
    write_packet(buf, static_cast<std::size_t>(kTocOffset), "TOC ", toc_tbl);
    return buf;
}
} // namespace

int main(){
    namespace fs=std::filesystem;
    using namespace kon::disc_integrity;
    const auto root=fs::temp_directory_path()/("kon-disc-check-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    const auto check=[](bool ok,const char* what){if(!ok)throw std::runtime_error(std::string("disc validation: ")+what);};
    try{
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

        // Truncate by 1 byte -> member extends beyond file size
        cpk.pop_back();
        {std::ofstream out(cpk_path,std::ios::binary|std::ios::trunc);out.write(reinterpret_cast<const char*>(cpk.data()),std::streamsize(cpk.size()));}
        check(!valid_cpk_archive(cpk_path, 2, {"PSP_GAME/USRDIR/bind/menu.bin"}),"truncated cpk");

        // Non-CPK garbage
        {std::ofstream out(cpk_path,std::ios::binary|std::ios::trunc);out<<"NOT A CPK ARCHIVE";}
        check(!valid_cpk_archive(cpk_path, 1, {}),"non-cpk garbage");

        fs::remove_all(root);
        std::cout<<"PASS disc integrity: hashes, publish, English variants, CPK structure\n";
    }catch(...){fs::remove_all(root);throw;}
}

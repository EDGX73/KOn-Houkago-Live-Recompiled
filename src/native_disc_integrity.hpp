#pragma once
#include "psprecomp/sha256.hpp"
#include "cpk_index.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>

namespace kon::disc_integrity {
struct FileIdentity { const char* path; std::uint64_t size; const char* sha256; };

enum class DiscKind { Japanese, English };

inline bool ascii_iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i]))
            != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

// Compare archive/ISO paths case-insensitively, treating '\' and '/' identically
// (repacked English std.cpk archives often store Windows backslashes in DirName).
inline bool path_iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        auto ca = static_cast<unsigned char>(a[i]);
        auto cb = static_cast<unsigned char>(b[i]);
        if (ca == '\\') ca = '/';
        if (cb == '\\') cb = '/';
        if (std::tolower(ca) != std::tolower(cb)) return false;
    }
    return true;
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
    return size == executable.size || size == decrypted_executable.size;
}

inline bool matches_executable(const std::filesystem::path& root) {
    return matches(root, executable) || matches(root, decrypted_executable);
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
                [sentinel](const kon::CpkIndex::Member& member) { return path_iequals(member.name, sentinel); });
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
    return kind == DiscKind::Japanese ? "japonesa" : "inglesa";
}

inline std::string describe_disc_problem(const std::filesystem::path& root, DiscKind kind) {
    if (!matches_executable(root)) {
        return "El EBOOT.BIN no coincide con K-On! Houkago Live!! (ULJM05709). Usa la ISO original o una traducción inglesa que conserve el ejecutable original.";
    }
    if (!matches(root, sound)) {
        return "snd.cpk no coincide con el disco original ULJM05709 (ISO dañada o incompleta).";
    }
    if (kind == DiscKind::Japanese) {
        if (!matches(root, jp_std)) {
            return "std.cpk no coincide con el disco japonés original ULJM05709 (ISO dañada o incompleta).";
        }
    } else {
        if (!valid_kon_std_cpk(root / "PSP_GAME/USRDIR/std.cpk")) {
            return "std.cpk no es un archivo CPK válido de K-On! Houkago Live!! (ISO dañada o incompleta).";
        }
    }
    return {};
}

inline bool valid_disc(const std::filesystem::path& root, DiscKind kind) {
    return describe_disc_problem(root, kind).empty();
}

// Publish verified staging without deleting the old extraction first. This also
// handles jp/ containing only the sound bank after an English-only installation.
inline void publish(const std::filesystem::path& staging,const std::filesystem::path& target){
    namespace fs=std::filesystem;
    if(!fs::exists(staging))throw std::runtime_error("Falta la extracción preparada");
    const auto backup=fs::path(target.string()+".previous-"+
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const bool previous=fs::exists(target);
    if(previous)fs::rename(target,backup);
    try{fs::rename(staging,target);}
    catch(...){if(previous)fs::rename(backup,target);throw;}
    if(previous){std::error_code cleanup;fs::remove_all(backup,cleanup);}
}
}

#pragma once
#include "kon_version.h"
#include "native_port_settings.hpp"
#include "ui_text.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
// Bug reports are GitHub issues that the player sends from their own account:
// the port only opens the browser with the form filled in. No token, no server
// and nothing sent on its own. Issues are public, so the text is built from an
// allow-list of settings and cleaned of folders and names, and the player sees
// exactly what will be published.
namespace kon {
// Longest link Windows hands to a browser reliably (INTERNET_MAX_URL_LENGTH).
inline constexpr std::size_t kReportUrlLimit = 2000;

inline std::string replace_all_nocase(std::string text, const std::string& from, const std::string& to) {
    if (from.empty()) return text;
    const auto same = [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); };
    std::string out;
    auto at = text.begin();
    for (;;) {
        const auto hit = std::search(at, text.end(), from.begin(), from.end(), same);
        out.append(at, hit);
        if (hit == text.end()) return out;
        out += to;
        at = hit + std::ptrdiff_t(from.size());
    }
}
// Anything that looks like an absolute path keeps only its file name: user
// folders carry real names, and a game folder can too.
inline bool report_starts_with_nocase(std::string_view text, std::size_t at, std::string_view prefix) {
    if (at + prefix.size() > text.size()) return false;
    for (std::size_t i = 0; i < prefix.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(text[at + i])) != std::tolower(static_cast<unsigned char>(prefix[i]))) return false;
    return true;
}
inline bool report_hex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
inline bool report_ipv4_at(const std::string& text, std::size_t at, std::size_t& end) {
    if (at > 0 && (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '.')) return false;
    std::size_t p = at;
    for (int part = 0; part < 4; ++part) {
        if (part > 0) {
            if (p >= text.size() || text[p] != '.') return false;
            ++p;
        }
        int digits = 0;
        unsigned value = 0;
        while (p < text.size() && std::isdigit(static_cast<unsigned char>(text[p]))) {
            if (++digits > 3) return false;
            value = value * 10 + unsigned(text[p] - '0');
            if (value > 255) return false;
            ++p;
        }
        if (!digits) return false;
    }
    if (p < text.size() && (std::isalnum(static_cast<unsigned char>(text[p])) || text[p] == '.')) return false;
    end = p;
    return true;
}
inline bool report_ipv4_text(std::string_view text) {
    std::size_t at = 0;
    for (int part = 0; part < 4; ++part) {
        if (part > 0) {
            if (at >= text.size() || text[at] != '.') return false;
            ++at;
        }
        int digits = 0;
        unsigned value = 0;
        while (at < text.size() && std::isdigit(static_cast<unsigned char>(text[at]))) {
            if (++digits > 3) return false;
            value = value * 10 + unsigned(text[at] - '0');
            if (value > 255) return false;
            ++at;
        }
        if (!digits) return false;
    }
    return at == text.size();
}
inline bool report_ipv6_at(const std::string& text, std::size_t at, std::size_t& end) {
    if (at > 0 && (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == ':' || text[at - 1] == '.')) return false;
    std::size_t p = at;
    while (p < text.size() && (report_hex(text[p]) || text[p] == ':' || text[p] == '.')) ++p;
    if (p < text.size() && (std::isalnum(static_cast<unsigned char>(text[p])) || text[p] == ':' || text[p] == '.')) return false;
    std::size_t token_end = p;
    while (token_end > at && text[token_end - 1] == '.') --token_end;
    if (token_end > at + 1 && text[token_end - 1] == ':' && text[token_end - 2] != ':') --token_end;
    const std::string_view token(text.data() + at, token_end - at);
    int colons = 0;
    bool digit = false;
    for (char c : token) {
        if (c == ':') ++colons;
        else if (report_hex(c)) digit = true;
    }
    if (colons < 2 || !digit) return false;
    const auto unit = [](std::string_view part, bool allow_ipv4) -> int {
        if (part.empty()) return -1;
        if (part.find('.') != std::string_view::npos) {
            if (!allow_ipv4 || !report_ipv4_text(part)) return -1;
            return 2;
        }
        for (char c : part) if (!report_hex(c)) return -1;
        if (part.size() > 4) return -1;
        return 1;
    };
    const auto double_colon = token.find("::");
    if (double_colon == std::string_view::npos) {
        std::size_t start = 0;
        int units = 0;
        for (;;) {
            const auto colon = token.find(':', start);
            const bool last = colon == std::string_view::npos;
            const auto part = token.substr(start, last ? std::string_view::npos : colon - start);
            if (part.empty()) return false;
            const int count = unit(part, last);
            if (count < 0) return false;
            units += count;
            if (last) break;
            start = colon + 1;
        }
        if (units != 8) return false;
    } else {
        if (token.find("::", double_colon + 2) != std::string_view::npos) return false;
        const auto left = token.substr(0, double_colon);
        const auto right = token.substr(double_colon + 2);
        if (!left.empty() && (left.front() == ':' || left.back() == ':')) return false;
        if (!right.empty() && (right.front() == ':' || right.back() == ':')) return false;
        int units = 0;
        const auto add_side = [&](std::string_view side, bool allow_ipv4) -> bool {
            if (side.empty()) return true;
            std::size_t start = 0;
            for (;;) {
                const auto colon = side.find(':', start);
                const bool last = colon == std::string_view::npos;
                const auto part = side.substr(start, last ? std::string_view::npos : colon - start);
                if (part.empty()) return false;
                const int count = unit(part, last && allow_ipv4);
                if (count < 0) return false;
                units += count;
                if (last) break;
                start = colon + 1;
            }
            return true;
        };
        if (!add_side(left, false) || !add_side(right, true)) return false;
        if (units > 7) return false;
    }
    end = token_end;
    return true;
}
inline bool report_mac_at(const std::string& text, std::size_t at, std::size_t& end) {
    if (at > 0 && (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == ':' || text[at - 1] == '-')) return false;
    const auto separated = [&](char sep) -> bool {
        std::size_t p = at;
        for (int group = 0; group < 6; ++group) {
            if (p + 2 > text.size() || !report_hex(text[p]) || !report_hex(text[p + 1])) return false;
            p += 2;
            if (group < 5) {
                if (p >= text.size() || text[p] != sep) return false;
                ++p;
            }
        }
        if (p < text.size() && (std::isalnum(static_cast<unsigned char>(text[p])) || text[p] == ':' || text[p] == '-')) return false;
        end = p;
        return true;
    };
    if (separated(':')) return true;
    if (separated('-')) return true;
    // Dotted groups (001a.2b3c.4d5e).
    std::size_t p = at;
    for (int group = 0; group < 3; ++group) {
        if (p + 4 > text.size()) return false;
        for (int k = 0; k < 4; ++k) if (!report_hex(text[p + k])) return false;
        p += 4;
        if (group < 2) {
            if (p >= text.size() || text[p] != '.') return false;
            ++p;
        }
    }
    if (p < text.size() && (std::isalnum(static_cast<unsigned char>(text[p])) || text[p] == '.' || text[p] == ':' || text[p] == '-')) return false;
    end = p;
    return true;
}
// Privacy: logs for UPnP, online joins and ad-hoc traffic carry addresses,
// host names, MACs and packet bytes. Redact those values; over-redacting a
// number is preferable to publishing a peer's data.
inline std::string redact_report_identifiers(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        bool handled = false;
        for (const char* key : {"external", "host", "data"}) {
            const std::string_view name(key);
            if (i + name.size() >= text.size()) continue;
            if (i > 0 && (std::isalnum(static_cast<unsigned char>(text[i - 1])) || text[i - 1] == '_')) continue;
            if (!report_starts_with_nocase(text, i, name)) continue;
            std::size_t p = i + name.size();
            while (p < text.size() && (text[p] == ' ' || text[p] == '\t')) ++p;
            if (p >= text.size() || text[p] != '=') continue;
            std::size_t value = p + 1;
            while (value < text.size() && (text[value] == ' ' || text[value] == '\t')) ++value;
            if (value >= text.size()) continue;
            const char quote = (text[value] == '"' || text[value] == '\'') ? text[value] : '\0';
            const std::size_t content = value + (quote ? 1 : 0);
            std::size_t end = content;
            if (quote) {
                while (end < text.size() && text[end] != quote && text[end] != '\r' && text[end] != '\n') ++end;
            } else {
                while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end]))
                       && text[end] != ',' && text[end] != ';' && text[end] != '"' && text[end] != '\''
                       && text[end] != ')' && text[end] != ']' && text[end] != '}' && text[end] != '<' && text[end] != '>' && text[end] != '|') ++end;
            }
            if (end <= content) continue;
            bool should = name != "data";
            if (!should) {
                should = true;
                std::size_t q = content;
                if (q + 2 < end && text[q] == '0' && (text[q + 1] == 'x' || text[q + 1] == 'X')) q += 2;
                bool any = false;
                for (; q < end; ++q) {
                    const char c = text[q];
                    if (report_hex(c)) { any = true; continue; }
                    if (c != ':' && c != '-' && c != ' ') { should = false; break; }
                }
                should = should && any;
            }
            if (!should) continue;
            out.append(text, i, content - i);
            out += "[...]";
            i = end;
            handled = true;
            break;
        }
        if (handled) continue;
        std::size_t end = 0;
        if (report_ipv4_at(text, i, end) || report_ipv6_at(text, i, end) || report_mac_at(text, i, end)) {
            out += "[...]";
            i = end;
            continue;
        }
        out += text[i++];
    }
    return out;
}
inline std::string hide_paths(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        const bool start = i == 0 || !std::isalnum(static_cast<unsigned char>(text[i - 1]));
        const bool file_scheme = start && (report_starts_with_nocase(text, i, "file://") || report_starts_with_nocase(text, i, "content://"));
        const bool drive = start && i + 2 < text.size() && std::isalpha(static_cast<unsigned char>(text[i])) && text[i + 1] == ':' && (text[i + 2] == '\\' || text[i + 2] == '/');
        const bool share = start && text.compare(i, 2, "\\\\") == 0;
        const bool forward_share = start && i + 2 < text.size() && text[i] == '/' && text[i + 1] == '/' && (i == 0 || text[i - 1] != ':');
        const bool unix_path = start && (text.compare(i, 6, "/data/") == 0 || text.compare(i, 9, "/storage/") == 0 || text.compare(i, 6, "/home/") == 0 || text.compare(i, 7, "/Users/") == 0 || text.compare(i, 5, "/mnt/") == 0 || text.compare(i, 8, "/sdcard/") == 0);
        if (!file_scheme && !drive && !share && !forward_share && !unix_path) { out += text[i++]; continue; }
        // Paths may contain spaces, so it runs to the end of the line or a quote.
        auto end = text.find_first_of("\r\n\"'<>|", i);
        if (end == std::string::npos) end = text.size();
        const auto slash = text.find_last_of("\\/", end - 1);
        std::size_t host_end = i;
        if (file_scheme) host_end = report_starts_with_nocase(text, i, "file://") ? i + 7 : i + 10;
        else if (share || forward_share) host_end = i + 2;
        out += "[...]";
        if (slash != std::string::npos && slash >= host_end && slash + 1 < end) {
            out += '/';
            out.append(text, slash + 1, end - slash - 1);
        }
        i = end;
    }
    return out;
}
inline std::string clean_report(std::string text, const std::vector<std::string>& names) {
    text = redact_report_identifiers(hide_paths(text));
    // Longest first, so a short name does not split a longer one.
    auto sorted = names;
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.size() > b.size(); });
    for (const auto& name : sorted) if (name.size() >= 3) text = replace_all_nocase(text, name, "[...]");
    return text;
}

struct BugReport {
    std::string title, happened, system, settings, failure; // UTF-8
    std::string game_log_file;                              // attachment name in Downloads, empty: none
    std::vector<std::string> game_log_lines;                // cleaned last lines for the issue body
    std::string body(bool with_failure, bool clipboard_note = false) const {
        const bool en = ui_language().load() == UiLanguage::English;
        std::string out = std::string(en ? "### What happened\n" : "### Qué ha pasado\n") + (happened.empty() ? (en ? "(describe it here)" : "(descríbelo aquí)") : happened) +
            (en ? "\n\n### System\n" : "\n\n### Equipo\n") + system + (en ? "\n\n### Settings\n" : "\n\n### Ajustes\n") + settings;
        if (!failure.empty()) {
            out += en ? "\n\n### Last failure\n" : "\n\n### Último fallo\n";
            if (with_failure) out += "```\n" + failure + "\n```";
            else clipboard_note = true;
        }
        if (!game_log_file.empty()) {
            out += en ? "\n\n### Game log\n" : "\n\n### Registro de la partida\n";
            out += en ? ("Drag the file " + game_log_file + " here (it is in Downloads).")
                      : ("Arrastra aquí el archivo " + game_log_file + " (está en Descargas).");
            if (!game_log_lines.empty()) {
                out += "\n\n```\n";
                for (std::size_t i = 0; i < game_log_lines.size(); ++i) {
                    if (i) out += '\n';
                    out += game_log_lines[i];
                }
                out += "\n```";
            }
        }
        if (clipboard_note) {
            if (!out.empty()) out += "\n\n";
            out += en ? "The full report is on the clipboard. Paste it here (Ctrl+V)." : "El informe completo está en el portapapeles. Pégalo aquí (Ctrl+V).";
        }
        return out;
    }
};
inline std::string url_encode(std::string_view text) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += ch;
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}
// Cuts whole UTF-8 characters.
inline std::string utf8_prefix(const std::string& text, std::size_t bytes) {
    if (text.size() <= bytes) return text;
    while (bytes && (static_cast<unsigned char>(text[bytes]) & 0xC0u) == 0x80u) --bytes;
    return text.substr(0, bytes);
}
struct IssueLink { std::string url; bool needs_clipboard = false; };
inline IssueLink issue_link(BugReport report, std::size_t limit = kReportUrlLimit) {
    const auto make = [](const BugReport& r, bool failure, bool clipboard_note = false) {
        return std::string("https://github.com/" KON_GITHUB_REPO "/issues/new?title=") + url_encode(r.title) + "&body=" + url_encode(r.body(failure, clipboard_note));
    };
    report.title = utf8_prefix(report.title, 120);
    if (auto url = make(report, true); url.size() <= limit) return {std::move(url), false};
    // The log file travels as an attachment, so its excerpt in the link is the
    // first thing to trim: drop the oldest lines one by one, then the rest of
    // the report follows the existing clipboard fallback.
    const auto trim_log = [&](BugReport& candidate, bool failure) -> std::optional<IssueLink> {
        while (!candidate.game_log_lines.empty()) {
            candidate.game_log_lines.erase(candidate.game_log_lines.begin());
            if (auto url = make(candidate, failure); url.size() <= limit) return IssueLink{std::move(url), !failure && !candidate.failure.empty()};
        }
        return std::nullopt;
    };
    {
        BugReport candidate = report;
        if (auto link = trim_log(candidate, true)) return *link;
    }
    const bool had_failure = !report.failure.empty();
    if (had_failure) {
        BugReport candidate = report;
        if (auto url = make(candidate, false); url.size() <= limit) return {std::move(url), true};
        if (auto link = trim_log(candidate, false)) return *link;
    }
    report.settings.clear();
    report.game_log_lines.clear();
    const auto full = report.happened;
    for (std::size_t size = std::min<std::size_t>(full.size(), 800);; size = size * 3 / 4) {
        report.happened = utf8_prefix(full, size) + (size < full.size() ? "..." : "");
        if (auto url = make(report, false, true); url.size() <= limit || !size) return {std::move(url), true};
    }
}

// ---- Player game log attachment (analysis/partida.log) --------------------
inline constexpr std::size_t kReportPreviousLogBytes = 300 * 1024;
inline constexpr std::size_t kReportLogTailLines = 15;
inline std::filesystem::path game_log_path(const std::filesystem::path& root) {
    return root / "analysis" / "partida.log";
}
inline std::filesystem::path previous_game_log_path(const std::filesystem::path& root) {
    return root / "analysis" / "partida_anterior.log";
}
inline bool has_game_log(const std::filesystem::path& root) {
    std::error_code error;
    return std::filesystem::is_regular_file(game_log_path(root), error)
        || std::filesystem::is_regular_file(previous_game_log_path(root), error);
}
inline std::string clean_log_line(std::string line, const std::vector<std::string>& names) {
    std::string clean;
    clean.reserve(line.size());
    for (const char c : line) {
        const auto value = static_cast<unsigned char>(c);
        clean += (value < 0x20u || value == 0x7fu) ? ' ' : c;
    }
    clean = clean_report(clean, names);
    return utf8_prefix(clean, 200);
}
inline std::vector<std::string> game_log_tail_lines(const std::filesystem::path& root,
    const std::vector<std::string>& names, std::size_t count = kReportLogTailLines) {
    std::error_code error;
    auto path = game_log_path(root);
    if (!std::filesystem::is_regular_file(path, error)) path = previous_game_log_path(root);
    std::ifstream input(path, std::ios::binary);
    std::deque<std::string> recent;
    for (std::string line; input && std::getline(input, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        recent.push_back(clean_log_line(line, names));
        if (recent.size() > count) recent.pop_front();
    }
    return {recent.begin(), recent.end()};
}
inline std::string game_log_attachment_name(const std::tm& local) {
    char buffer[48];
    std::snprintf(buffer, sizeof buffer, "kon-registro-%04d%02d%02d-%02d%02d.txt",
        local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min);
    return buffer;
}
inline std::string game_log_attachment_name(std::time_t now) {
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    return game_log_attachment_name(local);
}
inline std::string read_report_file_text(const std::filesystem::path& file,
    std::size_t max_bytes = 0, bool tail = false) {
    std::ifstream input(file, std::ios::binary);
    if (!input) return {};
    if (!max_bytes) return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.seekg(0, std::ios::end);
    const auto end = input.tellg();
    if (end == std::streampos(-1)) return {};
    const auto total = static_cast<std::size_t>(end);
    if (!total) return {};
    std::size_t start = 0;
    if (tail && total > max_bytes) start = total - max_bytes;
    input.seekg(std::streamoff(start), std::ios::beg);
    std::string text(total - start, '\0');
    input.read(text.data(), std::streamsize(text.size()));
    text.resize(static_cast<std::size_t>(input.gcount()));
    if (tail && start > 0) {
        const auto newline = text.find('\n');
        if (newline != std::string::npos) text.erase(0, newline + 1);
    }
    return text;
}
// Everything that goes into the file saved to Downloads: system and settings
// header, the current game log and the last ~300 KB of the previous one, all
// cleaned with clean_report.
inline std::string build_game_log_attachment_text(const std::filesystem::path& root,
    const std::string& system, const std::string& settings,
    const std::vector<std::string>& names, std::size_t previous_bytes = kReportPreviousLogBytes) {
    std::string out = "K-On! Houkago Live!! Recompiled " KON_VERSION_STRING "\n";
    if (!system.empty()) out += clean_report(system, names) + "\n";
    if (!settings.empty()) out += "Settings:\n" + clean_report(settings, names) + "\n";
    out += "\n--- analysis/partida.log ---\n";
    out += clean_report(read_report_file_text(game_log_path(root)), names);
    if (!out.empty() && out.back() != '\n') out += '\n';
    out += "\n--- analysis/partida_anterior.log (last " + std::to_string(previous_bytes / 1024) + " KB) ---\n";
    out += clean_report(read_report_file_text(previous_game_log_path(root), previous_bytes, true), names);
    if (!out.empty() && out.back() != '\n') out += '\n';
    return out;
}

// Only these settings: the file can also hold identifiers the player added.
inline std::string report_settings(const std::filesystem::path& file) {
    static constexpr std::array keys{"language", "ui_language", "logic_fps", "internal_scale", "fullscreen", "renderer", "audio_block_ms", "adaptive_scale"};
    std::string out;
    for (const char* key : keys) if (const auto value = read_port_setting(file, key)) {
        if (!out.empty()) out += '\n';
        out += std::string(key) + "=" + utf8_prefix(*value, 60);
    }
    return out;
}
// The start of the report (reason, address, thread) and its last calls.
inline std::string report_failure(const std::filesystem::path& file) {
    std::ifstream input(file);
    std::vector<std::string> head, calls;
    for (std::string line; std::getline(input, line) && head.size() + calls.size() < 4000;) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        (line.rfind("HLE:", 0) == 0 ? calls : head).push_back(utf8_prefix(line, 240));
    }
    std::string out;
    for (std::size_t i = 0; i < std::min<std::size_t>(head.size(), 40); ++i) out += head[i] + "\n";
    for (std::size_t i = calls.size() > 40 ? calls.size() - 40 : 0; i < calls.size(); ++i) out += calls[i] + "\n";
    while (!out.empty() && out.back() == '\n') out.pop_back();
    return out;
}
} // namespace kon

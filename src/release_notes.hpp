#pragma once
// Pure (no Windows headers) reader for the Markdown release notes in
// docs/RELEASE_X.Y.Z.md (also shipped as novedades.md next to the launcher).
// The real files have `## English` and `## Español` sections, each with
// `### ...` subsections. For a language the caller gets:
//  - summary: the short prose between the language heading and the first
//    `###`; when there is none, the first bullets of the first list;
//  - detail: the whole section readable as plain text (bullets as «•», bold,
//    code marks, Markdown links and tags removed).
// If the requested language is missing it falls back to the other one and,
// when neither exists, to the whole document. CRLF, a UTF-8 BOM, empty and
// very large inputs are tolerated.
#include "ui_text.hpp"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace kon::release_notes {
inline constexpr std::size_t kSummaryBytes = 700;
inline constexpr std::size_t kMaxNotesBytes = 4u << 20;
inline constexpr std::size_t kParseLimit = 16u << 20;

struct Notes {
    std::string summary;
    std::string detail;
    bool requested_section = false;
    bool fallback = false;
};

namespace detail {
inline bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
inline bool blank(std::string_view s) {
    for (char c : s) if (!is_space(c)) return false;
    return true;
}
inline std::string normalize(std::string_view input, std::size_t limit) {
    std::string out;
    std::size_t i = 0;
    if (input.size() >= 3 && static_cast<unsigned char>(input[0]) == 0xEF
        && static_cast<unsigned char>(input[1]) == 0xBB && static_cast<unsigned char>(input[2]) == 0xBF) i = 3;
    if (input.size() > limit) input = input.substr(0, limit);
    out.reserve(input.size());
    for (; i < input.size(); ++i) {
        const char c = input[i];
        if (c == '\r') {
            if (i + 1 < input.size() && input[i + 1] == '\n') ++i;
            out += '\n';
        } else out += c;
    }
    return out;
}
struct Range { std::size_t begin = 0, end = 0; bool found = false; };
inline int heading_level(std::string_view line, std::string_view& content) {
    std::size_t i = 0;
    while (i < line.size() && i < 3 && line[i] == ' ') ++i;
    const std::size_t hashes = i;
    while (i < line.size() && line[i] == '#') ++i;
    const std::size_t level = i - hashes;
    if (level == 0 || level > 6) return 0;
    if (i < line.size() && line[i] != ' ' && line[i] != '\t') return 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    std::size_t end = line.size();
    while (end > i && (line[end - 1] == '#' || line[end - 1] == ' ' || line[end - 1] == '\t')) --end;
    content = line.substr(i, end - i);
    return int(level);
}
inline int language_of(std::string_view heading) {
    std::string low;
    low.reserve(heading.size());
    for (unsigned char c : heading) low += char(std::tolower(c));
    if (low.find("english") != std::string::npos || low.find("ingl") != std::string::npos) return 1;
    if (low.find("espa") != std::string::npos || low.find("spanish") != std::string::npos
        || low.find("castellano") != std::string::npos) return 2;
    return 0;
}
struct LineCursor {
    std::string_view text;
    std::size_t pos = 0;
    struct Line { std::size_t begin = 0, end = 0; std::string_view text; std::size_t next = 0; };
    bool next(Line& line) {
        if (pos > text.size()) return false;
        if (pos == text.size()) { pos = text.size() + 1; return false; }
        const auto nl = text.find('\n', pos);
        line.begin = pos;
        line.end = nl == std::string_view::npos ? text.size() : nl;
        line.text = text.substr(line.begin, line.end - line.begin);
        line.next = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
        pos = line.next;
        return true;
    }
};
inline std::string utf8_cut(std::string s, std::size_t max_bytes) {
    if (s.size() <= max_bytes || max_bytes == 0) return s;
    std::size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0u) == 0x80u) --cut;
    // Prefer a word boundary in the last part, never split a UTF-8 sequence.
    const std::size_t floor = cut > 80 ? cut - 80 : 0;
    std::size_t word = cut;
    while (word > floor && s[word - 1] != ' ' && s[word - 1] != '\n' && s[word - 1] != '\t') --word;
    if (word > floor) cut = word;
    std::string out = s.substr(0, cut);
    while (!out.empty() && is_space(out.back())) out.pop_back();
    if (!out.empty()) out += "\xE2\x80\xA6";
    return out;
}
inline void decode_entities(std::string& s) {
    struct Entity { const char* from; const char* to; };
    static constexpr Entity entities[] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""},
                                         {"&#39;", "'"}, {"&apos;", "'"}, {"&nbsp;", " "}};
    for (const auto& e : entities) {
        const std::string_view from(e.from);
        std::size_t at = 0;
        while ((at = s.find(from, at)) != std::string::npos) { s.replace(at, from.size(), e.to); at += std::char_traits<char>::length(e.to); }
    }
}
inline std::string clean_inline(std::string_view line) {
    std::string out;
    out.reserve(line.size());
    for (std::size_t i = 0; i < line.size();) {
        const char c = line[i];
        if (c == '\\' && i + 1 < line.size() && std::string_view("\\`*_{}[]()#+-.!|>~").find(line[i + 1]) != std::string_view::npos) {
            out += line[i + 1]; i += 2; continue;
        }
        if (c == '`') { ++i; continue; }
        if (c == '<') {
            const auto close = line.find('>', i + 1);
            if (close != std::string_view::npos && close - i <= 2048) {
                const auto inner = line.substr(i + 1, close - i - 1);
                if (inner.starts_with("http://") || inner.starts_with("https://") || inner.starts_with("mailto:")) {
                    out.append(inner); i = close + 1; continue;
                }
                const bool tag_char = !inner.empty() && (std::isalpha(static_cast<unsigned char>(inner[0]))
                    || (inner[0] == '/' && inner.size() > 1 && std::isalpha(static_cast<unsigned char>(inner[1]))));
                if (tag_char && inner.find('<') == std::string_view::npos) { i = close + 1; continue; }
            }
        }
        if (c == '[') {
            const auto rb = line.find(']', i + 1);
            if (rb != std::string_view::npos && rb + 1 < line.size() && line[rb + 1] == '(') {
                int depth = 1;
                std::size_t j = rb + 2;
                while (j < line.size() && depth > 0) {
                    if (line[j] == '(') ++depth;
                    else if (line[j] == ')') --depth;
                    ++j;
                }
                if (depth == 0) {
                    const auto label = line.substr(i + 1, rb - i - 1);
                    if (!label.empty()) out += clean_inline(label);
                    i = j; continue;
                }
            }
            if (rb != std::string_view::npos && rb + 1 < line.size() && line[rb + 1] == '[') {
                const auto end = line.find(']', rb + 2);
                if (end != std::string_view::npos) {
                    const auto label = line.substr(i + 1, rb - i - 1);
                    if (!label.empty()) out += clean_inline(label);
                    i = end + 1; continue;
                }
            }
        }
        if (c == '!' && i + 1 < line.size() && line[i + 1] == '[') { ++i; continue; }
        if (c == '*') {
            if (i + 1 < line.size() && line[i + 1] == '*') i += 2;
            else ++i;
            continue;
        }
        if (c == '_') {
            if (i + 1 < line.size() && line[i + 1] == '_') { i += 2; continue; }
            const bool prev = !out.empty() && std::isalnum(static_cast<unsigned char>(out.back()));
            const bool next = i + 1 < line.size() && std::isalnum(static_cast<unsigned char>(line[i + 1]));
            if (prev && next) out += '_';
            ++i; continue;
        }
        if (c == '~' && i + 1 < line.size() && line[i + 1] == '~') { i += 2; continue; }
        if (c == '|') { out += ' '; ++i; continue; }
        if (c == '\t') { out += ' '; ++i; continue; }
        out += c; ++i;
    }
    decode_entities(out);
    // Collapse runs of spaces and trim.
    std::string clean;
    clean.reserve(out.size());
    bool space = false;
    for (char ch : out) {
        if (ch == ' ') { if (!space && !clean.empty()) clean += ' '; space = true; }
        else { clean += ch; space = false; }
    }
    while (!clean.empty() && (clean.back() == ' ' || clean.back() == '\n' || clean.back() == '\r')) clean.pop_back();
    return clean;
}
inline std::string_view strip_quote(std::string_view line) {
    std::size_t i = 0;
    while (i < line.size() && i < 3 && line[i] == ' ') ++i;
    while (i < line.size() && line[i] == '>') {
        ++i;
        if (i < line.size() && line[i] == ' ') ++i;
        while (i < line.size() && line[i] == ' ') ++i;
    }
    return line.substr(i);
}
// Returns the marker prefix ("• " or "1. ") and the item content start.
inline bool list_marker(std::string_view line, std::size_t& content_at, std::string& prefix) {
    std::size_t i = 0;
    while (i < line.size() && i < 6 && line[i] == ' ') ++i;
    if (i + 1 < line.size() && (line[i] == '-' || line[i] == '*' || line[i] == '+')
        && (line[i + 1] == ' ' || line[i + 1] == '\t')) {
        content_at = i + 2;
        while (content_at < line.size() && (line[content_at] == ' ' || line[content_at] == '\t')) ++content_at;
        prefix = "\xE2\x80\xA2 ";
        return true;
    }
    std::size_t j = i;
    while (j < line.size() && j - i < 4 && std::isdigit(static_cast<unsigned char>(line[j]))) ++j;
    if (j > i && j < line.size() && (line[j] == '.' || line[j] == ')') && j + 1 < line.size()
        && (line[j + 1] == ' ' || line[j + 1] == '\t')) {
        content_at = j + 2;
        while (content_at < line.size() && (line[content_at] == ' ' || line[content_at] == '\t')) ++content_at;
        prefix = std::string(line.substr(i, j - i)) + ". ";
        return true;
    }
    return false;
}
inline bool horizontal_rule(std::string_view line) {
    std::size_t i = 0;
    while (i < line.size() && line[i] == ' ') ++i;
    if (i >= line.size()) return false;
    const char mark = line[i];
    if (mark != '-' && mark != '*' && mark != '_') return false;
    int count = 0;
    for (; i < line.size(); ++i) {
        if (line[i] == mark) ++count;
        else if (line[i] != ' ' && line[i] != '\t') return false;
    }
    return count >= 3;
}
inline std::size_t first_subsection(std::string_view text) {
    LineCursor cur{text};
    LineCursor::Line l;
    while (cur.next(l)) {
        std::string_view content;
        const int level = heading_level(l.text, content);
        if (level >= 2 && level <= 3) return l.begin;
    }
    return text.size();
}
inline std::string summary_from(std::string_view text) {
    // Prose paragraphs before the first ### heading.
    std::string paragraphs;
    std::string para;
    auto flush = [&] {
        if (para.empty()) return;
        if (!paragraphs.empty()) paragraphs += '\n';
        paragraphs += para;
        para.clear();
    };
    LineCursor cur{text};
    LineCursor::Line l;
    while (cur.next(l)) {
        auto line = strip_quote(l.text);
        std::string_view heading;
        const int level = heading_level(line, heading);
        if (level >= 2 && level <= 3) break;
        if (level > 0) { flush(); continue; }
        if (blank(line)) { flush(); continue; }
        if (horizontal_rule(line)) { flush(); continue; }
        std::size_t at = 0; std::string prefix;
        if (list_marker(line, at, prefix)) { flush(); continue; }
        const auto clean = clean_inline(line);
        if (clean.empty()) continue;
        if (!para.empty()) para += ' ';
        para += clean;
    }
    flush();
    if (!paragraphs.empty()) return utf8_cut(paragraphs, kSummaryBytes);
    // No prose: the first bullets of the first list.
    std::vector<std::string> items;
    bool in_list = false, item_open = false;
    std::string item;
    auto flush_item = [&] {
        if (item_open) {
            item_open = false;
            if (!item.empty()) items.push_back(item);
            item.clear();
        }
    };
    LineCursor scan{text};
    while (scan.next(l) && items.size() < 3) {
        auto line = strip_quote(l.text);
        std::string_view heading;
        const int level = heading_level(line, heading);
        if (level > 0) { flush_item(); if (in_list) break; continue; }
        if (blank(line)) { flush_item(); continue; }
        if (horizontal_rule(line)) { flush_item(); if (in_list) break; continue; }
        std::size_t at = 0; std::string prefix;
        if (list_marker(line, at, prefix)) {
            flush_item();
            in_list = true;
            if (items.size() >= 3) break;
            item = clean_inline(line.substr(at));
            item_open = true;
            continue;
        }
        if (item_open) {
            const auto clean = clean_inline(line);
            if (!clean.empty()) { if (!item.empty()) item += ' '; item += clean; }
        } else if (in_list) {
            break;
        }
    }
    flush_item();
    std::string out;
    for (std::size_t i = 0; i < items.size() && i < 3; ++i) {
        if (i) out += '\n';
        out += "\xE2\x80\xA2 ";
        out += items[i];
    }
    return utf8_cut(out, kSummaryBytes);
}
inline std::string clean_detail(std::string_view text) {
    std::string out, para, item, item_prefix;
    bool in_item = false;
    bool fence = false;
    int last = 0; // 1 heading, 2 paragraph, 3 list item
    auto separate = [&](bool need_blank) {
        if (out.empty()) return;
        if (out.back() != '\n') out += '\n';
        const bool already_blank = out.size() >= 2 && out[out.size() - 2] == '\n';
        if (need_blank && !already_blank) out += '\n';
    };
    auto add_heading = [&](const std::string& heading) {
        if (heading.empty()) return;
        separate(true);
        out += heading;
        out += '\n';
        last = 1;
    };
    auto add_paragraph = [&](const std::string& paragraph) {
        if (paragraph.empty()) return;
        separate(true);
        out += paragraph;
        out += '\n';
        last = 2;
    };
    auto add_item = [&](const std::string& prefix, const std::string& body) {
        if (body.empty()) return;
        separate(last == 1 || last == 2);
        out += prefix;
        out += body;
        out += '\n';
        last = 3;
    };
    auto flush_para = [&] {
        if (para.empty()) return;
        add_paragraph(para);
        para.clear();
    };
    auto flush_item = [&] {
        if (!in_item) return;
        add_item(item_prefix, item);
        in_item = false;
        item.clear();
        item_prefix.clear();
    };
    LineCursor cur{text};
    LineCursor::Line l;
    while (cur.next(l)) {
        const auto raw = l.text;
        std::size_t ws = 0;
        while (ws < raw.size() && raw[ws] == ' ') ++ws;
        const auto trimmed = raw.substr(ws);
        if (trimmed.starts_with("```") || trimmed.starts_with("~~~")) {
            flush_para(); flush_item();
            fence = !fence;
            continue;
        }
        if (fence) {
            // Keep code lines literal, separated by newlines.
            if (!para.empty()) para += '\n';
            para += std::string(raw);
            continue;
        }
        auto line = strip_quote(raw);
        std::string_view heading;
        const int level = heading_level(line, heading);
        if (level > 0) {
            flush_para(); flush_item();
            add_heading(clean_inline(heading));
            continue;
        }
        if (blank(line)) { flush_para(); flush_item(); continue; }
        if (horizontal_rule(line)) { flush_para(); flush_item(); continue; }
        std::size_t at = 0; std::string prefix;
        if (list_marker(line, at, prefix)) {
            flush_para(); flush_item();
            in_item = true;
            item_prefix = prefix;
            item = clean_inline(line.substr(at));
            continue;
        }
        if (in_item) {
            const auto clean = clean_inline(line);
            if (!clean.empty()) { if (!item.empty()) item += ' '; item += clean; }
        } else {
            const auto clean = clean_inline(line);
            if (!clean.empty()) { if (!para.empty()) para += ' '; para += clean; }
        }
    }
    flush_para(); flush_item();
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    return out;
}
} // namespace detail

inline Notes parse(std::string_view markdown, bool english) {
    Notes result;
    const std::string normalized = detail::normalize(markdown, kParseLimit);
    if (detail::blank(normalized)) return result;
    const std::string_view text(normalized);
    detail::Range english_range, spanish_range;
    {
        detail::LineCursor cur{text};
        detail::LineCursor::Line l;
        int current = 0;
        std::size_t current_begin = 0;
        auto close = [&](std::size_t end) {
            if (current == 1 && !english_range.found) { english_range = {current_begin, end, true}; }
            else if (current == 2 && !spanish_range.found) { spanish_range = {current_begin, end, true}; }
        };
        while (cur.next(l)) {
            std::string_view heading;
            if (detail::heading_level(l.text, heading) == 2) {
                close(l.begin);
                current = detail::language_of(heading);
                current_begin = l.next > text.size() ? text.size() : l.next;
            }
        }
        close(text.size());
    }
    const auto usable = [&](const detail::Range& r) {
        return r.found && r.begin <= r.end && r.end <= text.size() && !detail::blank(text.substr(r.begin, r.end - r.begin));
    };
    const auto& wanted = english ? english_range : spanish_range;
    const auto& other = english ? spanish_range : english_range;
    std::string_view selected = text;
    if (usable(wanted)) { selected = text.substr(wanted.begin, wanted.end - wanted.begin); result.requested_section = true; }
    else if (usable(other)) { selected = text.substr(other.begin, other.end - other.begin); result.fallback = true; }
    else { result.fallback = true; }
    result.summary = detail::summary_from(selected);
    result.detail = detail::clean_detail(selected);
    return result;
}
inline Notes parse(std::string_view markdown, UiLanguage language) {
    return parse(markdown, language == UiLanguage::English);
}
inline std::optional<std::string> read_file_limited(const std::filesystem::path& path, std::size_t max_bytes) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) return std::nullopt;
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::string data;
    data.resize(max_bytes + 1);
    in.read(data.data(), static_cast<std::streamsize>(max_bytes + 1));
    const auto got = in.gcount();
    if (got < 0) return std::nullopt;
    data.resize(static_cast<std::size_t>(got));
    if (data.size() > max_bytes) data.resize(max_bytes);
    return data;
}
// Notes shipped next to the launcher (novedades.md); in development, fallback
// to docs/RELEASE_<version>.md inside the project root.
inline std::string read_for_version(const std::filesystem::path& root, std::string_view version,
                                    std::size_t max_bytes = kMaxNotesBytes) {
    if (auto direct = read_file_limited(root / "novedades.md", max_bytes)) return *direct;
    if (!version.empty()) {
        const auto docs = root / "docs" / (std::string("RELEASE_") + std::string(version) + ".md");
        if (auto dev = read_file_limited(docs, max_bytes)) return *dev;
    }
    return {};
}
} // namespace kon::release_notes

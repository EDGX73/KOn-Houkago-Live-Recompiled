// C++ port of tools/apply_logic_rate_patch.py (PC frame-rate patch).
//
// Produces byte-identical output to the Python script on the same corpus:
// same CRLF preservation, same declaration rewriting, same insertion points,
// same patch comments and same final checks. The Python file is not modified
// and is the reference implementation.
//
// Build (host):      clang++ -std=c++20 -O2 logic_rate_patch.cpp -o logic_rate_patch
// Build (Android):   $(NDK)/toolchains/llvm/prebuilt/windows-x86_64/bin/clang++ \
//                      --target=aarch64-linux-android21 -std=c++20 -O2 \
//                      -static-libstdc++ logic_rate_patch.cpp -o logic_rate_patch
// Usage:             logic_rate_patch <corpus-dir>
//
// The corpus directory is modified in place; pass a copy, never the original.

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using std::string;
using std::string_view;
using std::vector;

const string DECLARATIONS =
    "extern \"C\" std::uint32_t kon_logic_frame_ticks,kon_logic_step30,kon_logic_fps,"
    "kon_pad_hold_before,kon_pad_repeat_due; extern \"C\" float kon_logic_frame_ticks_f; "
    "extern \"C\" std::uint32_t kon_smooth_step(std::uint32_t); // PC FPS patch\n";

const vector<string> OLD_DECLARATIONS = {
    "extern \"C\" std::uint32_t kon_logic_frame_ticks,kon_logic_step30,kon_logic_fps; "
    "extern \"C\" float kon_logic_frame_ticks_f; extern \"C\" std::uint32_t "
    "kon_smooth_step(std::uint32_t); // PC FPS patch\n",
    "extern \"C\" std::uint32_t kon_logic_frame_ticks; // PC FPS patch\n",
    "extern \"C\" std::uint32_t kon_logic_half_frame; // PC FPS patch\n",
    "extern \"C\" std::uint32_t kon_smooth_step(std::uint32_t); // PC FPS patch\n",
};

[[noreturn]] void fail(const string &message) { throw std::runtime_error(message); }

bool starts_with(string_view text, string_view prefix) {
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

string replace_all(string text, string_view from, string_view to) {
    if (from.empty()) return text;
    string out;
    out.reserve(text.size());
    std::size_t at = 0;
    while (true) {
        const std::size_t hit = text.find(from, at);
        if (hit == string::npos) {
            out.append(text, at, string::npos);
            break;
        }
        out.append(text, at, hit - at);
        out.append(to);
        at = hit + from.size();
    }
    return out;
}

string replace_first(string text, string_view from, string_view to) {
    const std::size_t hit = text.find(from);
    if (hit == string::npos) return text;
    text.replace(hit, from.size(), to);
    return text;
}

std::size_t count_nonoverlap(const string &text, string_view needle) {
    if (needle.empty()) return 0;
    std::size_t count = 0;
    std::size_t at = 0;
    while ((at = text.find(needle, at)) != string::npos) {
        ++count;
        at += needle.size();
    }
    return count;
}

vector<string> split_lines(const string &text) {
    vector<string> lines;
    std::size_t at = 0;
    while (true) {
        const std::size_t hit = text.find('\n', at);
        if (hit == string::npos) {
            lines.push_back(text.substr(at));
            break;
        }
        lines.push_back(text.substr(at, hit - at));
        at = hit + 1;
    }
    return lines;
}

string join_lines(const vector<string> &lines) {
    string out;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i != 0) out.push_back('\n');
        out += lines[i];
    }
    return out;
}

std::size_t line_index(const vector<string> &lines, const string &needle) {
    const auto it = std::find(lines.begin(), lines.end(), needle);
    if (it == lines.end()) fail(needle + " not found");
    return static_cast<std::size_t>(it - lines.begin());
}

string read_bytes(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) fail("cannot open " + path.string());
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

void write_bytes(const std::filesystem::path &path, const string &bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) fail("cannot write " + path.string());
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!out) fail("cannot write " + path.string());
}

// Python: text.index(label) then operate on text[at:at+window].
string replace_after(const string &text, const string &label,
                     const vector<string> &variants, const string &patched,
                     std::size_t window = 400) {
    if (text.find(patched) != string::npos) return text;
    std::size_t at = text.find(label);
    if (at == string::npos) fail(label + " not found");
    at += label.size();
    const string block = text.substr(at, window);
    for (const auto &original : variants) {
        if (count_nonoverlap(block, original) == 1) {
            const string replaced = replace_first(block, original, patched);
            return text.substr(0, at) + replaced +
                   (at + window < text.size() ? text.substr(at + window) : string{});
        }
    }
    fail(label + " no longer matches");
}

bool edit(const std::filesystem::path &corpus, const string &unit,
          const std::function<string(const string &)> &change) {
    const std::filesystem::path path =
        corpus / ("generated_unit_" + unit + ".cpp");
    const string raw = read_bytes(path);
    const bool crlf = raw.find("\r\n") != string::npos;
    string text = crlf ? replace_all(raw, "\r\n", "\n") : raw;
    string next = change(text);
    if (next.find("PC FPS patch") != string::npos) {
        vector<string> kept;
        for (const auto &line : split_lines(next)) {
            const string with_newline = line + "\n";
            const bool old_declaration =
                std::find(OLD_DECLARATIONS.begin(), OLD_DECLARATIONS.end(),
                          with_newline) != OLD_DECLARATIONS.end();
            const bool stale_patch_declaration =
                starts_with(line, "extern \"C\"") &&
                line.find("PC FPS patch") != string::npos &&
                with_newline != DECLARATIONS;
            if (!old_declaration && !stale_patch_declaration)
                kept.push_back(line);
        }
        next = join_lines(kept);
        if (next.find(DECLARATIONS) == string::npos) {
            const std::size_t first = next.find("namespace psprecomp");
            if (first == string::npos) fail(unit + ": namespace psprecomp not found");
            next = next.substr(0, first) + DECLARATIONS + next.substr(first);
        }
    }
    if (next == text) return false;
    if (crlf) next = replace_all(next, "\n", "\r\n");
    write_bytes(path, next);
    return true;
}

// --- the two engine getters -------------------------------------------------
string patch_getters(const string &text) {
    string out = replace_after(
        text, "L_088EAC44:\n",
        {"    ctx.set_gpr(2, 0u | 2u);\n",
         "    ctx.set_gpr(2, kon_logic_frame_ticks); // PC FPS patch: ticks "
         "(1/60 s) per logic frame\n"},
        "    ctx.set_gpr(2, kon_logic_frame_ticks); // PC FPS patch: whole ticks "
        "(1/60 s) this logic frame\n");
    return replace_after(
        out, "L_088EAC3C:\n",
        {"    ctx.set_gpr(2, 0u | 30u);\n",
         "    ctx.set_gpr(2, 60u / kon_logic_frame_ticks); // PC FPS patch: "
         "logic frames per second\n"},
        "    ctx.set_gpr(2, kon_logic_fps); // PC FPS patch: logic frames per "
        "second\n");
}

// --- tick getter call sites that are unit conversions (keep 2) --------------
const string KEYFRAME_MARK =
    "    ctx.set_gpr(2, 2u); // PC FPS patch: ticks per 30 FPS keyframe (unit "
    "conversion)\n";

const vector<std::pair<string, vector<string>>> KEYFRAME_SITES = {
    {"0033", {"0888AF9C", "0888AFD8", "0888B010", "0888B04C"}},
    {"0044", {"088B62B8", "088B66A0"}},
    {"0049", {"088CA050", "088CA080"}},
    {"0115", {"089D0104"}},
};

std::function<string(const string &)> patch_keyframes(vector<string> addresses) {
    return [addresses = std::move(addresses)](const string &text) {
        string out = text;
        for (const auto &address : addresses) {
            const string label = "L_" + address + ":\n";
            std::size_t at = out.find(label);
            if (at == string::npos) fail(label + " not found");
            at += label.size();
            if (out.compare(at, KEYFRAME_MARK.size(), KEYFRAME_MARK) == 0) continue;
            const std::size_t from = at > 600 ? at - 600 : 0;
            if (out.substr(from, at - from).find("0x088EAC44u") == string::npos)
                fail(address + " is not the return of a 0x088EAC44 call");
            out.insert(at, KEYFRAME_MARK);
        }
        return out;
    };
}

// --- tick getter call sites that use the ticks as a float -------------------
const vector<std::pair<string, vector<string>>> FLOAT_SITES = {
    {"0060", {"088F426C", "088F4334", "088F440C", "088F524C"}},
    {"0112", {"089C6F30", "089C71B8", "089C720C", "089C746C"}},
    {"0059", {"088F2678"}},
    {"0062", {"088FCA50"}},
};
const string FLOAT_MARK = "// PC FPS patch: fractional ticks";

std::function<string(const string &)> patch_float_ticks(vector<string> addresses) {
    return [addresses = std::move(addresses)](const string &text) {
        vector<string> lines = split_lines(text);
        static const std::regex load_bits(
            R"(^\s*ctx\.fpr\[(\d+)\] = std::bit_cast<float>\(ctx\.gpr\[2\]\);$)");
        static const std::regex int_to_float(
            R"(^(\s*)ctx\.fpr\[(\d+)\] = static_cast<float>\(static_cast<std::int32_t>\(ctx\.fpr_bits\((\d+)\)\)\);$)");
        for (const auto &address : addresses) {
            const std::size_t start = line_index(lines, "L_" + address + ":");
            bool already = false;
            for (std::size_t n = start + 1; n < lines.size() && n < start + 18; ++n)
                if (lines[n].find(FLOAT_MARK) != string::npos) already = true;
            if (already) continue;
            string loaded;
            bool patched = false;
            for (std::size_t n = start + 1; n < lines.size() && n < start + 18; ++n) {
                std::smatch match;
                if (std::regex_match(lines[n], match, load_bits)) {
                    loaded = match[1].str();
                    continue;
                }
                if (std::regex_match(lines[n], match, int_to_float) &&
                    loaded == match[3].str()) {
                    lines[n] = match[1].str() + "ctx.fpr[" + match[2].str() +
                               "] = kon_logic_frame_ticks_f; " + FLOAT_MARK;
                    patched = true;
                    break;
                }
            }
            if (!patched) fail("L_" + address + ": no int-to-float conversion of the ticks");
        }
        return join_lines(lines);
    };
}

// --- tick getter call sites dividing by the ticks ---------------------------
const vector<std::pair<string, vector<string>>> DIVIDE_SITES = {
    {"0120", {"089E67BC", "089E67F0"}},
};
const string DIVIDE_MARK = "// PC FPS patch: divide by fractional ticks";

std::function<string(const string &)> patch_divides(vector<string> addresses) {
    return [addresses = std::move(addresses)](const string &text) {
        vector<string> lines = split_lines(text);
        for (const auto &address : addresses) {
            const std::size_t start = line_index(lines, "L_" + address + ":");
            if (start + 1 >= lines.size()) fail("L_" + address + ": missing line");
            string &line = lines[start + 1];
            if (line.find(DIVIDE_MARK) != string::npos) continue;
            const string stripped = [&] {
                const std::size_t first = line.find_first_not_of(" \t");
                return first == string::npos ? string{} : line.substr(first);
            }();
            if (!starts_with(stripped,
                             "{ const std::int32_t dividend = static_cast<std::int32_t>(ctx.gpr[16]); "
                             "const std::int32_t divisor = static_cast<std::int32_t>(ctx.gpr[2]);"))
                fail("L_" + address + ": expected r16 / ticks");
            line =
                "    ctx.lo = static_cast<std::uint32_t>(static_cast<std::int32_t>("
                "static_cast<float>(static_cast<std::int32_t>(ctx.gpr[16])) / "
                "kon_logic_frame_ticks_f)); ctx.hi = 0u; " + DIVIDE_MARK;
        }
        return join_lines(lines);
    };
}

// --- 2D animation frame += step (frames authored at 30 FPS) -----------------
string patch_2d_animation(const string &text) {
    return replace_after(
        text, "L_088F9834:\n",
        {"    ctx.set_gpr(4, ctx.gpr[4] + ctx.gpr[6]);\n",
         "    ctx.set_gpr(4, ctx.gpr[4] + (kon_logic_half_frame ? 0u : "
         "ctx.gpr[6])); // PC FPS patch: 2D animation frame += step\n"},
        "    ctx.set_gpr(4, ctx.gpr[4] + ctx.gpr[6] * kon_logic_step30); // PC "
        "FPS patch: 2D animation frame += step per 30 FPS frame\n");
}

// --- per-frame +/-1 timers authored in 30 FPS frames ------------------------
struct TimerSite {
    string unit;
    string label;
    int offset;
    int step;
};

// Excluded: 0060 L_088F6AAC [+40] is the 2D sprite list / vertex double-buffer
// flip `(buf + 1) & 1`, not a 30 FPS timer.
const vector<TimerSite> FRAME_TIMERS = {
    {"0059", "088F17E0", 3912, 1},
    {"0078", "0893CB68", 20, 1},    {"0113", "089CA7D4", 1352, 1},
    {"0113", "089CAE98", 1348, 1},  {"0093", "0897877C", 104, -1},
    {"0093", "0897887C", 108, -1},  {"0090", "0896CDD0", 0, -1},
    {"0037", "0889827C", 128, -1},  {"0037", "088982CC", 130, -1},
    {"0040", "088A5F64", 16, -1},   {"0037", "0889845C", 74, -1},
    {"0089", "0896BB4C", 56, -1},   {"0090", "0896CD08", 104, -1},
    {"0009", "08828F68", 16, 1},    {"0026", "0886C280", 64, -1},
    {"0026", "0886C2D0", 64, -1},   {"0024", "08864048", 200, -1},
    {"0024", "08866770", 80, -1},
    {"0090", "0896CBF8", 104, -1},
    {"0004", "08814948", 140, -1},   {"0008", "088267C4", 220, -1},
};
string revert_2d_buffer_swap(const string &text) {
    return replace_all(
        text,
        "    ctx.set_gpr(5, ctx.gpr[5] + kon_logic_step30); // PC FPS patch: 30 FPS frame timer (offset 40 )\n",
        "    ctx.set_gpr(5, ctx.gpr[5] + static_cast<std::uint32_t>(1));\n");
}
const string TIMER_MARK = "// PC FPS patch: 30 FPS frame timer";

std::function<string(const string &)> patch_timers(vector<TimerSite> entries) {
    return [entries = std::move(entries)](const string &text) {
        vector<string> lines = split_lines(text);
        static const std::regex old_timer(
            R"(^(\s*)ctx\.set_gpr\((\d+), ctx\.gpr\[(\d+)\] \+ \(kon_logic_half_frame \? 0u : [^)]*\)?\)\); // PC FPS patch: 30 FPS frame timer \(offset (\d+) \)$)");
        static const std::regex plain_timer(
            R"(^(\s*)ctx\.set_gpr\((\d+), ctx\.gpr\[(\d+)\] \+ static_cast<std::uint32_t>\((-?1)\)\);$)");
        for (const auto &entry : entries) {
            const std::size_t start = line_index(lines, "L_" + entry.label + ":");
            const char sign = entry.step > 0 ? '+' : '-';
            bool done = false;
            for (std::size_t n = start + 1; n < lines.size(); ++n) {
                const string &line = lines[n];
                if (starts_with(line, "L_"))
                    fail("L_" + entry.label + ": no +/-1 update of offset " +
                         std::to_string(entry.offset));
                if (line.find(TIMER_MARK) != string::npos &&
                    line.find("kon_logic_step30") != string::npos &&
                    line.find("(offset " + std::to_string(entry.offset) + " )") !=
                        string::npos) {
                    done = true;
                    break;
                }
                std::smatch match;
                string indent;
                string destination;
                string source;
                bool matched = false;
                if (std::regex_match(line, match, old_timer) &&
                    std::stoi(match[4].str()) == entry.offset) {
                    indent = match[1].str();
                    destination = match[2].str();
                    source = match[3].str();
                    matched = true;
                } else if (std::regex_match(line, match, plain_timer) &&
                           std::stoi(match[4].str()) == entry.step) {
                    const string reg = match[2].str();
                    const string offset_text = std::to_string(entry.offset);
                    const vector<string> casts = {"", "static_cast<std::uint16_t>(",
                                                  "static_cast<std::uint8_t>("};
                    bool stores = false;
                    for (std::size_t k = n + 1; k < lines.size() && k < n + 12; ++k)
                        for (const auto &cast : casts)
                            if (lines[k].find("static_cast<std::uint32_t>(" +
                                              offset_text + "), " + cast +
                                              "ctx.gpr[" + reg + "]") != string::npos)
                                stores = true;
                    if (stores) {
                        indent = match[1].str();
                        destination = match[2].str();
                        source = match[3].str();
                        matched = true;
                    }
                }
                if (!matched) continue;
                lines[n] = indent + "ctx.set_gpr(" + destination + ", ctx.gpr[" +
                           source + "] " + sign + " kon_logic_step30); " +
                           TIMER_MARK + " (offset " + std::to_string(entry.offset) +
                           " )";
                done = true;
                break;
            }
            if (!done)
                fail("L_" + entry.label + ": no +/-1 update of offset " +
                     std::to_string(entry.offset));
        }
        return join_lines(lines);
    };
}

// --- `x += (target - x) / 2` smoothing --------------------------------------
struct SmoothSite {
    string unit;
    string label;
    int reg;
};

const vector<SmoothSite> SMOOTH_SITES = {
    {"0115", "L_089D01A4:\n", 16},
    {"0044", "L_088B6760:\n", 19},
};

std::function<string(const string &)> patch_smoothing(vector<SmoothSite> sites) {
    return [sites = std::move(sites)](const string &text) {
        string out = text;
        for (const auto &site : sites) {
            const string shift =
                "static_cast<std::uint32_t>(static_cast<std::int32_t>(ctx.gpr[6]) "
                ">> 1u)";
            const string reg = std::to_string(site.reg);
            out = replace_after(
                out, site.label,
                {"    ctx.set_gpr(" + reg + ", " + shift + ");\n",
                 "    ctx.set_gpr(" + reg +
                     ", kon_logic_frame_ticks == 1u ? "
                     "kon_smooth_step(ctx.gpr[6]) : " +
                     shift + "); // PC FPS patch: smoothing\n"},
                "    ctx.set_gpr(" + reg +
                    ", kon_logic_fps == 30u ? " + shift +
                    " : kon_smooth_step(ctx.gpr[6])); // PC FPS patch: "
                    "frame-rate independent smoothing\n");
        }
        return out;
    };
}

// --- pad auto-repeat (0x089F803C) -------------------------------------------
const string PAD_MARK = "// PC FPS patch: pad repeat in 30 FPS frames";

string patch_pad_repeat(const string &text) {
    if (text.find(PAD_MARK) != string::npos) return text;
    vector<string> lines = split_lines(text);
    const auto after = [&lines](const string &label, const string &original,
                                const string &patched) {
        const std::size_t start = line_index(lines, label + ":");
        for (std::size_t n = start + 1; n < lines.size() && n < start + 6; ++n) {
            if (lines[n] == original) {
                lines[n] = patched;
                return;
            }
        }
        fail(label + ": " + original + " not found");
    };
    const string inc =
        "    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(1));";
    after("L_089F81F0", inc,
          "    kon_pad_hold_before = ctx.gpr[4]; ctx.set_gpr(4, ctx.gpr[4] + "
          "(ctx.gpr[4] == 0u ? 1u : kon_logic_step30)); " + PAD_MARK);
    after("L_089F8204", "    ctx.set_gpr(4, ctx.gpr[2] & 255u);",
          "    ctx.set_gpr(4, ctx.gpr[2] & 255u); kon_pad_repeat_due = "
          "ctx.gpr[4] != kon_pad_hold_before || kon_logic_step30 != 0u; " +
              PAD_MARK);
    after("L_089F8224",
          "    ctx.set_gpr(5, rt.memory().aot_load32(ctx.gpr[21] + "
          "static_cast<std::uint32_t>(4)));",
          "    ctx.set_gpr(5, kon_pad_repeat_due ? "
          "rt.memory().aot_load32(ctx.gpr[21] + static_cast<std::uint32_t>(4)) "
          ": 0u); " +
              PAD_MARK);
    after("L_089F826C", inc,
          "    ctx.set_gpr(4, ctx.gpr[4] + (ctx.gpr[4] == 0u ? 1u : "
          "kon_logic_step30)); " +
              PAD_MARK);
    return join_lines(lines);
}

// --- per-frame state functions run at the original 30 FPS cadence -----------
const vector<std::pair<string, vector<string>>> GATED_FUNCTIONS = {
    {"0038", {"0889CA54"}},
    {"0036", {"08894A00", "08894AE8"}},
};
const string GATE_MARK = "// PC FPS patch: 30 FPS state update";
const string GATE_RETURN =
    "    if (kon_logic_step30 == 0u) { jump_target = ctx.gpr[31]; local_pc = "
    "jump_target; if (++local_transfers < 2048u) { entry_id = 0u; goto "
    "LOCAL_DISPATCH; } ctx.pc = jump_target; return; } " + GATE_MARK;

std::function<string(const string &)> patch_gates(vector<string> addresses) {
    return [addresses = std::move(addresses)](const string &text) {
        vector<string> lines = split_lines(text);
        for (const auto &address : addresses) {
            const std::size_t start = line_index(lines, "L_" + address + ":");
            if (start + 1 < lines.size() &&
                lines[start + 1].find(GATE_MARK) != string::npos)
                continue;
            if (start + 1 >= lines.size() ||
                lines[start + 1].find("ctx.set_gpr(29, ctx.gpr[29] + "
                                      "static_cast<std::uint32_t>(-") == string::npos)
                fail("L_" + address + ": not a function entry");
            lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(start) + 1,
                         GATE_RETURN);
        }
        return join_lines(lines);
    };
}

// --- logic FPS read as a duration unit for a 30 FPS timer -------------------
const string FPS30_MARK =
    "// PC FPS patch: 30 FPS frames for a 30 FPS timer";
const vector<string> FPS_AS_30 = {"L_0896B1E4", "L_0896B980", "L_0896BC80"};

std::function<string(const string &)> patch_fps_as_30(vector<string> labels) {
    return [labels = std::move(labels)](const string &text) {
        vector<string> lines = split_lines(text);
        for (const auto &label : labels) {
            const std::size_t start = line_index(lines, label + ":");
            if (start + 1 < lines.size() &&
                lines[start + 1].find(FPS30_MARK) != string::npos)
                continue;
            if (start + 1 >= lines.size() ||
                lines[start + 1] != "    ctx.set_gpr(4, ctx.gpr[2] + ctx.gpr[2]);")
                fail(label + ": unexpected use of the FPS getter");
            lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(start) + 1,
                         "    ctx.set_gpr(2, 30u); " + FPS30_MARK);
        }
        return join_lines(lines);
    };
}

// --- "PLEASE WAIT" menu loading screen --------------------------------------
const string MENU_LOAD_MARK =
    "// PC FPS patch: 30 FPS frames for the menu loading screen";

string patch_menu_load(const string &text) {
    if (text.find(MENU_LOAD_MARK) != string::npos) return text;
    const string label = "L_0886B128:\n";
    std::size_t at = text.find(label);
    if (at == string::npos) fail(label + " not found");
    at += label.size();
    const string expected =
        "    rt.memory().aot_store32(ctx.gpr[16] + "
        "static_cast<std::uint32_t>(64), ctx.gpr[2]);\n";
    if (text.compare(at, expected.size(), expected) != 0)
        fail("L_0886B128: unexpected FPS store");
    return text.substr(0, at) + "    ctx.set_gpr(2, 30u); " + MENU_LOAD_MARK +
           "\n" + text.substr(at);
}

// --- other per-frame countdowns ---------------------------------------------
struct CountdownSite {
    string unit;
    string label;
    string original;
    string patched;
};

const vector<CountdownSite> COUNTDOWNS = {
    {"0040", "L_088A5E64",
     "    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(-1));",
     "    ctx.set_gpr(4, ctx.gpr[4] > kon_logic_step30 ? ctx.gpr[4] - "
     "kon_logic_step30 : 0u);"},
    {"0031", "L_088813A0",
     "    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(-1));",
     "    ctx.set_gpr(4, ctx.gpr[4] - kon_logic_step30);"},
    {"0031", "L_088813C8",
     "    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(-1));",
     "    ctx.set_gpr(4, ctx.gpr[4] - kon_logic_step30);"},
    {"0039", "L_088A0764",
     "    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(-1));",
     "    ctx.set_gpr(4, ctx.gpr[4] - kon_logic_step30);"},
    {"0043", "L_088B1970",
     "    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(-1));",
     "    ctx.set_gpr(4, ctx.gpr[4] - kon_logic_step30);"},
    {"0004", "L_0881797C",
     "    ctx.set_gpr(4, ctx.gpr[4] + static_cast<std::uint32_t>(-1));",
     "    ctx.set_gpr(4, ctx.gpr[4] - kon_logic_step30);"},
};
const string COUNTDOWN_MARK =
    "// PC FPS patch: countdown in 30 FPS frames";

std::function<string(const string &)> patch_countdowns(vector<CountdownSite> entries) {
    return [entries = std::move(entries)](const string &text) {
        vector<string> lines = split_lines(text);
        for (const auto &entry : entries) {
            const std::size_t start = line_index(lines, entry.label + ":");
            bool done = false;
            for (std::size_t n = start + 1; n < lines.size() && n < start + 12; ++n) {
                if (lines[n].find(COUNTDOWN_MARK) != string::npos) {
                    done = true;
                    break;
                }
                if (lines[n] == entry.original) {
                    lines[n] = entry.patched + " " + COUNTDOWN_MARK;
                    done = true;
                    break;
                }
            }
            if (!done) fail(entry.label + ": " + entry.original + " not found");
        }
        return join_lines(lines);
    };
}

// --- per-frame increments scaled by elapsed time ----------------------------
struct ScaledSite {
    string unit;
    string label;
    string original;
    string step;
};

const vector<ScaledSite> SCALED_STEPS = {
    {"0060", "L_088F4254",
     "    ctx.fpr[12] = ctx.fpr[12] + ctx.fpr[13];", "ctx.fpr[13]"},
    {"0060", "L_088F44A8",
     "    ctx.fpr[12] = ctx.fpr[12] + ctx.fpr[13];", "ctx.fpr[13]"},
    {"0059", "L_088F25E8",
     "    ctx.fpr[13] = ctx.fpr[13] + ctx.fpr[16];", "ctx.fpr[16]"},
};
const string SCALE_MARK = "// PC FPS patch: step per 30 FPS frame";

std::function<string(const string &)> patch_scaled(vector<ScaledSite> entries) {
    return [entries = std::move(entries)](const string &text) {
        vector<string> lines = split_lines(text);
        for (const auto &entry : entries) {
            const std::size_t start = line_index(lines, entry.label + ":");
            bool done = false;
            for (std::size_t n = start + 1; n < lines.size() && n < start + 12; ++n) {
                if (lines[n].find(SCALE_MARK) != string::npos) {
                    done = true;
                    break;
                }
                if (lines[n] == entry.original) {
                    const std::size_t eq = entry.original.find(" = ");
                    if (eq == string::npos) fail(entry.label + ": unexpected line");
                    const string target = entry.original.substr(0, eq);
                    const string rhs = entry.original.substr(eq + 3);
                    const std::size_t plus = rhs.find(" + ");
                    if (plus == string::npos) fail(entry.label + ": unexpected line");
                    const string base = rhs.substr(0, plus);
                    lines[n] = target + " = " + base + " + " + entry.step +
                               " * (kon_logic_frame_ticks_f * 0.5f); " + SCALE_MARK;
                    done = true;
                    break;
                }
            }
            if (!done) fail(entry.label + ": " + entry.original + " not found");
        }
        return join_lines(lines);
    };
}

vector<std::pair<string, vector<string>>> group_by_unit(
    const vector<std::pair<string, string>> &sites) {
    vector<std::pair<string, vector<string>>> groups;
    for (const auto &[unit, label] : sites) {
        auto it = std::find_if(groups.begin(), groups.end(),
                               [&](const auto &g) { return g.first == unit; });
        if (it == groups.end()) {
            groups.push_back({unit, {label}});
        } else {
            it->second.push_back(label);
        }
    }
    return groups;
}

int apply(const std::filesystem::path &corpus) {
    vector<string> changed;
    const auto run = [&](const string &unit,
                         const std::function<string(const string &)> &change) {
        if (edit(corpus, unit, change)) changed.push_back(unit);
    };
    run("0057", patch_getters);
    for (const auto &[unit, addresses] : KEYFRAME_SITES)
        run(unit, patch_keyframes(addresses));
    for (const auto &[unit, addresses] : FLOAT_SITES)
        run(unit, patch_float_ticks(addresses));
    for (const auto &[unit, addresses] : DIVIDE_SITES)
        run(unit, patch_divides(addresses));
    run("0061", patch_2d_animation);
    run("0060", revert_2d_buffer_swap);
    {
        vector<std::pair<string, string>> timers;
        for (const auto &timer : FRAME_TIMERS) timers.push_back({timer.unit, timer.label});
        for (const auto &[unit, labels] : group_by_unit(timers)) {
            vector<TimerSite> subset;
            for (const auto &timer : FRAME_TIMERS)
                if (timer.unit == unit) subset.push_back(timer);
            run(unit, patch_timers(subset));
        }
    }
    {
        vector<SmoothSite> smooth = SMOOTH_SITES;
        std::sort(smooth.begin(), smooth.end(),
                  [](const auto &a, const auto &b) { return a.unit < b.unit; });
        vector<string> units;
        for (const auto &site : smooth)
            if (units.empty() || units.back() != site.unit) units.push_back(site.unit);
        for (const auto &unit : units) {
            vector<SmoothSite> subset;
            for (const auto &site : smooth)
                if (site.unit == unit) subset.push_back(site);
            run(unit, patch_smoothing(subset));
        }
    }
    run("0125", patch_pad_repeat);
    run("0089", patch_fps_as_30(FPS_AS_30));
    run("0025", patch_menu_load);
    {
        vector<CountdownSite> sorted = COUNTDOWNS;
        std::sort(sorted.begin(), sorted.end(),
                  [](const auto &a, const auto &b) { return a.unit < b.unit; });
        vector<string> units;
        for (const auto &site : sorted)
            if (units.empty() || units.back() != site.unit) units.push_back(site.unit);
        for (const auto &unit : units) {
            vector<CountdownSite> subset;
            for (const auto &site : sorted)
                if (site.unit == unit) subset.push_back(site);
            run(unit, patch_countdowns(subset));
        }
    }
    {
        vector<ScaledSite> sorted = SCALED_STEPS;
        std::sort(sorted.begin(), sorted.end(),
                  [](const auto &a, const auto &b) { return a.unit < b.unit; });
        vector<string> units;
        for (const auto &site : sorted)
            if (units.empty() || units.back() != site.unit) units.push_back(site.unit);
        for (const auto &unit : units) {
            vector<ScaledSite> subset;
            for (const auto &site : sorted)
                if (site.unit == unit) subset.push_back(site);
            run(unit, patch_scaled(subset));
        }
    }
    {
        vector<std::pair<string, string>> gates;
        for (const auto &[unit, addresses] : GATED_FUNCTIONS)
            for (const auto &address : addresses) gates.push_back({unit, address});
        std::sort(gates.begin(), gates.end(),
                  [](const auto &a, const auto &b) { return a.first < b.first; });
        for (const auto &[unit, labels] : group_by_unit(gates)) {
            vector<string> addresses;
            for (const auto &[u, address] : gates)
                if (u == unit) addresses.push_back(address);
            (void)labels;
            run(unit, patch_gates(addresses));
        }
    }

    string corpus_text;
    vector<std::filesystem::path> units;
    for (const auto &entry : std::filesystem::directory_iterator(corpus)) {
        const string name = entry.path().filename().string();
        if (starts_with(name, "generated_unit_") && entry.path().extension() == ".cpp")
            units.push_back(entry.path());
    }
    std::sort(units.begin(), units.end());
    for (const auto &path : units) corpus_text += read_bytes(path);
    if (corpus_text.find("kon_logic_half_frame") != string::npos)
        fail("stale 60 FPS-only patch left behind");

    const std::map<string, std::pair<std::size_t, std::size_t>> checks = {
        {"fps30", {count_nonoverlap(corpus_text, FPS30_MARK), FPS_AS_30.size()}},
        {"menu_load", {count_nonoverlap(corpus_text, MENU_LOAD_MARK), 1}},
        {"countdowns", {count_nonoverlap(corpus_text, COUNTDOWN_MARK), COUNTDOWNS.size()}},
        {"scaled", {count_nonoverlap(corpus_text, SCALE_MARK), SCALED_STEPS.size()}},
        {"gates", {count_nonoverlap(corpus_text, GATE_MARK),
                   [&] {
                       std::size_t n = 0;
                       for (const auto &[unit, addresses] : GATED_FUNCTIONS)
                           n += addresses.size();
                       return n;
                   }()}},
        {"pad", {count_nonoverlap(corpus_text, PAD_MARK), 4}},
        {"timers", {count_nonoverlap(corpus_text, TIMER_MARK), FRAME_TIMERS.size()}},
        {"float", {count_nonoverlap(corpus_text, FLOAT_MARK),
                   [&] {
                       std::size_t n = 0;
                       for (const auto &[unit, addresses] : FLOAT_SITES)
                           n += addresses.size();
                       return n;
                   }()}},
        {"divide", {count_nonoverlap(corpus_text, DIVIDE_MARK),
                    [&] {
                        std::size_t n = 0;
                        for (const auto &[unit, addresses] : DIVIDE_SITES)
                            n += addresses.size();
                        return n;
                    }()}},
        {"keyframe", {count_nonoverlap(corpus_text, KEYFRAME_MARK),
                      [&] {
                          std::size_t n = 0;
                          for (const auto &[unit, addresses] : KEYFRAME_SITES)
                              n += addresses.size();
                          return n;
                      }()}},
    };
    for (const auto &[name, pair] : checks)
        if (pair.first != pair.second)
            fail("patch counts " + name + " " + std::to_string(pair.first) +
                 " != " + std::to_string(pair.second));

    std::sort(changed.begin(), changed.end());
    changed.erase(std::unique(changed.begin(), changed.end()), changed.end());
    string changed_text;
    for (const auto &unit : changed)
        changed_text += (changed_text.empty() ? "" : ", ") + unit;
    std::cout << "patched units: "
              << (changed.empty() ? "none (already patched)" : changed_text)
              << " {fps30: " << checks.at("fps30").first
              << ", menu_load: " << checks.at("menu_load").first
              << ", countdowns: " << checks.at("countdowns").first
              << ", scaled: " << checks.at("scaled").first
              << ", gates: " << checks.at("gates").first
              << ", pad: " << checks.at("pad").first
              << ", timers: " << checks.at("timers").first
              << ", float: " << checks.at("float").first
              << ", divide: " << checks.at("divide").first
              << ", keyframe: " << checks.at("keyframe").first << "}\n";
    return 0;
}

}  // namespace

int main(int argc, char **argv) {
    try {
        if (argc > 2) {
            std::cerr << "usage: logic_rate_patch [corpus-dir]\n";
            return 2;
        }
        const std::filesystem::path corpus =
            argc == 2 ? std::filesystem::path(argv[1])
                      : std::filesystem::path("work/recompiled_corrected");
        return apply(corpus);
    } catch (const std::exception &error) {
        std::cerr << "logic_rate_patch: " << error.what() << "\n";
        return 1;
    }
}

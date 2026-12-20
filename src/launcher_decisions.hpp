#pragma once
// Pure decisions of the Windows launcher (no Windows headers): when to show
// the release notes once per version, when to warn about a newer release and
// when a finished game process counts as an unexpected failure. Keeping them
// here lets native_launcher_test exercise every case without a network or UI.
#include "version_info.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
namespace kon::launcher_decisions {
inline constexpr const char* kNotesSeenKey = "notes_seen";
inline constexpr const char* kCrashNotifiedFile = "config/ultimo_fallo_avisado.txt";
inline constexpr const char* kCrashNotifiedKey = "informe";

enum class NotesPromptDecision { None, Show, MarkSeenOnly };
struct NotesPromptState {
    std::string installed_version;
    std::optional<std::string> notes_seen;
    bool previous_installation = false;
};
inline NotesPromptDecision decide_notes_prompt(const NotesPromptState& state) {
    if (state.installed_version.empty()) return NotesPromptDecision::None;
    if (state.notes_seen && *state.notes_seen == state.installed_version) return NotesPromptDecision::None;
    if (state.notes_seen) return NotesPromptDecision::Show;
    // No key yet: an existing installation comes from an earlier version and
    // must see the notes once; a clean install only stores the version.
    return state.previous_installation ? NotesPromptDecision::Show : NotesPromptDecision::MarkSeenOnly;
}

inline bool should_notify_update(std::string_view installed_version, std::string_view latest_tag,
                                 std::string_view skipped_tag, bool notify_on_open) {
    if (!notify_on_open || latest_tag.empty()) return false;
    const auto current = Version::parse(std::string(installed_version));
    const auto latest = Version::parse(std::string(latest_tag));
    if (!current || !latest || !(*current < *latest)) return false;
    if (!skipped_tag.empty() && skipped_tag == latest_tag) return false;
    return true;
}

// K-On's native probe returns 2 for every normal stop (window closed, exit to
// the launcher from the F1 menu, result/language restart) and 0 on the
// headless install path. Anything else is treated as an abnormal exit code.
inline bool normal_game_exit(unsigned long exit_code) { return exit_code == 0 || exit_code == 2; }

// Stable mark of a crash report so the launcher remembers the last report it
// already offered to report, also across restarts (launcher closed while the
// game ran). Not a security hash: only change detection.
inline std::string report_mark(std::string_view content) {
    std::uint64_t hash = 1469598103934665603ull;
    for (unsigned char c : content) { hash ^= c; hash *= 1099511628211ull; }
    static constexpr char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(20);
    for (int shift = 60; shift >= 0; shift -= 4) out += hex[(hash >> shift) & 15];
    out += ':';
    out += std::to_string(content.size());
    return out;
}

struct CrashNoticeState {
    unsigned long exit_code = 0;
    bool new_crash_report = false;
    bool report_exists = false;
    std::string report_mark;
    std::string notified_mark;
};
inline bool should_notify_crash(const CrashNoticeState& state) {
    const bool report_changed = state.report_exists && !state.report_mark.empty()
        && state.report_mark != state.notified_mark;
    if (state.new_crash_report) {
        // The same report content already offered (no new evidence) is not
        // asked twice; a rewritten report has a different mark.
        if (state.report_exists && !state.report_mark.empty() && !state.notified_mark.empty()
            && state.report_mark == state.notified_mark) return false;
        return true;
    }
    if (report_changed) return true;
    return !normal_game_exit(state.exit_code);
}
inline bool should_notify_pending_report(bool report_exists, std::string_view report_mark,
                                         std::string_view notified_mark) {
    return report_exists && !report_mark.empty() && report_mark != notified_mark;
}
} // namespace kon::launcher_decisions

#pragma once
// Pure decisions of the automatic video configuration shared by the Windows
// launcher and its tests (no Windows headers). See docs/AUTOAJUSTE.md.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>
namespace kon::launcher_video_auto {
inline constexpr const char* kVideoAutoKey = "video_auto";
inline constexpr const char* kLogicFpsKey = "logic_fps";
inline constexpr const char* kInternalScaleKey = "internal_scale";
inline constexpr const char* kAutoFpsKey = "auto_fps";
inline constexpr const char* kAutoScaleKey = "auto_scale";
inline constexpr const char* kAutoHzKey = "auto_hz";

struct Settings {
    std::optional<std::string> video_auto, logic_fps, internal_scale;
    std::optional<std::string> auto_fps, auto_scale, auto_hz;
};

// Missing video_auto: a clean installation (neither logic_fps nor
// internal_scale) starts automatic; any saved value means the player chose.
inline bool is_auto(const Settings& s) {
    if (s.video_auto) return *s.video_auto == "1";
    return !s.logic_fps.has_value() && !s.internal_scale.has_value();
}

inline std::optional<unsigned> parse_uint(const std::optional<std::string>& value) {
    if (!value || value->empty()) return std::nullopt;
    std::uint64_t result = 0;
    for (const char c : *value) {
        if (c < '0' || c > '9') return std::nullopt;
        result = result * 10u + std::uint64_t(c - '0');
        if (result > 0xFFFFFFFFull) return std::nullopt;
    }
    return unsigned(result);
}

// Refresh rate rounded to whole hertz; an unusable reading falls back to 60.
inline unsigned rounded_hz(double monitor_hz) {
    if (!std::isfinite(monitor_hz) || monitor_hz <= 0.0) return 60u;
    const double rounded = std::floor(monitor_hz + 0.5);
    if (rounded > 1000.0) return 1000u;
    return unsigned(rounded);
}

// Smallest integer scale 1..4 whose internal height (272 px per step) covers
// at least 95 % of the screen height. Comparing with exact integers avoids
// floating-point boundary surprises.
inline unsigned predicted_scale(unsigned monitor_height) {
    const std::uint64_t needed = std::uint64_t(monitor_height) * 19u;
    for (unsigned scale = 1; scale <= 4; ++scale) {
        if (std::uint64_t(scale) * 272u * 20u >= needed) return scale;
    }
    return 4u;
}

struct PredictedVideo {
    unsigned fps = 60;
    unsigned scale = 1;
};

// Automatic target for this monitor. Learned values are used for a matching
// screen frequency when present; otherwise defaults start from the monitor.
inline PredictedVideo predict_video(const Settings& s, double monitor_hz, unsigned monitor_height) {
    const unsigned hz = std::clamp(rounded_hz(monitor_hz), 30u, 240u), top = predicted_scale(monitor_height);
    PredictedVideo out{hz, top};
    if (const auto saved_hz = parse_uint(s.auto_hz); saved_hz && *saved_hz == hz) {
        // Both or neither, as AutoVideo::start reads them.
        const auto saved_fps = parse_uint(s.auto_fps), saved_scale = parse_uint(s.auto_scale);
        if (saved_fps && *saved_fps >= 30 && saved_scale && *saved_scale > 0)
            out = {std::min(*saved_fps, hz), std::min(*saved_scale, top)};
    }
    return out;
}

using Changes = std::map<std::string, std::string>;

// Choosing FPS or resolution by hand only marks the mode as manual.
inline Changes manual_changes() {
    return {{kVideoAutoKey, "0"}};
}

// Returning to automatic clears what was learned so the engine recalculates.
inline Changes auto_changes() {
    return {{kVideoAutoKey, "1"}, {kAutoFpsKey, "0"}, {kAutoScaleKey, "0"}};
}

// auto_fps/auto_scale are reset only when the saved mode was manual.
inline bool should_reset_auto_learning(bool auto_now, bool previously_auto) {
    return auto_now && !previously_auto;
}

// Manual FPS list always offers the monitor's real frequency when missing.
inline std::vector<unsigned> manual_fps_values(unsigned monitor_hz) {
    std::vector<unsigned> values{30, 60, 120, 165};
    if (monitor_hz >= 30 && std::find(values.begin(), values.end(), monitor_hz) == values.end())
        values.push_back(monitor_hz);
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    return values;
}
} // namespace kon::launcher_video_auto

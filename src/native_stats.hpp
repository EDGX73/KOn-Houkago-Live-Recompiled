#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <string_view>
// On-screen statistics. Each one is a separate switch in config/settings.ini.
// The runtime measures what only it knows (speed, frame times, resolution);
// the rest is read by each platform without special permissions.
namespace kon {
enum class Stat : unsigned { Fps, Speed, Resolution, Temperature, FrameTime, Cpu, Memory, Battery, Count };
inline constexpr std::array<const char*, unsigned(Stat::Count)> kStatKeys{
    "show_fps", "stat_speed", "stat_resolution", "stat_temperature",
    "stat_frametime", "stat_cpu", "stat_memory", "stat_battery"};
inline constexpr unsigned stat_bit(Stat s) { return 1u << unsigned(s); }
inline std::atomic<unsigned>& stats_mask() { // every statistic except FPS, which keeps its own switch
    static std::atomic<unsigned> mask{0};
    return mask;
}

struct StatsValues {
    std::atomic<double> speed_percent{0.0}, frame_ms{0.0}, worst_ms{0.0}; // 0: not measured yet
    std::atomic<unsigned> width{0}, height{0};                           // image shown, before the screen scales it
    static StatsValues& instance() { static StatsValues values; return values; }
};

// Game thread, once per logic frame. Speed is game time advanced over real
// time: the game advances by elapsed time, so it stays at 100 % with low FPS
// and only drops when the game really runs slower.
class StatsSampler {
public:
    static constexpr double kTickUs = 1001000.0 / 60.0;
    void frame(std::uint64_t now_us, double published_ticks) {
        if (!have_ || now_us <= last_ || now_us - last_ > 2000000u) { restart(now_us, published_ticks); return; }
        const double ms = double(now_us - last_) / 1000.0;
        last_ = now_us;
        ++frames_;
        worst_ = std::max(worst_, ms);
        const auto elapsed = now_us - start_;
        if (elapsed < 1000000u) return;
        auto& out = StatsValues::instance();
        out.speed_percent.store((published_ticks - ticks_) * kTickUs * 100.0 / double(elapsed), std::memory_order_relaxed);
        out.frame_ms.store(double(elapsed) / 1000.0 / frames_, std::memory_order_relaxed);
        out.worst_ms.store(worst_, std::memory_order_relaxed);
        restart(now_us, published_ticks);
    }
private:
    void restart(std::uint64_t now_us, double ticks) { have_ = true; start_ = last_ = now_us; ticks_ = ticks; frames_ = 0; worst_ = 0.0; }
    bool have_ = false;
    std::uint64_t start_ = 0, last_ = 0;
    double ticks_ = 0.0, worst_ = 0.0;
    unsigned frames_ = 0;
};
} // namespace kon

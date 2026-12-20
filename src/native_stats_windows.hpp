#pragma once
#include "native_game_menu.hpp"
#include "native_stats.hpp"
#include "ui_text.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <cstdint>
#include <cwchar>
#include <optional>
#include <string>
#include <vector>
// Windows side of the statistics: process CPU and memory, battery, and the GPU
// temperature that the graphics driver gives Windows (the figure Task Manager
// shows). No driver of our own, no administrator rights. Many integrated GPUs
// report nothing; the statistic then says so. The CPU temperature is not
// offered: Windows has no unprivileged way to read it.
namespace kon {
class WindowsStats {
public:
    // Presentation thread, about once per second.
    void sample(unsigned mask, const std::string& adapter) {
        const auto now = GetTickCount64();
        if (mask & stat_bit(Stat::Cpu)) {
            FILETIME created, exited, kernel, user;
            if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
                const auto wide = [](const FILETIME& t) { return (std::uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
                const auto busy = wide(kernel) + wide(user); // 100 ns
                if (cpu_at_ && now > cpu_at_ && busy >= cpu_busy_)
                    cpu_ = double(busy - cpu_busy_) / 100.0 / double(now - cpu_at_) / std::max<DWORD>(1, GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
                cpu_at_ = now; cpu_busy_ = busy;
            }
        } else { cpu_at_ = 0; cpu_.reset(); }
        if (mask & stat_bit(Stat::Memory)) {
            PROCESS_MEMORY_COUNTERS counters{};
            if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof counters)) memory_mb_ = unsigned(counters.WorkingSetSize >> 20);
        }
        if (mask & stat_bit(Stat::Battery)) {
            SYSTEM_POWER_STATUS power{};
            battery_ = GetSystemPowerStatus(&power) && power.BatteryLifePercent <= 100 ? std::optional<unsigned>(power.BatteryLifePercent) : std::nullopt;
        }
        if (mask & stat_bit(Stat::Temperature)) temperature_ = gpu_temperature(adapter);
    }
    // One statistic per line, in a fixed order.
    std::wstring text(unsigned mask, bool show_fps, double fps) const {
        std::wstring out;
        wchar_t line[96];
        const auto add = [&out](const wchar_t* s) { if (!out.empty()) out += L'\n'; out += s; };
        const auto& v = StatsValues::instance();
        const wchar_t* none = tr(L"no disponible", L"not available");
        if (show_fps && !GameMenu::instance().paused.load()) { if (fps >= 0) std::swprintf(line, 96, L"%.1f FPS", fps); else std::swprintf(line, 96, L"-- FPS"); add(line); }
        if (mask & stat_bit(Stat::Speed)) {
            if (const auto s = v.speed_percent.load(std::memory_order_relaxed); s > 0) std::swprintf(line, 96, L"%ls %.0f %%", tr(L"Velocidad", L"Speed"), s);
            else std::swprintf(line, 96, L"%ls --", tr(L"Velocidad", L"Speed"));
            add(line);
        }
        if (mask & stat_bit(Stat::Resolution)) {
            const auto width = v.width.load(), height = v.height.load();
            if (width && height) std::swprintf(line, 96, L"%u×%u", width, height);
            else std::swprintf(line, 96, L"%ls", none);
            add(line);
        }
        if (mask & stat_bit(Stat::FrameTime)) {
            const auto frame = v.frame_ms.load(std::memory_order_relaxed), worst = v.worst_ms.load(std::memory_order_relaxed);
            if (frame > 0.0) std::swprintf(line, 96, tr(L"%.1f ms (máx. %.1f)", L"%.1f ms (max %.1f)"), frame, worst);
            else std::swprintf(line, 96, L"%ls", none);
            add(line);
        }
        if (mask & stat_bit(Stat::Temperature)) {
            if (temperature_) std::swprintf(line, 96, L"GPU %.0f °C", *temperature_); else std::swprintf(line, 96, L"%ls %ls", tr(L"Temp. GPU", L"GPU temp"), none);
            add(line);
        }
        if (mask & stat_bit(Stat::Cpu)) { if (cpu_) std::swprintf(line, 96, L"CPU %.0f %%", *cpu_); else std::swprintf(line, 96, L"CPU --"); add(line); }
        if (mask & stat_bit(Stat::Memory)) { std::swprintf(line, 96, L"RAM %u MB", memory_mb_); add(line); }
        if (mask & stat_bit(Stat::Battery)) {
            if (battery_) std::swprintf(line, 96, L"%ls %u %%", tr(L"Batería", L"Battery"), *battery_); else std::swprintf(line, 96, L"%ls %ls", tr(L"Batería", L"Battery"), none);
            add(line);
        }
        return out;
    }
    // Documented WDDM query (d3dkmthk.h), declared here because the toolchain
    // does not ship that header.
    static std::optional<double> gpu_temperature(const std::string& adapter) {
        struct AdapterInfo { UINT handle; LUID luid; ULONG sources; BOOL present; };
        struct EnumAdapters { ULONG count; AdapterInfo* adapters; };
        struct Query { UINT handle; UINT type; void* data; UINT size; };
        struct Close { UINT handle; };
        struct Registry { wchar_t name[MAX_PATH], bios[MAX_PATH], dac[MAX_PATH], chip[MAX_PATH]; };
        struct PerfData { std::uint32_t index; std::uint64_t memory, max_memory, max_memory_oc, bandwidth, pcie; ULONG fan, power, temperature; UCHAR override_state; };
        static const auto gdi = LoadLibraryExW(L"gdi32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!gdi) return std::nullopt;
        const auto enumerate = reinterpret_cast<LONG(WINAPI*)(EnumAdapters*)>(GetProcAddress(gdi, "D3DKMTEnumAdapters2"));
        const auto query = reinterpret_cast<LONG(WINAPI*)(Query*)>(GetProcAddress(gdi, "D3DKMTQueryAdapterInfo"));
        const auto close = reinterpret_cast<LONG(WINAPI*)(Close*)>(GetProcAddress(gdi, "D3DKMTCloseAdapter"));
        if (!enumerate || !query || !close) return std::nullopt;
        EnumAdapters list{0, nullptr};
        if (enumerate(&list) < 0 || !list.count || list.count > 64) return std::nullopt;
        std::vector<AdapterInfo> adapters(list.count);
        list.adapters = adapters.data();
        if (enumerate(&list) < 0) return std::nullopt;
        std::optional<double> result;
        for (ULONG i = 0; i < list.count; ++i) {
            Registry names{};
            Query by_name{adapters[i].handle, 8, &names, sizeof names}; // KMTQAITYPE_ADAPTERREGISTRYINFO
            if (!result && query(&by_name) >= 0) {
                names.name[MAX_PATH - 1] = 0;
                std::string shown;
                for (const wchar_t* c = names.name; *c; ++c) shown += *c < 128 ? char(*c) : '?';
                // Never report the temperature of a GPU the game is not using.
                if (!adapter.empty() && !shown.empty() && (adapter.find(shown) != std::string::npos || shown.find(adapter) != std::string::npos)) {
                    PerfData data{};
                    Query perf{adapters[i].handle, 62, &data, sizeof data}; // KMTQAITYPE_ADAPTERPERFDATA
                    if (query(&perf) >= 0 && data.temperature > 0 && data.temperature < 1500) result = data.temperature / 10.0;
                }
            }
            Close done{adapters[i].handle};
            close(&done);
        }
        return result;
    }
private:
    std::uint64_t cpu_at_ = 0, cpu_busy_ = 0;
    std::optional<double> cpu_, temperature_;
    std::optional<unsigned> battery_;
    unsigned memory_mb_ = 0;
};
} // namespace kon

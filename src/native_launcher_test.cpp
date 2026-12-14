// Keep checks and the operations they exercise enabled in Release builds.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "controls_dialog.hpp"
#include "host_clock.hpp"
#include "launcher_ui.hpp"
#include "native_port_settings.hpp"
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

int main() {
    const auto base = std::filesystem::temp_directory_path() /
        ("kon_launcher_test_040_" + std::to_string(GetCurrentProcessId()));
    std::error_code ec;
    if (!std::filesystem::create_directory(base, ec)) return 1;
    std::filesystem::create_directories(base / "config");

    // 1. ControlsState save -> ButtonMap load round-trip across all 5 device sections.
    {
        const auto ctrl = base / "config" / "controls.ini";
        kon::controls_dialog_detail::ControlsState state;
        state.bindings[0][0] = "K";          // keyboard cross=K
        state.bindings[0][1] = "L";          // keyboard circle=L
        state.bindings[1][0] = "A";          // xbox cross=A
        state.bindings[1][1] = "B";          // xbox circle=B
        state.bindings[2][4] = "R1";         // playstation l=R1
        state.bindings[3][6] = "MINUS";      // nintendo start=MINUS
        state.bindings[4][0] = "12";         // generic cross=12
        assert(state.save(ctrl));

        kon::controls_dialog_detail::ControlsState reloaded;
        reloaded.load(ctrl);
        assert(reloaded.bindings[0][0] == "K");
        assert(reloaded.bindings[0][1] == "L");
        assert(reloaded.bindings[1][0] == "A");
        assert(reloaded.bindings[1][1] == "B");
        assert(reloaded.bindings[2][4] == "R1");
        assert(reloaded.bindings[3][6] == "MINUS");
        assert(reloaded.bindings[4][0] == "12");

        kon::ButtonMap map;
        const auto problems = map.load(ctrl);
        assert(problems.empty());
        assert(map.label(kon::InputStyle::Keyboard, kon::psp_button::cross) == "K");
        assert(map.label(kon::InputStyle::Keyboard, kon::psp_button::circle) == "L");
        assert(map.label(kon::InputStyle::Xbox, kon::psp_button::cross) == "A");
        assert(map.label(kon::InputStyle::Xbox, kon::psp_button::circle) == "B");
        assert(map.label(kon::InputStyle::Generic, kon::psp_button::cross) == "12");
    }

    // 2. Dynamic language & locale-pack detection.
    {
        auto touch = [](const std::filesystem::path& p) {
            std::filesystem::create_directories(p.parent_path());
            std::ofstream(p, std::ios::binary) << "x";
        };
        assert(kon::launcher_ui_detail::detect_languages(base).empty());
        touch(base / "analysis/extracted/jp/PSP_GAME/USRDIR/snd.cpk");
        touch(base / "analysis/extracted/en/PSP_GAME/USRDIR/std.cpk");
        touch(base / "analysis/extracted/en/PSP_GAME/SYSDIR/EBOOT.BIN");
        touch(base / "assets/locales/es/PSP_GAME/USRDIR/std.cpk");
        const auto langs = kon::launcher_ui_detail::detect_languages(base);
        assert(langs.size() == 2);
        assert(langs[0].id == "en");
        assert(langs[1].id == "es");
    }

    // 3. Port settings atomic persistence preserves unrelated keys.
    {
        const auto ini = base / "config" / "settings.ini";
        assert(kon::write_port_setting(ini, "logic_fps", "60"));
        assert(kon::write_port_setting(ini, "internal_scale", "2"));
        assert(kon::write_port_setting(ini, "renderer", "auto"));
        assert(kon::write_port_setting(ini, "gpu_adapter", "integrated"));
        assert(kon::write_port_setting(ini, "logic_fps", "120"));
        assert(kon::read_port_setting(ini, "logic_fps") == std::optional<std::string>("120"));
        assert(kon::read_port_setting(ini, "internal_scale") == std::optional<std::string>("2"));
        assert(kon::read_port_setting(ini, "renderer") == std::optional<std::string>("auto"));
        assert(kon::read_port_setting(ini, "gpu_adapter") == std::optional<std::string>("integrated"));
        using kon::launcher_ui_detail::audio_block_setting;
        assert(audio_block_setting(std::nullopt) == "23");
        assert(audio_block_setting("23") == "23");
        assert(audio_block_setting("17.5") == "17.5");
        assert(audio_block_setting("20ms") == "23");
        assert(audio_block_setting("nan") == "23");
        { std::ofstream(ini, std::ios::app) << "# user comment\ncustom=42\n"; }
        assert(kon::write_port_settings(ini, {{"logic_fps","60"},{"audio_block_ms","17.5"}}));
        assert(kon::read_port_setting(ini,"logic_fps") == "60");
        assert(kon::read_port_setting(ini,"audio_block_ms") == "17.5");
        assert(kon::read_port_setting(ini,"custom") == "42");
        std::filesystem::create_directory(ini.string() + ".tmp");
        assert(!kon::write_port_settings(ini, {{"logic_fps","30"},{"audio_block_ms","12"}}));
        assert(kon::read_port_setting(ini,"logic_fps") == "60");
        assert(kon::read_port_setting(ini,"audio_block_ms") == "17.5");
        std::filesystem::remove(ini.string() + ".tmp", ec);

        // FPS counter customization parsing & persistence.
        assert(kon::parse_fps_position("top_left") == kon::FpsPosition::TopLeft);
        assert(kon::parse_fps_position("top_right") == kon::FpsPosition::TopRight);
        assert(kon::parse_fps_position("bottom_left") == kon::FpsPosition::BottomLeft);
        assert(kon::parse_fps_position("bottom_right") == kon::FpsPosition::BottomRight);
        assert(kon::parse_fps_position("bogus") == kon::FpsPosition::TopLeft);
        assert(kon::parse_fps_size("small") == kon::FpsSize::Small);
        assert(kon::parse_fps_size("medium") == kon::FpsSize::Medium);
        assert(kon::parse_fps_size("large") == kon::FpsSize::Large);
        assert(kon::parse_fps_size("") == kon::FpsSize::Small);
        assert(kon::parse_fps_style("clean") == kon::FpsStyle::Clean);
        assert(kon::parse_fps_style("pill") == kon::FpsStyle::Pill);
        assert(kon::parse_fps_style("unknown") == kon::FpsStyle::Clean);
        assert(kon::write_port_settings(ini, {{"fps_position","bottom_right"},{"fps_size","medium"},{"fps_style","pill"}}));
        assert(kon::read_port_setting(ini,"fps_position") == "bottom_right");
        assert(kon::read_port_setting(ini,"fps_size") == "medium");
        assert(kon::read_port_setting(ini,"fps_style") == "pill");
    }

    // 4. HostClock pause/resume freezes elapsed time and resumes monotonically.
    {
        kon::HostClock clock;
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        clock.pause();
        const auto t0 = clock.system_microseconds();
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        const auto t1 = clock.system_microseconds();
        assert(t1 == t0);
        clock.resume();
        const auto t2 = clock.system_microseconds();
        assert(t2 >= t0 && t2 - t0 < 20000);
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        const auto t3 = clock.system_microseconds();
        assert(t3 > t2);
    }

    std::filesystem::remove_all(base, ec);
    std::cout << "PASS native_launcher_test: controls round-trip, locale packs, settings.ini, HostClock pause/resume\n";
    return 0;
}

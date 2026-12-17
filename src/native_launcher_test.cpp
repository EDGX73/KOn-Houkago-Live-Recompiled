// Keep checks and the operations they exercise enabled in Release builds.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "controls_dialog.hpp"
#include "host_clock.hpp"
#include "launcher_ui.hpp"
#include "native_port_settings.hpp"
#include "test_directory.hpp"
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

int main() {
    const kon::test::TestDirectory fixture;
    const auto& base = fixture.path();
    std::error_code ec;
    std::filesystem::create_directories(base / "config");
    {
        std::atomic<bool> failed=false;
        bool caught=false;
        try {
            kon::run_build_workers(3,failed,[&]{kon::write_text(base / "missing" / "key","key");});
        } catch(const std::runtime_error&) { caught=true; }
        assert(caught && failed);
        assert(kon::sha256_bytes("abc",3)=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    }

    // Fail after the last replacement, then retry with the same package.
    {
        namespace fs = std::filesystem;
        const auto root = base / "update";
        const auto package = base / "package";
        const auto previous = base / "previous";
        fs::create_directories(root);
        fs::create_directories(package / "bin");
        std::ofstream(root / "launcher.exe") << "old";
        std::ofstream(package / "launcher.exe") << "new";
        std::ofstream(package / "bin/helper.dll") << "helper";
        for (auto name : {"Config", "USERDATA", "analysis", "recomp_cache", "mods", "Assets/Locales"}) {
            fs::create_directories(package / name);
            std::ofstream(package / name / "private") << "ignored";
        }
        auto read = [](const fs::path& path) {
            std::ifstream input(path);
            std::string value;
            input >> value;
            return value;
        };
        bool failed = false;
        try {
            kon::apply_update_files(root, package, previous, [](auto, auto done, auto total) {
                assert(total == 2);
                if (done == total) throw std::runtime_error("simulated failure");
            });
        } catch (const std::runtime_error& error) {
            failed = std::string(error.what()) == "simulated failure";
        }
        assert(failed && read(root / "launcher.exe") == "old");
        assert(!fs::exists(root / "bin/helper.dll") && !fs::exists(previous));
        kon::apply_update_files(root, package, previous);
        assert(read(root / "launcher.exe") == "new");
        assert(read(root / "bin/helper.dll") == "helper");
        assert(!fs::exists(root / "config") && !fs::exists(root / "userdata"));
        assert(read(previous / "launcher.exe") == "old");
        assert(!fs::exists(base / "in_progress.marker"));
        // Simulate replacing a running launcher: keep an open handle with FILE_SHARE_DELETE
        // on the replaced file so renaming `previous` itself would fail on Windows NTFS.
        {
            const auto locked_root = base / "locked_update";
            const auto locked_pkg = base / "locked_package";
            const auto locked_prev = base / "locked_previous";
            fs::create_directories(locked_root);
            fs::create_directories(locked_pkg);
            std::ofstream(locked_root / "launcher.exe") << "running";
            std::ofstream(locked_pkg / "launcher.exe") << "updated";
            HANDLE hold = CreateFileW((locked_root / "launcher.exe").c_str(), GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            assert(hold != INVALID_HANDLE_VALUE);
            kon::apply_update_files(locked_root, locked_pkg, locked_prev);
            CloseHandle(hold);
            assert(read(locked_root / "launcher.exe") == "updated");
            assert(read(locked_prev / "launcher.exe") == "running");
            assert(!fs::exists(base / "in_progress.marker"));
        }
        // Verify json_field handles missing colon and null values without wraparound.
        assert(kon::json_field(R"({"tag_name":"v1.0","body":null})", "body").empty());
        assert(kon::json_field(R"({"other":"x","tag_name")", "tag_name").empty());
        assert(kon::json_field(R"({"tag_name": "v1.0"})", "tag_name") == "v1.0");
    }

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
        // A failed settings write must return false and leave no orphan temporary file.
        const auto blocked_parent = base / "blocked_parent";
        { std::ofstream(blocked_parent) << "file"; }
        assert(!kon::write_port_settings(blocked_parent / "settings.ini", {{"logic_fps","30"}}));
        assert(kon::read_port_setting(ini,"logic_fps") == "60");
        assert(kon::read_port_setting(ini,"audio_block_ms") == "17.5");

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

    std::cout << "PASS native_launcher_test: controls round-trip, locale packs, settings.ini, HostClock pause/resume\n";
    return 0;
}

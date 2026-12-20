// Keep checks and the operations they exercise enabled in Release builds.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "controls_dialog.hpp"
#include "host_clock.hpp"
#include "launcher_decisions.hpp"
#include "launcher_ui.hpp"
#include "launcher_video_auto.hpp"
#include "native_port_settings.hpp"
#include "release_notes.hpp"
#include "test_directory.hpp"
#include "ui_text.hpp"
#include "version_info.hpp"
#include <algorithm>
#include <cassert>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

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
        // The updater replaces novedades.md like any other root file and keeps private data.
        {
            const auto notes_root = base / "notes_update_root";
            const auto notes_pkg = base / "notes_update_pkg";
            const auto notes_prev = base / "notes_update_prev";
            fs::create_directories(notes_root / "config");
            fs::create_directories(notes_pkg);
            std::ofstream(notes_root / "novedades.md") << "old notes";
            std::ofstream(notes_root / "config/settings.ini") << "ui_language=es\n";
            std::ofstream(notes_pkg / "novedades.md") << "new notes";
            std::ofstream(notes_pkg / "config/settings.ini") << "replaced?";
            kon::apply_update_files(notes_root, notes_pkg, notes_prev);
            std::ifstream replaced(notes_root / "novedades.md");
            std::ostringstream text; text << replaced.rdbuf();
            assert(text.str() == "new notes");
            std::ifstream kept(notes_root / "config/settings.ini");
            std::ostringstream config; config << kept.rdbuf();
            assert(config.str() == "ui_language=es\n");
            assert(read(notes_prev / "novedades.md") == "old");
        }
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

    // 3b. Interface language: parsing, live selection and persistence.
    {
        assert(kon::parse_ui_language("es") == kon::UiLanguage::Spanish);
        assert(kon::parse_ui_language("en") == kon::UiLanguage::English);
        assert(!kon::parse_ui_language("").has_value());
        assert(!kon::parse_ui_language("ES").has_value());
        assert(!kon::parse_ui_language("fr").has_value());
        assert(std::string(kon::ui_language_id(kon::UiLanguage::Spanish)) == "es");
        assert(std::string(kon::ui_language_id(kon::UiLanguage::English)) == "en");

        const auto previous = kon::ui_language().load();
        kon::ui_language().store(kon::UiLanguage::Spanish);
        assert(std::wstring(kon::tr(L"Español", L"English")) == L"Español");
        assert(std::string(kon::tr("Español", "English")) == "Español");
        kon::ui_language().store(kon::UiLanguage::English);
        assert(std::wstring(kon::tr(L"Español", L"English")) == L"English");
        assert(std::string(kon::tr("Español", "English")) == "English");
        kon::ui_language().store(previous);

        const auto settings = base / "config" / "ui_language_settings.ini";
        assert(kon::write_port_setting(settings, "logic_fps", "60"));
        assert(kon::write_port_setting(settings, "language", "ja"));
        assert(kon::write_port_setting(settings, "custom", "42"));
        assert(kon::write_port_setting(settings, kon::kUiLanguageKey, "en"));
        const auto saved = kon::read_port_setting(settings, kon::kUiLanguageKey);
        assert(saved && kon::parse_ui_language(*saved) == kon::UiLanguage::English);
        assert(kon::read_port_setting(settings, "logic_fps") == "60");
        assert(kon::read_port_setting(settings, "language") == "ja");
        assert(kon::read_port_setting(settings, "custom") == "42");
        assert(kon::write_port_setting(settings, kon::kUiLanguageKey, "es"));
        assert(kon::read_port_setting(settings, kon::kUiLanguageKey) == "es");
        assert(kon::read_port_setting(settings, "logic_fps") == "60");
        assert(kon::read_port_setting(settings, "language") == "ja");
        assert(kon::read_port_setting(settings, "custom") == "42");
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

    // 5. Release notes parser (offline novedades.md format, CRLF, fallback, huge).
    {
        using namespace kon::release_notes;
        const std::string mixed = "## English\r\n\r\n"
            "Intro paragraph with **bold** and [a link](https://example.com/x).\r\n\r\n"
            "### Changes\r\n\r\n"
            "- First bullet with **bold** and [docs](https://example.com/y).\r\n"
            "- Second bullet\r\n  wrapped continuation line.\r\n\r\n"
            "## Espa\xC3\xB1ol\r\n\r\n"
            "### Novedades\r\n\r\n"
            "- Primera **novedad** con [enlace](https://example.com/z).\r\n"
            "- Segunda novedad.\r\n";
        const auto en = parse(mixed, true);
        assert(en.requested_section && !en.fallback);
        assert(en.summary.find("Intro paragraph with bold and a link.") != std::string::npos);
        assert(en.summary.find("**") == std::string::npos && en.summary.find("](") == std::string::npos);
        assert(en.detail.find("Changes") != std::string::npos);
        assert(en.detail.find("\xE2\x80\xA2 First bullet with bold and docs.") != std::string::npos);
        assert(en.detail.find("wrapped continuation line") != std::string::npos);
        assert(en.detail.find("**") == std::string::npos && en.detail.find("](") == std::string::npos
               && en.detail.find("https://") == std::string::npos);
        const auto es = parse(mixed, false);
        assert(es.requested_section && !es.fallback);
        assert(es.summary.find("Primera novedad con enlace.") != std::string::npos);
        assert(es.detail.find("Novedades") != std::string::npos);
        assert(es.detail.find("\xE2\x80\xA2 Segunda novedad.") != std::string::npos);
        // Requested language missing: fall back to the other section.
        const auto spanish_only = parse("## Espa\xC3\xB1ol\n\n### Novedades\n\n- Solo espa\xC3\xB1ol.\n", true);
        assert(spanish_only.fallback);
        assert(spanish_only.summary.find("Solo espa\xC3\xB1ol.") != std::string::npos);
        // No language sections: whole text.
        const auto whole = parse("- Uno con **negrita**\n- Dos\n", false);
        assert(whole.fallback && whole.summary.find("Uno con negrita") != std::string::npos);
        assert(whole.detail.find("\xE2\x80\xA2 Dos") != std::string::npos);
        // Empty, BOM and huge inputs.
        assert(parse("", true).detail.empty() && parse("", true).summary.empty());
        const auto bom = parse("\xEF\xBB\xBF## English\r\n\r\nSolo texto\r\n", true);
        assert(bom.summary.find("Solo texto") != std::string::npos);
        std::string huge = "## English\n\n### Changes\n\n";
        for (int i = 0; i < 6000; ++i) huge += "- bulk item " + std::to_string(i) + " with **bold** text\n";
        const auto parsed_huge = parse(huge, true);
        assert(!parsed_huge.detail.empty());
        assert(parsed_huge.summary.size() <= kSummaryBytes + 4);
        assert(parsed_huge.detail.find("bulk item 5999") != std::string::npos);
        // Notes file next to the launcher first, docs fallback in development.
        const auto notes_root = base / "notes_root";
        std::filesystem::create_directories(notes_root / "docs");
        std::ofstream(notes_root / "docs" / "RELEASE_9.9.9.md") << "## English\n\nFrom docs\n";
        assert(read_for_version(notes_root, "9.9.9").find("From docs") != std::string::npos);
        std::ofstream(notes_root / "novedades.md") << "## English\n\nFrom package\n";
        assert(read_for_version(notes_root, "9.9.9").find("From package") != std::string::npos);
        // Real published notes when this test is run from the repository/build tree.
        for (const auto* candidate : {"docs/RELEASE_0.7.0.md", "../docs/RELEASE_0.7.0.md",
                                      "../../docs/RELEASE_0.7.0.md", "docs/RELEASE_0.8.0.md"}) {
            std::ifstream input(candidate, std::ios::binary);
            if (!input) continue;
            std::ostringstream buffer;
            buffer << input.rdbuf();
            const auto real = parse(buffer.str(), false);
            if (std::string(candidate).find("0.7.0") != std::string::npos) {
                assert(!real.summary.empty() && !real.detail.empty());
                assert(real.detail.find("Novedades") != std::string::npos || real.detail.find("Cambios") != std::string::npos);
                assert(real.detail.find("**") == std::string::npos);
            }
            break;
        }
    }

    // 6. Decisions: show notes once, notify a new version, crash notice once.
    {
        using namespace kon::launcher_decisions;
        // Clean install only stores the version; an existing installation (0.7.0) sees the notes once.
        assert(decide_notes_prompt({KON_VERSION_STRING, std::nullopt, false}) == NotesPromptDecision::MarkSeenOnly);
        assert(decide_notes_prompt({KON_VERSION_STRING, std::nullopt, true}) == NotesPromptDecision::Show);
        assert(decide_notes_prompt({KON_VERSION_STRING, std::string(KON_VERSION_STRING), true}) == NotesPromptDecision::None);
        assert(decide_notes_prompt({KON_VERSION_STRING, std::string("0.7.0"), true}) == NotesPromptDecision::Show);
        // notes_seen round-trip and preservation of unknown keys.
        const auto notes_ini = base / "config" / "notes_settings.ini";
        assert(kon::write_port_setting(notes_ini, "custom", "42"));
        assert(kon::write_port_setting(notes_ini, kNotesSeenKey, "0.8.0"));
        assert(kon::read_port_setting(notes_ini, kNotesSeenKey) == "0.8.0");
        assert(kon::read_port_setting(notes_ini, "custom") == "42");
        assert(kon::write_port_setting(notes_ini, "custom", "43"));
        assert(kon::read_port_setting(notes_ini, kNotesSeenKey) == "0.8.0");
        // Version notice decision.
        assert(should_notify_update("0.7.0", "v0.8.0", "", true));
        assert(!should_notify_update("0.7.0", "v0.8.0", "", false));
        assert(!should_notify_update("0.7.0", "v0.8.0", "v0.8.0", true));
        assert(!should_notify_update("0.8.0", "v0.8.0", "", true));
        assert(!should_notify_update("0.9.0", "v0.8.0", "", true));
        assert(!should_notify_update("0.7.0", "garbage", "", true));
        // Crash notice: normal exits (0 and the probe's 2) are not failures.
        assert(normal_game_exit(0) && normal_game_exit(2));
        assert(!normal_game_exit(1) && !normal_game_exit(0xC0000005ul));
        const std::string report_one = "fecha=2026-12-19 10:00:00\nmotivo=test";
        const std::string mark_one = report_mark(report_one);
        const std::string mark_two = report_mark(report_one + "\nmore");
        assert(!mark_one.empty() && mark_one != mark_two && report_mark(report_one) == mark_one);
        assert(!should_notify_crash({2, false, false, "", ""}));           // closed window / exit menu
        assert(!should_notify_crash({0, false, true, mark_one, mark_one})); // already offered
        assert(should_notify_crash({2, true, true, mark_one, ""}));         // new report
        assert(!should_notify_crash({2, true, true, mark_one, mark_one}));  // same report not twice
        assert(should_notify_crash({2, true, true, mark_two, mark_one}));   // rewritten report
        assert(should_notify_crash({1, false, false, "", ""}));             // abnormal exit code
        assert(should_notify_crash({0xC0000005ul, false, false, "", ""}));
        assert(!should_notify_pending_report(false, "", ""));
        assert(should_notify_pending_report(true, mark_one, ""));           // crashed while launcher closed
        assert(!should_notify_pending_report(true, mark_one, mark_one));    // only once
        const auto notified_file = base / kCrashNotifiedFile;
        assert(kon::write_port_setting(notified_file, kCrashNotifiedKey, mark_one));
        assert(kon::read_port_setting(notified_file, kCrashNotifiedKey) == mark_one);
    }

    // 7. Release board: bounded JSON parsing, sizes, draft filter and local cache.
    {
        const auto json_text = R"JSON([
          {"tag_name":"v0.7.0","published_at":"2026-12-10T10:00:00Z","draft":true,"body":"draft","assets":[]},
          {"tag_name":"v0.8.0","published_at":"2026-12-19T10:00:00Z","body":"## English\n\nHola **mundo**\n","assets":[
            {"name":"a-actualizacion.zip","browser_download_url":"https://example.invalid/a-actualizacion.zip","size":12345,"digest":"sha256:abcdef"},
            {"name":"a-windows.zip","browser_download_url":"https://example.invalid/a-windows.zip","size":67890},
            {"name":"manifest.json","browser_download_url":"https://example.invalid/manifest.json","size":12}]},
          {"tag_name":"v0.7.0","published_at":"2026-12-01T10:00:00Z","body":"old","assets":[]}
        ])JSON";
        const auto parsed = kon::releases_from_json(json_text);
        assert(parsed && parsed->size() == 2);
        assert((*parsed)[0].tag == "v0.8.0");
        assert((*parsed)[0].update_size == 12345 && (*parsed)[0].full_size == 67890);
        assert((*parsed)[0].update_digest == "sha256:abcdef" && (*parsed)[0].full_digest.empty());
        assert((*parsed)[0].notes.find("Hola **mundo**") != std::string::npos);
        assert((*parsed)[1].tag == "v0.7.0" && (*parsed)[1].draft == false);
        assert(!kon::releases_from_json("{not json").has_value());
        const auto single = kon::releases_from_json("{\"tag_name\":\"v1.0\",\"body\":null}");
        assert(single && single->size() == 1 && (*single)[0].notes.empty());
        // Cache round-trip in recomp_cache with multiline notes and backslashes.
        const auto cache_root = base / "board_cache";
        std::vector<kon::ReleaseInfo> releases;
        kon::ReleaseInfo first;
        first.tag = "v0.8.0";
        first.name = "K-On 0.8.0";
        first.published_at = "2026-12-19T10:00:00Z";
        first.notes = "## English\n\n- Line with \\ path and **bold**\n- Otra línea\n";
        first.update_size = 111;
        first.full_size = 222;
        first.update_url = "https://example.invalid/a-actualizacion.zip";
        releases.push_back(first);
        kon::ReleaseInfo second;
        second.tag = "v0.7.0";
        second.published_at = "2026-12-10T10:00:00Z";
        second.notes = "old";
        releases.push_back(second);
        assert(kon::save_release_cache(cache_root, releases));
        assert(std::filesystem::is_regular_file(kon::release_cache_file(cache_root)));
        const auto cached = kon::load_release_cache(cache_root);
        assert(cached.size() == 2);
        assert(cached[0].tag == "v0.8.0" && cached[0].update_size == 111 && cached[0].full_size == 222);
        assert(cached[0].notes == first.notes);
        assert(cached[1].tag == "v0.7.0");
        assert(kon::load_release_cache(base / "no_cache_here").empty());
    }

    // 7b. Update transport allow-list, package digest/size and partial page list.
    {
        assert(kon::update_url_allowed(L"https://api.github.com/repos/EDGX73/KOn-Houkago-Live-Recompiled/releases/latest"));
        assert(kon::update_url_allowed(L"https://github.com/EDGX73/KOn-Houkago-Live-Recompiled/releases/download/v0.8.0/a-windows.zip"));
        assert(kon::update_url_allowed(L"https://objects.githubusercontent.com/github-production-release-asset/x"));
        assert(kon::update_url_allowed(L"https://release-assets.githubusercontent.com/github-production-release-asset/x"));
        assert(!kon::update_url_allowed(L"http://api.github.com/repos/x"));
        assert(!kon::update_url_allowed(L"https://evil.example/a.zip"));
        assert(!kon::update_url_allowed(L"https://api.github.com.evil.example/a.zip"));
        assert(!kon::update_url_allowed(L"https://api.github.com@evil.example/a.zip"));
        assert(!kon::update_url_allowed(L"https://api.github.com:8443/repos/x"));
        assert(!kon::update_url_allowed(L"file:///C:/x.zip"));
        const std::string abc = "abc";
        const std::string abc_digest = "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        kon::verify_update_package(abc, abc_digest, 3);
        std::string upper = abc_digest;
        for (char& c : upper) c = char(std::toupper(static_cast<unsigned char>(c)));
        kon::verify_update_package(abc, upper, 3);
        kon::verify_update_package(abc, "", 3); // no digest: published size only
        bool bad_digest = false;
        try { kon::verify_update_package("abd", abc_digest, 3); }
        catch (const std::runtime_error&) { bad_digest = true; }
        assert(bad_digest);
        bool bad_size = false;
        try { kon::verify_update_package(abc, "", 4); }
        catch (const std::runtime_error&) { bad_size = true; }
        assert(bad_size);
        bool bad_format = false;
        try { kon::verify_update_package(abc, "md5:1234", 3); }
        catch (const std::runtime_error&) { bad_format = true; }
        assert(bad_format);
        // A failure on a later page keeps the pages already read.
        std::string fifty = "[";
        for (int i = 0; i < 50; ++i) {
            if (i) fifty += ",";
            fifty += "{\"tag_name\":\"v0.8." + std::to_string(100 - i) + "\",\"published_at\":\"2026-12-19T10:00:00Z\"}";
        }
        fifty += "]";
        int page_calls = 0;
        bool partial_pages = false;
        const auto kept = kon::fetch_release_pages([&](int page) {
            ++page_calls;
            if (page == 1) return fifty;
            throw std::runtime_error("page unavailable");
        }, &partial_pages);
        assert(kept.size() == 50 && partial_pages && page_calls == 2);
        bool first_page_failed = false;
        try {
            kon::fetch_release_pages([](int) -> std::string { throw std::runtime_error("offline"); });
        } catch (const std::runtime_error&) { first_page_failed = true; }
        assert(first_page_failed);
        // Pending marker raises the typed partial error used by the dialog.
        const auto partial_root = base / "partial_update_root";
        std::filesystem::create_directories(partial_root / "recomp_cache" / "actualizacion");
        std::ofstream(partial_root / "recomp_cache" / "actualizacion" / "in_progress.marker") << "updating\n";
        bool typed_partial = false;
        try {
            kon::ReleaseInfo info;
            info.tag = "v9.9.9";
            kon::install_update(partial_root, info);
        } catch (const kon::UpdatePartialError&) { typed_partial = true; }
        assert(typed_partial);
    }

    // 8. Automatic video contract (docs/AUTOAJUSTE.md).
    {
        using namespace kon::launcher_video_auto;
        // Mode: explicit key wins; without it, only a clean install is automatic.
        Settings fresh;
        assert(is_auto(fresh));
        Settings saved_fps; saved_fps.logic_fps = "60";
        assert(!is_auto(saved_fps));
        Settings saved_scale; saved_scale.internal_scale = "2";
        assert(!is_auto(saved_scale));
        Settings explicit_auto; explicit_auto.video_auto = "1"; explicit_auto.logic_fps = "60";
        assert(is_auto(explicit_auto));
        Settings explicit_manual; explicit_manual.video_auto = "0";
        assert(!is_auto(explicit_manual));

        // Default prediction: rounded monitor hertz clamped to 30..240 and the
        // smallest 1x..4x scale covering 95 % of the screen height.
        const auto p60 = predict_video(fresh, 59.94, 1080);
        assert(p60.fps == 60 && p60.scale == 4);
        assert(predict_video(fresh, 119.6, 720).fps == 120);
        assert(predict_video(fresh, 119.6, 720).scale == 3);
        assert(predict_video(fresh, 144, 1080).fps == 144);
        assert(predict_video(fresh, 500, 1080).fps == 240);
        assert(predict_video(fresh, 10, 272).fps == 30);
        assert(predict_video(fresh, 60, 272).scale == 1);
        assert(predict_video(fresh, 60, 544).scale == 2);
        assert(predict_video(fresh, 60, 600).scale == 3);
        assert(predict_video(fresh, 60, 1440).scale == 4);

        // Learned values only apply for the matching screen frequency.
        Settings learned;
        learned.auto_hz = "144"; learned.auto_fps = "72"; learned.auto_scale = "2";
        const auto matching = predict_video(learned, 143.6, 1080);
        assert(matching.fps == 72 && matching.scale == 2);
        const auto other_hz = predict_video(learned, 120, 1080);
        assert(other_hz.fps == 120 && other_hz.scale == 4);
        learned.auto_fps = "0"; learned.auto_scale = "0";
        const auto unlearned = predict_video(learned, 144, 720);
        assert(unlearned.fps == 144 && unlearned.scale == 3);
        Settings invalid; invalid.auto_hz = "144"; invalid.auto_fps = "zero"; invalid.auto_scale = "-1";
        const auto fallback = predict_video(invalid, 144, 272);
        assert(fallback.fps == 144 && fallback.scale == 1);

        // Setting changes: manual only marks the mode; automatic resets learning.
        const auto manual = manual_changes();
        assert(manual.size() == 1 && manual.at(kVideoAutoKey) == "0");
        const auto automatic = auto_changes();
        assert(automatic.size() == 3 && automatic.at(kVideoAutoKey) == "1"
               && automatic.at(kAutoFpsKey) == "0" && automatic.at(kAutoScaleKey) == "0");
        assert(should_reset_auto_learning(true, false));
        assert(!should_reset_auto_learning(true, true));
        assert(!should_reset_auto_learning(false, false));
        assert(!should_reset_auto_learning(false, true));

        // Manual FPS list includes the real monitor refresh rate once.
        const auto opts144 = manual_fps_values(144);
        assert(std::find(opts144.begin(), opts144.end(), 144) != opts144.end());
        assert(std::find(opts144.begin(), opts144.end(), 30) != opts144.end()
               && std::find(opts144.begin(), opts144.end(), 60) != opts144.end()
               && std::find(opts144.begin(), opts144.end(), 120) != opts144.end()
               && std::find(opts144.begin(), opts144.end(), 165) != opts144.end());
        const auto opts240 = manual_fps_values(240);
        assert(std::find(opts240.begin(), opts240.end(), 240) != opts240.end());
        const auto opts60 = manual_fps_values(60);
        assert(std::count(opts60.begin(), opts60.end(), 60) == 1);

        // Contract changes applied through the real settings writer.
        const auto video_ini = base / "config" / "video_auto_contract.ini";
        assert(kon::write_port_settings(video_ini, {
            {"logic_fps", "60"}, {"internal_scale", "2"},
            {"auto_fps", "72"}, {"auto_scale", "2"}, {"auto_hz", "144"}}));
        assert(kon::write_port_settings(video_ini, auto_changes()));
        assert(kon::read_port_setting(video_ini, "video_auto") == "1");
        assert(kon::read_port_setting(video_ini, "auto_fps") == "0");
        assert(kon::read_port_setting(video_ini, "auto_scale") == "0");
        assert(kon::read_port_setting(video_ini, "auto_hz") == "144");
        assert(kon::read_port_setting(video_ini, "logic_fps") == "60");
        assert(kon::write_port_settings(video_ini, manual_changes()));
        assert(kon::read_port_setting(video_ini, "video_auto") == "0");
        assert(kon::read_port_setting(video_ini, "logic_fps") == "60");
    }

    std::cout << "PASS native_launcher_test: controls round-trip, locale packs, settings.ini, HostClock pause/resume, release notes, launcher decisions, board cache, automatic video contract\n";
    return 0;
}

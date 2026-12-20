// In-game menu buttons, on-screen statistics and bug reports, without a window.
#include "bug_report.hpp"
#include "native_game_menu.hpp"
#include "native_menu_windows.hpp"
#include "native_stats.hpp"
#include "native_stats_windows.hpp"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const char* what) { if (!ok) { ++failures; std::printf("FAIL %s\n", what); } }
bool press(kon::MenuButtons& menu, std::uint32_t buttons, std::uint64_t ms, std::uint32_t& out, bool open = false) {
    kon::HostPad pad; pad.buttons = buttons;
    const bool fire = menu.filter(pad, ms * 1000u, open);
    out = pad.buttons;
    return fire;
}
void menu_buttons() {
    constexpr std::uint32_t start = 8u, select = 1u, circle = 0x2000u;
    kon::MenuButtons menu; std::uint32_t seen = 0;
    press(menu, start, 0, seen); check(seen == start, "START alone reaches the game");
    press(menu, start | select, 100, seen); check(seen == 0, "both together do not");
    check(!press(menu, start | select, 1099, seen), "not before one second");
    check(press(menu, start | select, 1100, seen), "opens after one second");
    check(!press(menu, start | select, 5000, seen), "only once");
    press(menu, start, 5100, seen); check(seen == 0, "the last button released is hidden");
    press(menu, 0, 5200, seen); press(menu, start, 5300, seen); check(seen == start, "then START works again");
    press(menu, 0, 5400, seen);
    press(menu, start | select, 6000, seen); press(menu, start, 6500, seen);
    check(!press(menu, start | select, 7100, seen), "a broken hold does not add up");
    press(menu, 0, 7200, seen);
    press(menu, circle, 8000, seen, true); check(seen == 0, "the open menu keeps the pad");
    press(menu, circle, 8100, seen); check(seen == 0, "the press that closed it stays hidden");
    press(menu, 0, 8200, seen); press(menu, circle, 8300, seen); check(seen == circle, "and counts once pressed again");
}
void speed() {
    auto& out = kon::StatsValues::instance();
    const auto run = [&](double speed, unsigned fps) {
        kon::StatsSampler sampler;
        for (unsigned n = 0; n <= fps * 2; ++n) {
            const double us = 1e6 + n * 1e6 / fps;
            sampler.frame(std::uint64_t(us), us * speed / kon::StatsSampler::kTickUs);
        }
        return out.speed_percent.load();
    };
    check(std::abs(run(1.0, 60) - 100) < 1, "full speed at 60 FPS");
    check(std::abs(run(1.0, 20) - 100) < 1, "few FPS do not lower the speed");
    check(std::abs(out.frame_ms.load() - 50) < 1, "20 FPS are 50 ms");
    check(std::abs(run(0.5, 60) - 50) < 1, "half speed");
    kon::StatsSampler sampler; sampler.frame(1000000u, 0); out.speed_percent = 100;
    sampler.frame(9000000u, 1); check(out.speed_percent.load() == 100, "a pause is not a slow game");
}
void reports() {
    using namespace kon;
    check(hide_paths("open C:\\Us" "ers\\Some One\\game\\std.cpk") == "open [...]/std.cpk", "Windows paths");
    check(hide_paths("at /data/user/0/app/files/root/x.ini") == "at [...]/x.ini", "Android paths");
    check(hide_paths("ratio 3/4 and https://github.com/a") == "ratio 3/4 and https://github.com/a", "other slashes stay");
    check(hide_paths("open //servidor/recurso/juego.ini") == "open [...]/juego.ini", "UNC forward paths");
    check(hide_paths("see file:///C:/Us" "ers/Some One/game/std.cpk") == "see [...]/std.cpk", "file URLs");
    check(hide_paths("see content://com.example/files/x.ini") == "see [...]/x.ini", "content URLs");
    check(hide_paths("at /sdcard/Android/data/x.ini") == "at [...]/x.ini", "sdcard paths");
    check(clean_report("SOMEONE wrote", {"someone"}) == "[...] wrote", "names");
    const auto secrets = clean_report(
        "OnlineUpnp mapped=1 external=203.0.113.45 error=0\n"
        "OnlineJoin host=ejemplo.org port=3658\n"
        "NetAdhocPdpSend id=1 to=peer port=3658 size=4 data=00ff10ab\n"
        "peer 2001:db8::1 mac 00:1A:2B:3C:4D:5E version 0.8.0", {});
    check(secrets.find("203.0.113.45") == std::string::npos && secrets.find("external=[...]") != std::string::npos, "IPv4 and external value redacted");
    check(secrets.find("ejemplo.org") == std::string::npos && secrets.find("host=[...]") != std::string::npos, "host value redacted");
    check(secrets.find("00ff10ab") == std::string::npos && secrets.find("data=[...]") != std::string::npos, "packet data redacted");
    check(secrets.find("2001:db8::1") == std::string::npos, "IPv6 redacted");
    check(secrets.find("00:1A:2B:3C:4D:5E") == std::string::npos, "MAC redacted");
    check(secrets.find("0.8.0") != std::string::npos, "versions survive redaction");
    check(clean_report("from 203.0.113.45", {}).find("203.0.113.45") == std::string::npos, "bare IPv4 redacted");
    check(clean_report("v6 2001:0db8:85a3:0000:0000:8a2e:0370:7334: port", {}).find("2001:0db8") == std::string::npos, "full IPv6 redacted");
    check(clean_report("mac AA-BB-CC-DD-EE-FF", {}).find("AA-BB") == std::string::npos, "hyphen MAC redacted");
    check(clean_report("host=\"My PC\"", {}).find("My PC") == std::string::npos, "quoted host name redacted");
    check(clean_report("data=0xDEADBEEF", {}).find("DEADBEEF") == std::string::npos, "prefixed packet data redacted");
    check(url_encode("ñ #&") == "%C3%B1%20%23%26", "encoding");
    ui_language().store(UiLanguage::English);
    BugReport report; report.title = "Title"; report.system = "Windows"; report.failure = "motivo=x";
    auto link = issue_link(report);
    check(!link.needs_clipboard && link.url.find("motivo%3Dx") != std::string::npos, "a short report fits");
    report.failure.assign(5000, 'a'); link = issue_link(report);
    check(link.needs_clipboard && link.url.size() <= kReportUrlLimit, "a long one goes through the clipboard");
    check(link.url.find("Last%20failure") != std::string::npos && link.url.find("Paste%20it%20here") != std::string::npos, "failure report keeps both headings");
    BugReport no_failure; no_failure.title = "Title"; no_failure.system = "Windows";
    no_failure.happened.assign(3000, 'a');
    const auto no_failure_link = issue_link(no_failure);
    check(no_failure_link.needs_clipboard && no_failure_link.url.size() <= kReportUrlLimit, "long report without failure is copied");
    check(no_failure_link.url.find("Last%20failure") == std::string::npos && no_failure_link.url.find("%C3%9Altimo%20fallo") == std::string::npos, "no failure heading when there is no failure");
    check(no_failure_link.url.find("Paste%20it%20here") != std::string::npos, "paste phrase is shown when the report is copied");
    for (int n = 0; n < 3000; ++n) report.happened += "ñ";
    link = issue_link(report);
    check(link.needs_clipboard && link.url.size() <= kReportUrlLimit, "a long description is cut");
    const auto file = std::filesystem::temp_directory_path() / "kon_menu_test_settings.ini";
    { std::ofstream(file) << "logic_fps=60\ndiscord_app_id=123\n"; }
    check(report_settings(file) == "logic_fps=60", "only known settings");
    std::filesystem::remove(file);
}
void stats_unavailable() {
    auto& out = kon::StatsValues::instance();
    out.width.store(0); out.height.store(0); out.frame_ms.store(0.0); out.worst_ms.store(0.0);
    const auto previous = kon::ui_language().load();
    const unsigned mask = kon::stat_bit(kon::Stat::Resolution) | kon::stat_bit(kon::Stat::FrameTime);
    kon::ui_language().store(kon::UiLanguage::Spanish);
    kon::WindowsStats stats;
    const auto es = stats.text(mask, false, -1);
    check(es.find(L"0×0") == std::wstring::npos && es.find(L"0.0 ms") == std::wstring::npos, "unmeasured stats do not show zeros");
    check(es.find(L"no disponible") != std::wstring::npos, "Spanish says not available");
    kon::ui_language().store(kon::UiLanguage::English);
    const auto en = stats.text(mask, false, -1);
    check(en.find(L"not available") != std::wstring::npos, "English says not available");
    kon::ui_language().store(previous);
}
void game_menu_video() {
    auto& shared = kon::GameMenu::instance();
    shared.open = false; shared.paused = false; shared.in_song = false; shared.network = false;
    shared.fps = 30; shared.scale = 1; shared.scale_limit = 4;
    // Without auto hooks the automatic row is absent: the first row is FPS.
    {
        kon::WindowsGameMenu menu;
        std::string key, value;
        menu.hooks.save = [&](const std::string& k, const std::string& v) { key = k; value = v; };
        menu.open();
        menu.key(kon::WindowsGameMenu::Down, 0);
        menu.key(kon::WindowsGameMenu::Right, 0);
        check(key == "logic_fps" && value == "60", "without auto hooks the first row is FPS");
        menu.close();
    }
    // With hooks, automatic quality sits before FPS and manual changes turn it off.
    {
        bool auto_video = true, last = true;
        int toggles = 0;
        std::string key, value;
        kon::WindowsGameMenu menu;
        menu.hooks.auto_video = [&] { return auto_video; };
        menu.hooks.set_auto_video = [&](bool on) { ++toggles; last = on; auto_video = on; };
        menu.hooks.save = [&](const std::string& k, const std::string& v) { key = k; value = v; };
        menu.open();
        menu.key(kon::WindowsGameMenu::Down, 0); // Automatic quality
        menu.key(kon::WindowsGameMenu::Accept, 0);
        check(toggles == 1 && !last && !auto_video, "auto row toggles automatic quality off");
        menu.key(kon::WindowsGameMenu::Right, 0);
        check(toggles == 2 && last && auto_video, "auto row toggles automatic quality back on");
        menu.key(kon::WindowsGameMenu::Down, 0); // Target FPS
        menu.key(kon::WindowsGameMenu::Right, 0);
        check(key == "logic_fps" && value == "60", "FPS row follows automatic quality");
        check(toggles == 3 && !last && !auto_video, "manual FPS turns automatic quality off");
        menu.key(kon::WindowsGameMenu::Down, 0); // Internal resolution
        menu.key(kon::WindowsGameMenu::Right, 0);
        check(key == "internal_scale" && value == "2", "scale row follows FPS");
        check(toggles == 4 && !last && !auto_video, "manual resolution turns automatic quality off");
        menu.close();
    }
}
} // namespace
int main() {
    menu_buttons(); speed(); reports(); stats_unavailable(); game_menu_video();
    if (!failures) std::puts("PASS native_menu_test");
    return failures != 0;
}

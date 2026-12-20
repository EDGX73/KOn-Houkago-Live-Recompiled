// Game log rotation, size cap, sanitizing and bug-report attachment helpers.
#include "session_log.hpp"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const char* what) { if (!ok) { ++failures; std::printf("FAIL %s\n", what); } }
std::string read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
}
bool has_digits(const std::string& text, std::size_t at, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        if (at + i >= text.size() || text[at + i] < '0' || text[at + i] > '9') return false;
    }
    return true;
}
void session_log_tests(const std::filesystem::path& base) {
    const auto root = base / "log";
    std::filesystem::create_directories(root / "analysis");
    { std::ofstream(root / "analysis" / "partida.log", std::ios::binary) << "previous session\n"; }
    kon::SessionLog log;
    check(log.start(root, true), "log starts");
    check(std::filesystem::is_regular_file(root / "analysis" / "partida_anterior.log"), "previous log rotated");
    check(read_file(root / "analysis" / "partida_anterior.log") == "previous session\n", "previous log content kept");
    log.write("hello world");
    const auto immediate = read_file(root / "analysis" / "partida.log");
    check(immediate.size() > 18 && immediate[0] == '[' && immediate[1] == '+' && has_digits(immediate, 2, 4)
        && immediate[6] == '.' && has_digits(immediate, 7, 3) && immediate.substr(10) == "] hello world\n",
        "line visible without closing and timestamped");
    log.write("resource open=C:\\Us" "ers\\Some One\\games\\std.cpk ip 203.0.113.45 mac 00:1A:2B:3C:4D:5E host=example.org data=00ff10ab");
    const auto cleaned = read_file(root / "analysis" / "partida.log");
    check(cleaned.find("Some One") == std::string::npos && cleaned.find("C:\\Users") == std::string::npos, "absolute path with spaces removed");
    check(cleaned.find("203.0.113.45") == std::string::npos, "IPv4 removed");
    check(cleaned.find("00:1A:2B:3C:4D:5E") == std::string::npos, "MAC removed");
    check(cleaned.find("example.org") == std::string::npos && cleaned.find("00ff10ab") == std::string::npos, "host and packet data removed");
    check(cleaned.find("std.cpk") != std::string::npos, "resource file name kept");
    log.once("warn", "warning once");
    log.once("warn", "warning twice");
    check(read_file(root / "analysis" / "partida.log").find("warning twice") == std::string::npos, "once logs one line");
    log.finish("window_closed");
    check(read_file(root / "analysis" / "partida.log").find("end reason=window_closed\n") != std::string::npos, "end line written");
    check(!log.active(), "finished log inactive");
}
void session_log_cap(const std::filesystem::path& base) {
    const auto root = base / "cap";
    kon::SessionLog log;
    check(log.start(root, false), "cap log starts");
    log.write("first-line-marker " + std::string(180, 'a'));
    for (unsigned n = 2; n <= 6000; ++n) {
        log.write("recent-" + std::to_string(n) + " " + std::string(180, 'b'));
    }
    const auto path = root / "analysis" / "partida.log";
    const auto text = read_file(path);
    const auto size = std::filesystem::file_size(path);
    check(size <= kon::kSessionLogMaxBytes, "log stays under 1 MiB");
    check(text.find("first-line-marker") != std::string::npos, "first lines kept after compaction");
    check(text.find("recent-6000") != std::string::npos, "latest lines kept after compaction");
    check(text.find("log compacted") != std::string::npos, "compaction marker present");
}
void bug_report_tests(const std::filesystem::path& base) {
    using namespace kon;
    const auto root = base / "report";
    std::filesystem::create_directories(root / "analysis");
    std::string current;
    for (unsigned n = 1; n <= 20; ++n) {
        current += "[+" + std::to_string(n) + ".000] line-" + std::to_string(n) + " 203.0.113.45 00:1A:2B:3C:4D:5E C:\\Us" "ers\\Some One\\game\\file" + std::to_string(n) + ".bin\n";
    }
    { std::ofstream(root / "analysis" / "partida.log", std::ios::binary) << current; }
    {
        std::ofstream previous(root / "analysis" / "partida_anterior.log", std::ios::binary);
        previous << "old-marker-at-start\n" << std::string(400 * 1024, 'x') << "\nold-marker-at-end\n";
    }
    check(has_game_log(root), "game log detected");
    const auto tail = game_log_tail_lines(root, {}, 15);
    check(tail.size() == 15, "tail has requested line count");
    check(!tail.empty() && tail.front().find("line-6 ") != std::string::npos && tail.back().find("line-20 ") != std::string::npos, "tail keeps the latest lines");
    bool clean_tail = true;
    for (const auto& line : tail) {
        if (line.find("203.0.113.45") != std::string::npos || line.find("00:1A:2B:3C:4D:5E") != std::string::npos
            || line.find("Some One") != std::string::npos) clean_tail = false;
    }
    check(clean_tail, "tail lines cleaned");
    const auto attachment = build_game_log_attachment_text(root, "System info", "language=en", {});
    check(attachment.find("K-On! Houkago Live!! Recompiled " KON_VERSION_STRING) != std::string::npos, "attachment header version");
    check(attachment.find("System info") != std::string::npos && attachment.find("language=en") != std::string::npos, "attachment system and settings header");
    check(attachment.find("line-20 ") != std::string::npos, "attachment current log");
    check(attachment.find("old-marker-at-end") != std::string::npos && attachment.find("old-marker-at-start") == std::string::npos, "attachment keeps last 300 KB of previous log");
    check(attachment.find("203.0.113.45") == std::string::npos && attachment.find("00:1A:2B:3C:4D:5E") == std::string::npos
        && attachment.find("Some One") == std::string::npos, "attachment cleaned");
    std::tm when{};
    when.tm_year = 126; when.tm_mon = 11; when.tm_mday = 19; when.tm_hour = 14; when.tm_min = 5;
    check(game_log_attachment_name(when) == "kon-registro-20261219-1405.txt", "attachment file name");
    const auto previous_language = ui_language().load();
    ui_language().store(UiLanguage::English);
    BugReport report;
    report.title = "Title";
    report.happened = "It broke";
    report.system = "Windows";
    report.settings = "language=en";
    report.game_log_file = game_log_attachment_name(when);
    report.game_log_lines = tail;
    const auto body = report.body(true);
    check(body.find("### Game log") != std::string::npos, "English game log heading");
    check(body.find("Drag the file kon-registro-20261219-1405.txt here (it is in Downloads).") != std::string::npos, "English drag notice");
    ui_language().store(UiLanguage::Spanish);
    const auto spanish = report.body(true);
    check(spanish.find("### Registro de la partida") != std::string::npos, "Spanish game log heading");
    check(spanish.find("Arrastra aquí el archivo kon-registro-20261219-1405.txt (está en Descargas).") != std::string::npos, "Spanish drag notice");
    ui_language().store(UiLanguage::English);
    report.game_log_lines.clear();
    for (unsigned n = 0; n < 15; ++n) report.game_log_lines.push_back("[+0001.000] line " + std::to_string(n) + " " + std::string(80, 'z'));
    const auto link = issue_link(report);
    check(link.url.size() <= kReportUrlLimit, "issue link respects URL limit");
    check(!link.needs_clipboard, "only the log excerpt is trimmed");
    check(link.url.find("Game%20log") != std::string::npos, "issue link keeps the log section");
    check(link.url.find("kon-registro-20261219-1405.txt") != std::string::npos, "issue link keeps the file name");
    ui_language().store(previous_language);
}
} // namespace
int main() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto base = std::filesystem::temp_directory_path() / ("kon_session_log_test_" + std::to_string(stamp));
    std::error_code error;
    std::filesystem::create_directories(base, error);
    session_log_tests(base);
    session_log_cap(base);
    bug_report_tests(base);
    std::filesystem::remove_all(base, error);
    if (!failures) std::puts("PASS session_log_test");
    return failures != 0;
}

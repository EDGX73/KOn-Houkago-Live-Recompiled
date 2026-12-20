// K-On Houkago Live Recompiled.exe: the only program the player opens.
//  - Opens the pre-game launcher GUI (launcher_ui.hpp) so the player can
//    configure FPS, internal resolution, screen mode, renderer/GPU, language,
//    audio latency, FPS counter, Discord, updates and controls before playing,
//    install ISOs (including drag-and-drop), build the game with in-window
//    progress, and launch cleanly.
//  - Headless / test modes are preserved:
//      --no-launch        install/build in console mode without opening the GUI
//      --check-updates    open the update dialog directly
//      --quick-play       skip the launcher GUI and start the game immediately
//      KON_GAME_EXTRA_ARGS  automatically uses quick-play for automated tests
#include "kon_version.h"
#include "launcher_ui.hpp"
#include "native_build.hpp"
#include "native_install.hpp"
#include "native_update.hpp"
#include "ui_text.hpp"
#include "update_dialog.hpp"
#include <cstdio>
#include <future>
#include <optional>
#include <thread>
#include <iostream>
#include <string>
#include <vector>

namespace {
bool console_open = false;
kon::UiLanguage system_ui_language() {
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_SPANISH
        ? kon::UiLanguage::Spanish : kon::UiLanguage::English;
}
bool ask_ui_language(const std::filesystem::path& root, kon::UiLanguage system) {
    enum : int { kSpanishButton = 101, kEnglishButton = 102 };
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    const TASKDIALOG_BUTTON buttons[] = {
        {kSpanishButton, L"Español"},
        {kEnglishButton, L"English"},
    };
    TASKDIALOGCONFIG config{};
    config.cbSize = sizeof config;
    config.hInstance = GetModuleHandleW(nullptr);
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    config.pszWindowTitle = L"K-On! Houkago Live!! Recompiled";
    config.pszMainIcon = TD_INFORMATION_ICON;
    config.pszMainInstruction = L"Elige el idioma de la aplicación / Choose the app language";
    config.pszContent = L"El idioma del juego se elige aparte, en los ajustes del lanzador.\n"
                        L"The game language is chosen separately in the launcher settings.";
    config.cButtons = 2;
    config.pButtons = buttons;
    config.nDefaultButton = system == kon::UiLanguage::Spanish ? kSpanishButton : kEnglishButton;
    int chosen = 0;
    std::optional<kon::UiLanguage> picked;
    if (TaskDialogIndirect(&config, &chosen, nullptr, nullptr) == S_OK) {
        if (chosen == kSpanishButton) picked = kon::UiLanguage::Spanish;
        else if (chosen == kEnglishButton) picked = kon::UiLanguage::English;
    }
    if (!picked) {
        // Closed without choosing: follow the system language and do not save.
        kon::ui_language().store(system, std::memory_order_relaxed);
        return false;
    }
    kon::ui_language().store(*picked, std::memory_order_relaxed);
    kon::write_port_setting(root / "config" / "settings.ini", kon::kUiLanguageKey, kon::ui_language_id(*picked));
    return true;
}
void open_console() {
    if (console_open) return;
    console_open = true;
    AllocConsole();
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleTitleW(L"K-On! Houkago Live!! Recompiled " KON_VERSION_WIDE);
    FILE* f = nullptr;
    freopen_s(&f, "CONOUT$", "w", stdout);
    freopen_s(&f, "CONOUT$", "w", stderr);
    freopen_s(&f, "CONIN$", "r", stdin);
    std::cout.clear();
    std::cerr.clear();
    std::cin.clear();
    std::cout << "K-On! Houkago Live!! Recompiled " KON_VERSION_STRING "\n\n";
}
void wait_key() {
    std::cout << "\n" << kon::tr("Pulsa Intro para cerrar.", "Press Enter to close.") << std::flush;
    std::string line;
    std::getline(std::cin, line);
}
void remember_skipped_version(const std::filesystem::path& root, const std::string& tag) {
    kon::write_port_setting(root / "config" / "actualizacion_omitida.txt", "version", tag);
}
void restart_launcher(const std::filesystem::path& root, int argc, wchar_t** argv, bool drop_check_updates) {
    wchar_t module[MAX_PATH]{};
    GetModuleFileNameW(nullptr, module, MAX_PATH);
    std::wstring command = kon::quoted(module);
    for (int i = 1; i < argc; ++i) {
        if (drop_check_updates && std::wstring(argv[i]) == L"--check-updates") continue;
        command += L" " + kon::quoted(argv[i]);
    }
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, root.wstring().c_str(), &si, &pi))
        throw std::runtime_error(kon::tr(
            "Se instaló la actualización, pero no se pudo reiniciar el lanzador. Ábrelo de nuevo desde la carpeta del juego",
            "The update was installed, but the launcher could not be restarted. Open it again from the game folder"));
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}
bool offer_update_headless(const std::filesystem::path& root, int argc, wchar_t** argv) {
    if (kon::read_port_setting(root / "config" / "settings.ini", "updates").value_or("1") == "0") return false;
    std::packaged_task<std::optional<kon::ReleaseInfo>()> request([] {
        try { return kon::latest_release(); } catch (const std::exception&) { return std::optional<kon::ReleaseInfo>{}; }
    });
    // The request owns its state and can finish after the launcher stops waiting.
    auto check = request.get_future();
    std::thread(std::move(request)).detach();
    if (check.wait_for(std::chrono::seconds(4)) != std::future_status::ready) return false;
    const auto release = check.get();
    if (!release) return false;
    const auto latest = kon::Version::parse(release->tag), current = kon::Version::parse(KON_VERSION_STRING);
    if (!latest || !current || !(*current < *latest)) return false;
    if (kon::launcher_ui_detail::read_skipped_version(root) == release->tag) return false;
    const bool auto_install = _wgetenv(L"KON_UPDATE_YES") != nullptr;
    const auto outcome = kon::run_update_dialog(root, release, auto_install);
    if (!outcome) return false;
    if (outcome->action == kon::UpdateDialogResult::Action::Skipped) {
        remember_skipped_version(root, outcome->tag);
        return false;
    }
    if (outcome->action == kon::UpdateDialogResult::Action::Installed) {
        restart_launcher(root, argc, argv, false);
        return true;
    }
    return false;
}
bool check_updates_manually(const std::filesystem::path& root, int argc, wchar_t** argv) {
    const bool auto_install = _wgetenv(L"KON_UPDATE_YES") != nullptr;
    const auto outcome = kon::run_update_dialog(root, std::nullopt, auto_install);
    if (!outcome) return false;
    if (outcome->action == kon::UpdateDialogResult::Action::Skipped) remember_skipped_version(root, outcome->tag);
    if (outcome->action == kon::UpdateDialogResult::Action::Installed) {
        restart_launcher(root, argc, argv, true);
        return true;
    }
    return false;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    wchar_t module[MAX_PATH]{};
    GetModuleFileNameW(nullptr, module, MAX_PATH);
    auto root = std::filesystem::path(module).parent_path();
    // Development convenience: when running from build/<cfg>/ without recomp/
    // beside the executable, resolve the project root two levels up.
    {
        std::error_code ec;
        if (!std::filesystem::is_directory(root / "recomp", ec)
            && !std::filesystem::is_regular_file(root / "analysis/executables/pkon.elf", ec)
            && std::filesystem::is_regular_file(root.parent_path().parent_path() / "analysis/executables/pkon.elf", ec)) {
            root = root.parent_path().parent_path();
        }
    }
    const auto system_language = system_ui_language();
    std::optional<kon::UiLanguage> saved_ui_language;
    if (const auto saved = kon::read_port_setting(root / "config" / "settings.ini", kon::kUiLanguageKey))
        saved_ui_language = kon::parse_ui_language(*saved);
    kon::ui_language().store(saved_ui_language.value_or(system_language), std::memory_order_relaxed);

    std::vector<std::filesystem::path> isos;
    std::vector<std::wstring> game_args;
    std::string forced_language;
    bool rebuild = false, launch = true, check_updates = false, quick_play = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--rebuild") rebuild = true;
        else if (a == L"--no-launch") launch = false;
        else if (a == L"--check-updates") check_updates = true;
        else if (a == L"--quick-play") quick_play = true;
        else if (a == L"ja" || a == L"en") {
            forced_language = (a == L"ja") ? "ja" : "en";
            game_args.push_back(L"--language " + a);
        } else if (std::filesystem::is_regular_file(a)) {
            isos.emplace_back(a);
        }
    }
    if (_wgetenv(L"KON_GAME_EXTRA_ARGS") != nullptr) quick_play = true;
    if (!saved_ui_language && launch && !quick_play && !check_updates)
        ask_ui_language(root, system_language);

    try {
        {
            auto old = std::filesystem::path(module);
            old += L".old";
            std::error_code ignore;
            std::filesystem::remove(old, ignore);
        }
        if (check_updates) {
            check_updates_manually(root, argc, argv);
            return 0;
        }

        // Interactive GUI launcher (default when double-clicking the .exe).
        if (launch && !quick_play) {
            kon::LauncherWindow ui(root, std::move(isos), forced_language, rebuild,
                [&](bool drop_check) { restart_launcher(root, argc, argv, drop_check); });
            return ui.run();
        }

        // Headless CLI / quick-play path (--no-launch, --quick-play, automated tests).
        kon::GameBuild build{root};
        if (launch && offer_update_headless(root, argc, argv)) return 0;
        if (!std::filesystem::is_regular_file(build.elf()) || !kon::installed_content_available(root) || !isos.empty()) {
            open_console();
            std::cout << kon::tr("Instalación: solo necesitas tu ISO de K-On! Houkago Live!! (japonesa o la traducción inglesa).\n",
                "Installation: you only need your K-On! Houkago Live!! ISO (Japanese or the English translation).\n");
            if (kon::install_from_isos(root, isos)) { wait_key(); return 1; }
        }
        if (rebuild) std::filesystem::remove(build.cache() / "built_with.txt");
        if (build.has_toolkit() && !build.up_to_date()) {
            open_console();
            std::cout << "\n" << kon::tr("Preparando el juego para tu PC. Solo pasa la primera vez y tras una actualización.\n",
                "Preparing the game for your PC. Only happens the first time and after an update.\n") << std::flush;
            const auto start = GetTickCount64();
            build.build();
            std::cout << "\n" << kon::tr("Juego listo en ", "Game ready in ") << (GetTickCount64() - start + 500) / 1000
                      << kon::tr(" s.\n", " s.\n") << std::flush;
        }
        if (!launch) return 0;
        const auto exe = kon::launcher_ui_detail::resolve_game_executable(root, build);
        std::wstring command = kon::quoted(exe) + L" --root " + kon::quoted(root) + L" --window";
        for (const auto& a : game_args) command += L" " + a;
        if (const wchar_t* extra = _wgetenv(L"KON_GAME_EXTRA_ARGS")) command += std::wstring(L" ") + extra;
        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, root.wstring().c_str(), &si, &pi))
            throw std::runtime_error(kon::tr("No se pudo abrir el juego", "Could not open the game"));
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 0;
    } catch (const std::exception& e) {
        if (!launch || quick_play) {
            open_console();
            std::cout << "\nERROR: " << e.what() << "\n";
            wait_key();
        } else {
            const auto msg = kon::launcher_ui_detail::utf8_to_wide(e.what());
            MessageBoxW(nullptr, msg.c_str(), L"Error - K-On! Houkago Live!! Recompiled", MB_OK | MB_ICONERROR);
        }
        return 1;
    }
}

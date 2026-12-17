#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "kon_version.h"
#include "controls_dialog.hpp"
#include "content_mount.hpp"
#include "native_build.hpp"
#include "native_disc_integrity.hpp"
#include "native_install.hpp"
#include "native_port_settings.hpp"
#include "native_update.hpp"
#include "update_dialog.hpp"
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// Windows Pre-Game Launcher GUI (0.4.0): opens before the game so the player
// can configure FPS, internal resolution, screen mode, renderer/GPU, language,
// audio latency, FPS overlay, Discord, updates and controls, install ISOs
// (including drag-and-drop), build/update the game with in-window progress,
// and launch directly into K-On! Houkago Live!! Recompiled.
namespace kon {
namespace launcher_ui_detail {

constexpr int kIdFps = 3001;
constexpr int kIdScale = 3002;
constexpr int kIdScreen = 3003;
constexpr int kIdRenderer = 3004;
constexpr int kIdGpu = 3005;
constexpr int kIdLanguage = 3006;
constexpr int kIdAudio = 3007;
constexpr int kIdShowFps = 3008;
constexpr int kIdDiscord = 3009;
constexpr int kIdUpdatesChk = 3010;
constexpr int kIdControlsBtn = 3011;
constexpr int kIdAddIsoBtn = 3012;
constexpr int kIdUpdateBtn = 3013;
constexpr int kIdSavesBtn = 3014;
constexpr int kIdModsBtn = 3015;
constexpr int kIdRebuildBtn = 3016;
constexpr int kIdCrashBtn = 3017;
constexpr int kIdPlayBtn = 3018;
constexpr int kIdFpsPos = 3019;
constexpr int kIdFpsSize = 3020;
constexpr int kIdFpsStyle = 3021;

// Keep a custom block size intact when another control changes. The value
// describes a single block, not the combined latency of the two queued blocks.
inline std::string audio_block_setting(const std::optional<std::string>& saved) {
    if (saved && !saved->empty() && saved->find_first_not_of("0123456789.") == std::string::npos) {
        try {
            std::size_t end = 0;
            const auto ms = std::stod(*saved, &end);
            if (end == saved->size() && ms > 0 && ms <= 100) return *saved;
        } catch (const std::exception&) {}
    }
    return "23";
}

constexpr UINT kMsgProgress = WM_APP + 101;
constexpr UINT kMsgWorkDone = WM_APP + 102;
constexpr UINT kMsgUpdateFound = WM_APP + 103;
constexpr UINT kMsgGameExited = WM_APP + 104;

// Color palette matching Android's K-On! cherry/sakura theme.
constexpr COLORREF kColPrimary = RGB(136, 14, 79);     // #880E4F
constexpr COLORREF kColPrimaryHover = RGB(173, 20, 87); // #AD1457
constexpr COLORREF kColPrimaryDown = RGB(106, 10, 61);  // #6A0A3D
constexpr COLORREF kColPrimaryDis = RGB(194, 155, 174);
constexpr COLORREF kColBg = RGB(255, 247, 250);        // #FFF7FA
constexpr COLORREF kColCard = RGB(255, 255, 255);
constexpr COLORREF kColStatusBg = RGB(255, 228, 238);  // #FFE4EE
constexpr COLORREF kColBorder = RGB(232, 202, 215);
constexpr COLORREF kColText = RGB(43, 43, 43);
constexpr COLORREF kColMuted = RGB(102, 102, 102);
constexpr COLORREF kColOk = RGB(27, 94, 32);
constexpr COLORREF kColWarn = RGB(156, 66, 0);

struct SharedAlive {
    std::mutex mutex;
    bool alive = true;
};

struct ProgressPayload {
    std::wstring text;
    unsigned percent = 0;
};

enum class WorkKind { InstallIso, BuildGame, InstallAndPlay, BuildAndPlay };

struct WorkDonePayload {
    WorkKind kind = WorkKind::InstallIso;
    bool ok = false;
    std::wstring error;
};

struct UpdateFoundPayload {
    std::optional<ReleaseInfo> release;
    bool newer = false;
};

struct GameExitPayload {
    DWORD exit_code = 0;
    bool new_crash_report = false;
};

inline bool post_alive(HWND hwnd, const std::shared_ptr<SharedAlive>& alive, UINT msg, WPARAM wp, LPARAM lp) {
    std::lock_guard<std::mutex> lock(alive->mutex);
    if (!alive->alive || !hwnd || !IsWindow(hwnd)) return false;
    return PostMessageW(hwnd, msg, wp, lp) != 0;
}

inline std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(n > 0 ? std::size_t(n) : 0u, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

struct LangOption {
    std::string id;
    std::wstring label;
};

inline std::wstring locale_label(const std::string& id) {
    if (id == "en") return L"English";
    if (id == "ja") return L"\u65E5\u672C\u8A9E (Japon\u00E9s)";
    if (id == "es") return L"Espa\u00F1ol (es)";
    return utf8_to_wide(id);
}

inline std::vector<LangOption> detect_languages(const std::filesystem::path& root) {
    std::vector<LangOption> out;
    std::error_code ec;
    const auto extracted = root / "analysis" / "extracted";
    const bool has_snd = std::filesystem::is_regular_file(extracted / "jp" / "PSP_GAME/USRDIR/snd.cpk", ec);
    auto has_disc = [&](const char* folder) {
        return has_snd
            && std::filesystem::is_regular_file(extracted / folder / "PSP_GAME/USRDIR/std.cpk", ec)
            && std::filesystem::is_regular_file(extracted / folder / "PSP_GAME/SYSDIR/EBOOT.BIN", ec);
    };
    const bool has_en = has_disc("en");
    const bool has_jp = has_disc("jp");
    if (has_en) out.push_back({"en", locale_label("en")});
    if (has_jp) out.push_back({"ja", locale_label("ja")});
    if (has_en || has_jp) {
        const auto locales = root / "assets" / "locales";
        if (std::filesystem::is_directory(locales, ec)) {
            std::vector<std::string> packs;
            for (const auto& entry : std::filesystem::directory_iterator(locales, ec)) {
                if (!entry.is_directory(ec)) continue;
                const auto id = entry.path().filename().string();
                if (id == "en" || id == "ja" || !ContentMount::valid_language_id(id)) continue;
                if (std::filesystem::is_regular_file(entry.path() / "PSP_GAME/USRDIR/std.cpk", ec))
                    packs.push_back(id);
            }
            std::sort(packs.begin(), packs.end());
            for (const auto& id : packs) out.push_back({id, locale_label(id)});
        }
    }
    return out;
}

// Lightweight Vulkan GPU enumeration via LoadLibrary("vulkan-1.dll") so the
// launcher requires no Vulkan SDK link dependency.
inline std::vector<std::string> detect_vulkan_gpus() {
    std::vector<std::string> names;
    HMODULE vk = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!vk) return names;
    using VkResult = std::int32_t;
    using VkInstance = void*;
    using VkPhysicalDevice = void*;
    struct VkApplicationInfo {
        std::uint32_t sType; const void* pNext; const char* appName; std::uint32_t appVer;
        const char* engineName; std::uint32_t engineVer; std::uint32_t apiVersion;
    };
    struct VkInstanceCreateInfo {
        std::uint32_t sType; const void* pNext; std::uint32_t flags; const VkApplicationInfo* appInfo;
        std::uint32_t layerCount; const char* const* layers; std::uint32_t extCount; const char* const* exts;
    };
    struct VkPhysicalDevicePropertiesPrefix {
        std::uint32_t apiVersion, driverVersion, vendorID, deviceID, deviceType;
        char deviceName[256];
        std::uint8_t pad[1024];
    };
    using CreateInstFn = VkResult(WINAPI*)(const VkInstanceCreateInfo*, const void*, VkInstance*);
    using DestroyInstFn = void(WINAPI*)(VkInstance, const void*);
    using EnumDevFn = VkResult(WINAPI*)(VkInstance, std::uint32_t*, VkPhysicalDevice*);
    using GetPropsFn = void(WINAPI*)(VkPhysicalDevice, VkPhysicalDevicePropertiesPrefix*);
    auto pCreate = reinterpret_cast<CreateInstFn>(GetProcAddress(vk, "vkCreateInstance"));
    auto pDestroy = reinterpret_cast<DestroyInstFn>(GetProcAddress(vk, "vkDestroyInstance"));
    auto pEnum = reinterpret_cast<EnumDevFn>(GetProcAddress(vk, "vkEnumeratePhysicalDevices"));
    auto pProps = reinterpret_cast<GetPropsFn>(GetProcAddress(vk, "vkGetPhysicalDeviceProperties"));
    if (pCreate && pDestroy && pEnum && pProps) {
        VkApplicationInfo app{0, nullptr, "kon_launcher", 1, "kon", 1, (1u << 22)};
        VkInstanceCreateInfo info{1, nullptr, 0, &app, 0, nullptr, 0, nullptr};
        VkInstance inst = nullptr;
        if (pCreate(&info, nullptr, &inst) == 0 && inst) {
            std::uint32_t count = 0;
            if (pEnum(inst, &count, nullptr) == 0 && count > 0 && count <= 16) {
                std::vector<VkPhysicalDevice> devs(count);
                if (pEnum(inst, &count, devs.data()) == 0) {
                    for (auto d : devs) {
                        VkPhysicalDevicePropertiesPrefix props{};
                        pProps(d, &props);
                        props.deviceName[255] = '\0';
                        std::string n(props.deviceName);
                        if (!n.empty() && std::find(names.begin(), names.end(), n) == names.end())
                            names.push_back(std::move(n));
                    }
                }
            }
            pDestroy(inst, nullptr);
        }
    }
    FreeLibrary(vk);
    return names;
}

inline std::filesystem::path resolve_game_executable(const std::filesystem::path& root, const GameBuild& build) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(build.game(), ec)) return build.game();
    // Development convenience: when running kon_launcher.exe inside build/native_full.
    wchar_t self_path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, self_path, MAX_PATH);
    const auto dev_exe = std::filesystem::path(self_path).parent_path() / "kon_boot_probe.exe";
    if (!build.has_toolkit() && std::filesystem::is_regular_file(dev_exe, ec)) return dev_exe;
    return build.game();
}

inline std::string read_skipped_version(const std::filesystem::path& root) {
    const auto skipped = root / "config" / "actualizacion_omitida.txt";
    const auto v = read_port_setting(skipped, "version");
    return v ? *v : std::string{};
}

inline void write_skipped_version(const std::filesystem::path& root, const std::string& tag) {
    write_port_setting(root / "config" / "actualizacion_omitida.txt", "version", tag);
}

} // namespace launcher_ui_detail

class LauncherWindow {
public:
    LauncherWindow(std::filesystem::path root,
                   std::vector<std::filesystem::path> initial_isos,
                   std::string forced_language,
                   bool force_rebuild,
                   std::function<void(bool)> restart_cb)
        : root_(std::move(root)),
          build_{root_},
          initial_isos_(std::move(initial_isos)),
          forced_language_(std::move(forced_language)),
          force_rebuild_(force_rebuild),
          restart_cb_(std::move(restart_cb)),
          alive_(std::make_shared<launcher_ui_detail::SharedAlive>()) {
        if (HDC dc = GetDC(nullptr)) {
            dpi_ = GetDeviceCaps(dc, LOGPIXELSX);
            ReleaseDC(nullptr, dc);
        }
        if (dpi_ < 96) dpi_ = 96;
    }

    ~LauncherWindow() {
        {
            std::lock_guard<std::mutex> lock(alive_->mutex);
            alive_->alive = false;
        }
        if (update_thread_.joinable()) update_thread_.detach();
        if (work_thread_.joinable()) work_thread_.join();
        if (game_wait_thread_.joinable()) game_wait_thread_.detach();
        if (font_title_) DeleteObject(font_title_);
        if (font_sub_) DeleteObject(font_sub_);
        if (font_section_) DeleteObject(font_section_);
        if (font_body_) DeleteObject(font_body_);
        if (font_small_) DeleteObject(font_small_);
        if (font_play_) DeleteObject(font_play_);
        if (brush_bg_) DeleteObject(brush_bg_);
        if (brush_card_) DeleteObject(brush_card_);
        if (brush_status_) DeleteObject(brush_status_);
        if (icon_large_) DestroyIcon(icon_large_);
    }

    int run() {
        INITCOMMONCONTROLSEX icc{sizeof icc, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&icc);

        WNDCLASSEXW wc{sizeof wc};
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &LauncherWindow::window_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
        if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
        wc.hbrBackground = nullptr;
        wc.lpszClassName = L"KOnPreGameLauncher";
        RegisterClassExW(&wc);

        constexpr int kClientW = 680;
        constexpr int kClientH = 576;
        RECT rc{0, 0, sc(kClientW), sc(kClientH)};
        const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
        const DWORD ex_style = WS_EX_CONTROLPARENT | WS_EX_APPWINDOW | WS_EX_ACCEPTFILES;
        AdjustWindowRectEx(&rc, style, FALSE, ex_style);
        const int w = rc.right - rc.left, h = rc.bottom - rc.top;
        const int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
        const int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

        hwnd_ = CreateWindowExW(ex_style, L"KOnPreGameLauncher",
            L"K-On! Houkago Live!! Recompiled " KON_VERSION_WIDE,
            style, x, y, w, h, nullptr, nullptr, wc.hInstance, this);
        if (!hwnd_) return 1;

        ShowWindow(hwnd_, SW_SHOWNORMAL);
        SetForegroundWindow(hwnd_);
        UpdateWindow(hwnd_);

        start_background_update_check();

        if (!initial_isos_.empty()) {
            auto dropped = std::move(initial_isos_);
            initial_isos_.clear();
            start_install_isos(std::move(dropped), false);
        } else if (force_rebuild_ && build_.has_toolkit() && std::filesystem::is_regular_file(build_.elf())) {
            std::error_code ec;
            std::filesystem::remove(build_.cache() / "built_with.txt", ec);
            start_build_game(false);
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (!IsDialogMessageW(hwnd_, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        return exit_code_;
    }

private:
    int sc(int v) const { return MulDiv(v, dpi_, 96); }
    HFONT make_font(int pt, int weight) const {
        return CreateFontW(-MulDiv(pt, dpi_, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    }

    std::filesystem::path settings_file() const { return root_ / "config" / "settings.ini"; }
    std::filesystem::path controls_file() const { return root_ / "config" / "controls.ini"; }
    std::filesystem::path crash_file() const { return root_ / "ultimo_fallo.txt"; }

    bool content_installed() const {
        std::error_code ec;
        return std::filesystem::is_regular_file(build_.elf(), ec) && installed_content_available(root_);
    }

    bool game_ready_to_launch() const {
        if (!content_installed()) return false;
        if (build_.has_toolkit()) return build_.up_to_date();
        std::error_code ec;
        return std::filesystem::is_regular_file(launcher_ui_detail::resolve_game_executable(root_, build_), ec);
    }

    bool create_controls() {
        font_title_ = make_font(15, FW_BOLD);
        font_sub_ = make_font(9, FW_NORMAL);
        font_section_ = make_font(10, FW_BOLD);
        font_body_ = make_font(9, FW_NORMAL);
        font_small_ = make_font(8, FW_NORMAL);
        font_play_ = make_font(11, FW_BOLD);

        brush_bg_ = CreateSolidBrush(launcher_ui_detail::kColBg);
        brush_card_ = CreateSolidBrush(launcher_ui_detail::kColCard);
        brush_status_ = CreateSolidBrush(launcher_ui_detail::kColStatusBg);

        const auto inst = GetModuleHandleW(nullptr);
        icon_large_ = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, sc(40), sc(40), LR_DEFAULTCOLOR));

        // Header right button (updates).
        update_btn_ = CreateWindowExW(0, L"BUTTON", L"Actualizaciones…",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            sc(504), sc(18), sc(158), sc(30), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(launcher_ui_detail::kIdUpdateBtn)), inst, nullptr);
        SendMessageW(update_btn_, WM_SETFONT, reinterpret_cast<WPARAM>(font_body_), TRUE);

        // Status card controls (inside 18, 78 -> 662, 146).
        status_title_ = CreateWindowExW(0, L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
            sc(32), sc(86), sc(616), sc(22), hwnd_, nullptr, inst, nullptr);
        SendMessageW(status_title_, WM_SETFONT, reinterpret_cast<WPARAM>(font_section_), TRUE);

        status_detail_ = CreateWindowExW(0, L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
            sc(32), sc(108), sc(616), sc(34), hwnd_, nullptr, inst, nullptr);
        SendMessageW(status_detail_, WM_SETFONT, reinterpret_cast<WPARAM>(font_small_), TRUE);

        progress_bar_ = CreateWindowExW(0, PROGRESS_CLASSW, nullptr,
            WS_CHILD | PBS_SMOOTH,
            sc(32), sc(131), sc(616), sc(10), hwnd_, nullptr, inst, nullptr);
        SendMessageW(progress_bar_, PBM_SETRANGE32, 0, 100);

        // Left card: Vídeo y rendimiento (18, 158 -> 334, 444).
        const int lx = sc(32), lctrl = sc(160), lcw = sc(160);
        int ly = sc(196);
        auto make_label = [&](int x, int y, int w, const wchar_t* text, bool card) {
            HWND h = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
                x, y, w, sc(20), hwnd_, nullptr, inst, nullptr);
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font_body_), TRUE);
            if (card) card_statics_.push_back(h);
            return h;
        };
        auto make_combo = [&](int x, int y, int w, int id) {
            HWND h = CreateWindowExW(0, L"COMBOBOX", nullptr,
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                x, y, w, sc(220), hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font_body_), TRUE);
            return h;
        };

        make_label(lx, ly + sc(4), sc(124), L"FPS objetivo:", true);
        fps_combo_ = make_combo(lctrl, ly, lcw, launcher_ui_detail::kIdFps);
        ly += sc(40);

        make_label(lx, ly + sc(4), sc(124), L"Resolución interna:", true);
        scale_combo_ = make_combo(lctrl, ly, lcw, launcher_ui_detail::kIdScale);
        ly += sc(40);

        make_label(lx, ly + sc(4), sc(124), L"Modo de pantalla:", true);
        screen_combo_ = make_combo(lctrl, ly, lcw, launcher_ui_detail::kIdScreen);
        ly += sc(40);

        make_label(lx, ly + sc(4), sc(124), L"Motor gráfico:", true);
        renderer_combo_ = make_combo(lctrl, ly, lcw, launcher_ui_detail::kIdRenderer);
        ly += sc(40);

        make_label(lx, ly + sc(4), sc(124), L"Adaptador GPU:", true);
        gpu_combo_ = make_combo(lctrl, ly, lcw, launcher_ui_detail::kIdGpu);
        ly += sc(38);

        video_note_ = CreateWindowExW(0, L"STATIC",
            L"F11 cambia pantalla completa y F3 los FPS en juego.",
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
            lx, ly, sc(288), sc(32), hwnd_, nullptr, inst, nullptr);
        SendMessageW(video_note_, WM_SETFONT, reinterpret_cast<WPARAM>(font_small_), TRUE);
        card_muted_.push_back(video_note_);

        // Right card: Juego, audio y controles (346, 158 -> 662, 444).
        const int rx = sc(360), rctrl = sc(478), rcw = sc(170);
        int ry = sc(196);

        make_label(rx, ry + sc(4), sc(114), L"Idioma:", true);
        lang_combo_ = make_combo(rctrl, ry, rcw, launcher_ui_detail::kIdLanguage);
        ry += sc(40);

        make_label(rx, ry + sc(4), sc(114), L"Búfer de audio:", true);
        audio_combo_ = make_combo(rctrl, ry, rcw, launcher_ui_detail::kIdAudio);
        ry += sc(42);

        auto make_check = [&](int x, int y, int w, const wchar_t* text, int id) {
            HWND h = CreateWindowExW(0, L"BUTTON", text,
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                x, y, w, sc(22), hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font_body_), TRUE);
            card_checks_.push_back(h);
            return h;
        };

        show_fps_chk_ = make_check(rx, ry, sc(288), L"Mostrar contador de FPS (F3)", launcher_ui_detail::kIdShowFps);
        ry += sc(26);
        make_label(rx, ry + sc(4), sc(114), L"Posición FPS:", true);
        fps_pos_combo_ = make_combo(rctrl, ry, rcw, launcher_ui_detail::kIdFpsPos);
        ry += sc(34);
        make_label(rx, ry + sc(4), sc(114), L"Aspecto FPS:", true);
        fps_size_combo_ = make_combo(rctrl, ry, sc(82), launcher_ui_detail::kIdFpsSize);
        fps_style_combo_ = make_combo(rctrl + sc(86), ry, sc(84), launcher_ui_detail::kIdFpsStyle);
        ry += sc(36);
        discord_chk_ = make_check(rx, ry, sc(288), L"Discord Rich Presence", launcher_ui_detail::kIdDiscord);
        ry += sc(26);
        updates_chk_ = make_check(rx, ry, sc(288), L"Buscar actualizaciones al iniciar", launcher_ui_detail::kIdUpdatesChk);
        ry += sc(34);

        controls_btn_ = CreateWindowExW(0, L"BUTTON", L"Controles…",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            rx, ry, sc(138), sc(32), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(launcher_ui_detail::kIdControlsBtn)), inst, nullptr);
        add_iso_btn_ = CreateWindowExW(0, L"BUTTON", L"Añadir ISO/CSO…",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            rx + sc(148), ry, sc(140), sc(32), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(launcher_ui_detail::kIdAddIsoBtn)), inst, nullptr);
        SendMessageW(controls_btn_, WM_SETFONT, reinterpret_cast<WPARAM>(font_body_), TRUE);
        SendMessageW(add_iso_btn_, WM_SETFONT, reinterpret_cast<WPARAM>(font_body_), TRUE);

        // Footer bar (504..560).
        const int fy = sc(512);
        saves_btn_ = CreateWindowExW(0, L"BUTTON", L"Partidas",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            sc(18), fy + sc(6), sc(82), sc(32), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(launcher_ui_detail::kIdSavesBtn)), inst, nullptr);
        mods_btn_ = CreateWindowExW(0, L"BUTTON", L"Mods",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            sc(108), fy + sc(6), sc(70), sc(32), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(launcher_ui_detail::kIdModsBtn)), inst, nullptr);
        rebuild_btn_ = CreateWindowExW(0, L"BUTTON", L"Recompilar",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            sc(186), fy + sc(6), sc(98), sc(32), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(launcher_ui_detail::kIdRebuildBtn)), inst, nullptr);
        crash_btn_ = CreateWindowExW(0, L"BUTTON", L"Último fallo",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            sc(292), fy + sc(6), sc(100), sc(32), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(launcher_ui_detail::kIdCrashBtn)), inst, nullptr);
        for (HWND b : {saves_btn_, mods_btn_, rebuild_btn_, crash_btn_})
            SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(font_body_), TRUE);

        play_btn_ = CreateWindowExW(0, L"BUTTON", L"▶  Jugar",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            sc(462), fy, sc(200), sc(44), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(launcher_ui_detail::kIdPlayBtn)), inst, nullptr);

        populate_static_combos();
        load_settings_to_ui();
        refresh_state_ui();
        return true;
    }

    void populate_static_combos() {
        fps_values_ = {30, 60, 120, 165};
        for (const wchar_t* s : {L"30 FPS (original PSP)", L"60 FPS (recomendado)", L"120 FPS", L"165 FPS"})
            SendMessageW(fps_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));

        scale_values_ = {1, 2, 3, 4};
        for (const wchar_t* s : {L"1× · 272p (original)", L"2× · 544p", L"3× · 816p", L"4× · 1088p"})
            SendMessageW(scale_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));

        for (const wchar_t* s : {L"Ventana", L"Pantalla completa"})
            SendMessageW(screen_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));

        renderer_values_ = {"auto", "cpu"};
        for (const wchar_t* s : {L"Automático (Vulkan)", L"Solo CPU (compatibilidad)"})
            SendMessageW(renderer_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));

        gpu_values_.clear();
        SendMessageW(gpu_combo_, CB_RESETCONTENT, 0, 0);
        auto add_gpu = [&](const std::string& val, const std::wstring& label) {
            gpu_values_.push_back(val);
            SendMessageW(gpu_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        };
        add_gpu("auto", L"Automático");
        add_gpu("integrated", L"Integrada (AMD / Intel)");
        add_gpu("discrete", L"Dedicada (NVIDIA / AMD)");
        for (const auto& name : launcher_ui_detail::detect_vulkan_gpus()) {
            add_gpu(name, launcher_ui_detail::utf8_to_wide(name));
        }

        audio_values_ = {"23", "12", "20", "32", "48"};
        for (const wchar_t* s : {L"Predeterminado (23 ms)", L"Muy corto (12 ms)", L"Corto (20 ms)", L"Estable (32 ms)", L"Largo (48 ms)"})
            SendMessageW(audio_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));

        fps_pos_values_ = {"top_left", "top_right", "bottom_left", "bottom_right"};
        for (const wchar_t* s : {L"Superior izquierda", L"Superior derecha", L"Inferior izquierda", L"Inferior derecha"})
            SendMessageW(fps_pos_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));

        fps_size_values_ = {"small", "medium", "large"};
        for (const wchar_t* s : {L"Pequeño", L"Mediano", L"Grande"})
            SendMessageW(fps_size_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));

        fps_style_values_ = {"clean", "pill"};
        for (const wchar_t* s : {L"Sin fondo", L"Translúcido"})
            SendMessageW(fps_style_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));
    }

    void refresh_languages_combo(const std::string& preferred) {
        lang_options_ = launcher_ui_detail::detect_languages(root_);
        SendMessageW(lang_combo_, CB_RESETCONTENT, 0, 0);
        if (lang_options_.empty()) {
            SendMessageW(lang_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"(Sin ISO instalada)"));
            SendMessageW(lang_combo_, CB_SETCURSEL, 0, 0);
            EnableWindow(lang_combo_, FALSE);
            return;
        }
        int sel = 0;
        for (std::size_t i = 0; i < lang_options_.size(); ++i) {
            SendMessageW(lang_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lang_options_[i].label.c_str()));
            if (lang_options_[i].id == preferred) sel = int(i);
        }
        SendMessageW(lang_combo_, CB_SETCURSEL, WPARAM(sel), 0);
        EnableWindow(lang_combo_, !busy_ && lang_options_.size() > 1);
    }

    void load_settings_to_ui() {
        const auto file = settings_file();
        auto read = [&](const char* key) { return read_port_setting(file, key); };

        // FPS: default 60 in pre-game launcher if not yet configured.
        unsigned fps = 60;
        if (const auto s = read("logic_fps")) {
            try { fps = unsigned(std::stoul(*s)); } catch (...) {}
        }
        int fps_idx = 1;
        for (std::size_t i = 0; i < fps_values_.size(); ++i)
            if (fps_values_[i] == fps) fps_idx = int(i);
        SendMessageW(fps_combo_, CB_SETCURSEL, WPARAM(fps_idx), 0);

        unsigned scale = 1;
        if (const auto s = read("internal_scale")) {
            try { scale = std::clamp(unsigned(std::stoul(*s)), 1u, 4u); } catch (...) {}
        }
        SendMessageW(scale_combo_, CB_SETCURSEL, WPARAM(scale - 1u), 0);

        const bool full = read("fullscreen").value_or("0") == "1";
        SendMessageW(screen_combo_, CB_SETCURSEL, WPARAM(full ? 1 : 0), 0);

        const bool cpu = read("renderer").value_or("auto") == "cpu";
        SendMessageW(renderer_combo_, CB_SETCURSEL, WPARAM(cpu ? 1 : 0), 0);

        const std::string gpu = read("gpu_adapter").value_or("auto");
        int gpu_idx = 0;
        for (std::size_t i = 0; i < gpu_values_.size(); ++i) {
            if (gpu_values_[i] == gpu) { gpu_idx = int(i); break; }
        }
        if (gpu_idx == 0 && gpu != "auto" && !gpu.empty()) {
            gpu_values_.push_back(gpu);
            SendMessageW(gpu_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(launcher_ui_detail::utf8_to_wide(gpu).c_str()));
            gpu_idx = int(gpu_values_.size() - 1);
        }
        SendMessageW(gpu_combo_, CB_SETCURSEL, WPARAM(gpu_idx), 0);

        const auto audio = launcher_ui_detail::audio_block_setting(read("audio_block_ms"));
        const auto found = std::find(audio_values_.begin(), audio_values_.end(), audio);
        const auto audio_idx = std::distance(audio_values_.begin(), found);
        if (found == audio_values_.end()) {
            audio_values_.push_back(audio);
            const auto label = L"Personalizado (" + launcher_ui_detail::utf8_to_wide(audio) + L" ms)";
            SendMessageW(audio_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        }
        SendMessageW(audio_combo_, CB_SETCURSEL, WPARAM(audio_idx), 0);

        SendMessageW(show_fps_chk_, BM_SETCHECK, read("show_fps").value_or("1") != "0" ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(fps_pos_combo_, CB_SETCURSEL, WPARAM(int(parse_fps_position(read("fps_position").value_or("top_left")))), 0);
        SendMessageW(fps_size_combo_, CB_SETCURSEL, WPARAM(int(parse_fps_size(read("fps_size").value_or("small")))), 0);
        SendMessageW(fps_style_combo_, CB_SETCURSEL, WPARAM(int(parse_fps_style(read("fps_style").value_or("clean")))), 0);
        SendMessageW(discord_chk_, BM_SETCHECK, read("discord").value_or("1") != "0" ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(updates_chk_, BM_SETCHECK, read("updates").value_or("1") != "0" ? BST_CHECKED : BST_UNCHECKED, 0);

        std::string pref_lang = !forced_language_.empty() ? forced_language_ : read("language").value_or("en");
        refresh_languages_combo(pref_lang);
        sync_renderer_dependent_controls();
    }

    void sync_renderer_dependent_controls() {
        const int rsel = int(SendMessageW(renderer_combo_, CB_GETCURSEL, 0, 0));
        const bool cpu = (rsel == 1);
        EnableWindow(scale_combo_, !busy_ && !cpu);
        EnableWindow(gpu_combo_, !busy_ && !cpu);
        const bool fps_on = SendMessageW(show_fps_chk_, BM_GETCHECK, 0, 0) == BST_CHECKED;
        EnableWindow(fps_pos_combo_, !busy_ && fps_on);
        EnableWindow(fps_size_combo_, !busy_ && fps_on);
        EnableWindow(fps_style_combo_, !busy_ && fps_on);
    }

    bool save_settings_from_ui() const {
        const auto file = settings_file();
        PortSettings values;
        const int fps_i = int(SendMessageW(fps_combo_, CB_GETCURSEL, 0, 0));
        if (fps_i >= 0 && std::size_t(fps_i) < fps_values_.size())
            values["logic_fps"] = std::to_string(fps_values_[std::size_t(fps_i)]);

        const int r_i = int(SendMessageW(renderer_combo_, CB_GETCURSEL, 0, 0));
        const bool cpu = (r_i == 1);
        values["renderer"] = cpu ? "cpu" : "auto";

        if (!cpu) {
            const int sc_i = int(SendMessageW(scale_combo_, CB_GETCURSEL, 0, 0));
            if (sc_i >= 0 && std::size_t(sc_i) < scale_values_.size())
                values["internal_scale"] = std::to_string(scale_values_[std::size_t(sc_i)]);
            const int g_i = int(SendMessageW(gpu_combo_, CB_GETCURSEL, 0, 0));
            if (g_i >= 0 && std::size_t(g_i) < gpu_values_.size())
                values["gpu_adapter"] = gpu_values_[std::size_t(g_i)];
        }

        const int scr_i = int(SendMessageW(screen_combo_, CB_GETCURSEL, 0, 0));
        values["fullscreen"] = scr_i == 1 ? "1" : "0";

        const int l_i = int(SendMessageW(lang_combo_, CB_GETCURSEL, 0, 0));
        if (l_i >= 0 && std::size_t(l_i) < lang_options_.size())
            values["language"] = lang_options_[std::size_t(l_i)].id;

        const int a_i = int(SendMessageW(audio_combo_, CB_GETCURSEL, 0, 0));
        if (a_i >= 0 && std::size_t(a_i) < audio_values_.size())
            values["audio_block_ms"] = audio_values_[std::size_t(a_i)];

        values["show_fps"] = SendMessageW(show_fps_chk_, BM_GETCHECK, 0, 0) == BST_CHECKED ? "1" : "0";
        const int fp_i = int(SendMessageW(fps_pos_combo_, CB_GETCURSEL, 0, 0));
        if (fp_i >= 0 && std::size_t(fp_i) < fps_pos_values_.size())
            values["fps_position"] = fps_pos_values_[std::size_t(fp_i)];
        const int fs_i = int(SendMessageW(fps_size_combo_, CB_GETCURSEL, 0, 0));
        if (fs_i >= 0 && std::size_t(fs_i) < fps_size_values_.size())
            values["fps_size"] = fps_size_values_[std::size_t(fs_i)];
        const int ft_i = int(SendMessageW(fps_style_combo_, CB_GETCURSEL, 0, 0));
        if (ft_i >= 0 && std::size_t(ft_i) < fps_style_values_.size())
            values["fps_style"] = fps_style_values_[std::size_t(ft_i)];
        values["discord"] = SendMessageW(discord_chk_, BM_GETCHECK, 0, 0) == BST_CHECKED ? "1" : "0";
        values["updates"] = SendMessageW(updates_chk_, BM_GETCHECK, 0, 0) == BST_CHECKED ? "1" : "0";
        if (write_port_settings(file, std::move(values))) return true;
        MessageBoxW(hwnd_, L"No se pudo guardar config\\settings.ini. Comprueba los permisos y el espacio disponible.",
                    L"Ajustes sin guardar", MB_OK | MB_ICONERROR);
        return false;
    }

    std::string selected_language() const {
        const int l_i = int(SendMessageW(lang_combo_, CB_GETCURSEL, 0, 0));
        if (l_i >= 0 && std::size_t(l_i) < lang_options_.size()) return lang_options_[std::size_t(l_i)].id;
        return "en";
    }

    void refresh_state_ui() {
        const bool installed = content_installed();
        const bool ready = game_ready_to_launch();
        std::error_code ec;
        const bool has_crash = std::filesystem::is_regular_file(crash_file(), ec);

        const std::string cur_lang = selected_language();
        refresh_languages_combo(!forced_language_.empty() ? forced_language_ :
                                read_port_setting(settings_file(), "language").value_or(cur_lang));

        if (!busy_) {
            ShowWindow(progress_bar_, SW_HIDE);
            if (!installed) {
                status_color_ = launcher_ui_detail::kColWarn;
                SetWindowTextW(status_title_, L"Falta tu ISO/CSO de PSP de K-On! Houkago Live!! (ULJM05709)");
                SetWindowTextW(status_detail_,
                    L"Compatible: .iso/.cso de PSP ULJM05709 (JP original o parche inglés PSP). "
                    L"NO sirve la versión HD de PS3 ni .zip/.7z/.xdelta. Arrastra el archivo aquí o pulsa «Añadir ISO/CSO…».");
                SetWindowTextW(play_btn_, L"Instalar ISO y jugar");
            } else if (!ready && build_.has_toolkit()) {
                status_color_ = launcher_ui_detail::kColPrimary;
                SetWindowTextW(status_title_, L"ISO detectada · Falta preparar el ejecutable para este PC");
                SetWindowTextW(status_detail_, L"Pulsa «Preparar y jugar» (tarda unos minutos solo la primera vez y tras actualizar).");
                SetWindowTextW(play_btn_, L"Preparar y jugar");
            } else if (!ready) {
                status_color_ = launcher_ui_detail::kColWarn;
                SetWindowTextW(status_title_, L"Falta la carpeta recomp/ o el ejecutable del juego");
                SetWindowTextW(status_detail_, L"Vuelve a descomprimir el paquete completo de Windows.");
                SetWindowTextW(play_btn_, L"▶  Jugar");
            } else {
                std::wstring discs;
                for (std::size_t i = 0; i < lang_options_.size(); ++i) {
                    if (i) discs += L", ";
                    discs += lang_options_[i].label;
                }
                status_color_ = launcher_ui_detail::kColOk;
                SetWindowTextW(status_title_, (L"✓ Juego listo para jugar · Idiomas: " + discs).c_str());
                SetWindowTextW(status_detail_,
                    L"Compatible: PSP ULJM05709 (.iso/.cso JP o parche inglés PSP; no PS3 HD). "
                    L"F1: controles · F8: online · F11: pantalla completa.");
                SetWindowTextW(play_btn_, L"▶  Jugar");
            }
            InvalidateRect(status_title_, nullptr, TRUE);
        }

        const bool en = !busy_;
        for (HWND h : {fps_combo_, screen_combo_, renderer_combo_, audio_combo_,
                       show_fps_chk_, discord_chk_, updates_chk_, controls_btn_, add_iso_btn_,
                       update_btn_, saves_btn_, mods_btn_}) {
            EnableWindow(h, en);
        }
        EnableWindow(lang_combo_, en && lang_options_.size() > 1);
        EnableWindow(rebuild_btn_, en && build_.has_toolkit() && installed);
        EnableWindow(crash_btn_, en && has_crash);
        ShowWindow(crash_btn_, has_crash ? SW_SHOW : SW_HIDE);
        EnableWindow(play_btn_, en && (!installed || build_.has_toolkit() || ready));
        sync_renderer_dependent_controls();
        InvalidateRect(play_btn_, nullptr, FALSE);
    }

    void set_busy_progress(const std::wstring& title, const std::wstring& detail, unsigned percent) {
        busy_ = true;
        status_color_ = launcher_ui_detail::kColPrimary;
        SetWindowTextW(status_title_, title.c_str());
        SetWindowTextW(status_detail_, detail.c_str());
        ShowWindow(progress_bar_, SW_SHOW);
        SendMessageW(progress_bar_, PBM_SETPOS, WPARAM(std::min(percent, 100u)), 0);
        InvalidateRect(status_title_, nullptr, TRUE);
        refresh_state_ui();
    }

    void start_background_update_check() {
        if (read_port_setting(settings_file(), "updates").value_or("1") == "0") return;
        update_thread_ = std::thread([root = root_, hwnd = hwnd_, alive = alive_] {
            auto* payload = new launcher_ui_detail::UpdateFoundPayload;
            try {
                payload->release = latest_release(5000);
                if (payload->release) {
                    const auto latest = Version::parse(payload->release->tag);
                    const auto current = Version::parse(KON_VERSION_STRING);
                    if (latest && current && *current < *latest) {
                        const auto skipped = launcher_ui_detail::read_skipped_version(root);
                        payload->newer = (skipped != payload->release->tag);
                    }
                }
            } catch (...) {}
            if (!launcher_ui_detail::post_alive(hwnd, alive, launcher_ui_detail::kMsgUpdateFound, 0,
                    reinterpret_cast<LPARAM>(payload))) {
                delete payload;
            }
        });
    }

    void start_install_isos(std::vector<std::filesystem::path> isos, bool then_play) {
        if (busy_) return;
        if (isos.empty()) {
            isos = choose_isos(hwnd_);
            if (isos.empty()) return;
        }
        if (work_thread_.joinable()) work_thread_.join();
        const auto kind = then_play ? launcher_ui_detail::WorkKind::InstallAndPlay
                                    : launcher_ui_detail::WorkKind::InstallIso;
        set_busy_progress(L"Instalando disco de PSP…", L"Comprobando imagen ISO…", 2);
        work_thread_ = std::thread([root = root_, isos = std::move(isos), kind, hwnd = hwnd_, alive = alive_] {
            auto* done = new launcher_ui_detail::WorkDonePayload{kind, false, {}};
            std::string err;
            const int rc = install_from_isos(root, isos,
                [hwnd, alive](const std::string& phase, unsigned pct) {
                    auto* p = new launcher_ui_detail::ProgressPayload{launcher_ui_detail::utf8_to_wide(phase), pct};
                    if (!launcher_ui_detail::post_alive(hwnd, alive, launcher_ui_detail::kMsgProgress, 0,
                            reinterpret_cast<LPARAM>(p))) delete p;
                }, &err, nullptr);
            done->ok = (rc == 0);
            if (!done->ok) done->error = launcher_ui_detail::utf8_to_wide(err.empty() ? "No se pudo instalar la ISO." : err);
            if (!launcher_ui_detail::post_alive(hwnd, alive, launcher_ui_detail::kMsgWorkDone, 0,
                    reinterpret_cast<LPARAM>(done))) delete done;
        });
    }

    void start_build_game(bool then_play) {
        if (busy_) return;
        if (work_thread_.joinable()) work_thread_.join();
        const auto kind = then_play ? launcher_ui_detail::WorkKind::BuildAndPlay
                                    : launcher_ui_detail::WorkKind::BuildGame;
        set_busy_progress(L"Preparando el juego para tu PC…", L"Solo pasa la primera vez y tras una actualización.", 3);
        work_thread_ = std::thread([root = root_, kind, hwnd = hwnd_, alive = alive_] {
            auto* done = new launcher_ui_detail::WorkDonePayload{kind, false, {}};
            try {
                GameBuild b{root};
                b.build([hwnd, alive](const std::string& phase, unsigned pct) {
                    auto* p = new launcher_ui_detail::ProgressPayload{launcher_ui_detail::utf8_to_wide(phase), pct};
                    if (!launcher_ui_detail::post_alive(hwnd, alive, launcher_ui_detail::kMsgProgress, 0,
                            reinterpret_cast<LPARAM>(p))) delete p;
                });
                done->ok = true;
            } catch (const std::exception& e) {
                done->error = launcher_ui_detail::utf8_to_wide(e.what());
            } catch (...) {
                done->error = L"Error desconocido durante la compilación.";
            }
            if (!launcher_ui_detail::post_alive(hwnd, alive, launcher_ui_detail::kMsgWorkDone, 0,
                    reinterpret_cast<LPARAM>(done))) delete done;
        });
    }

    void on_play_clicked() {
        if (busy_) return;
        if (!content_installed()) {
            start_install_isos({}, true);
            return;
        }
        if (build_.has_toolkit() && !build_.up_to_date()) {
            start_build_game(true);
            return;
        }
        launch_game_now();
    }

    void launch_game_now() {
        if (!save_settings_from_ui()) return;
        const auto exe = launcher_ui_detail::resolve_game_executable(root_, build_);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(exe, ec)) {
            MessageBoxW(hwnd_, L"No se encontró el ejecutable del juego. Pulsa «Recompilar» o vuelve a descomprimir el paquete.",
                L"K-On! Houkago Live!! Recompiled", MB_OK | MB_ICONERROR);
            return;
        }
        const std::string lang = selected_language();
        std::wstring cmd = quoted(exe) + L" --root " + quoted(root_) + L" --language "
            + launcher_ui_detail::utf8_to_wide(lang) + L" --window";
        if (const wchar_t* extra = _wgetenv(L"KON_GAME_EXTRA_ARGS")) cmd += std::wstring(L" ") + extra;

        std::filesystem::file_time_type crash_before{};
        const bool had_crash = std::filesystem::is_regular_file(crash_file(), ec);
        if (had_crash) crash_before = std::filesystem::last_write_time(crash_file(), ec);

        STARTUPINFOW si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                root_.wstring().c_str(), &si, &pi)) {
            MessageBoxW(hwnd_, L"No se pudo iniciar el proceso del juego.",
                L"K-On! Houkago Live!! Recompiled", MB_OK | MB_ICONERROR);
            return;
        }
        CloseHandle(pi.hThread);

        // Hide the launcher while the game runs; restore it automatically when the game exits
        // so the player can adjust settings and play again cleanly.
        ShowWindow(hwnd_, SW_HIDE);
        if (game_wait_thread_.joinable()) game_wait_thread_.detach();
        game_wait_thread_ = std::thread([proc = pi.hProcess, crash = crash_file(), had_crash, crash_before,
                                         hwnd = hwnd_, alive = alive_] {
            WaitForSingleObject(proc, INFINITE);
            DWORD code = 0;
            GetExitCodeProcess(proc, &code);
            CloseHandle(proc);
            std::error_code ec2;
            bool new_crash = false;
            if (std::filesystem::is_regular_file(crash, ec2)) {
                const auto now_time = std::filesystem::last_write_time(crash, ec2);
                if (!had_crash || now_time != crash_before) new_crash = true;
            }
            auto* payload = new launcher_ui_detail::GameExitPayload{code, new_crash};
            if (!launcher_ui_detail::post_alive(hwnd, alive, launcher_ui_detail::kMsgGameExited, 0,
                    reinterpret_cast<LPARAM>(payload))) delete payload;
        });
    }

    void open_update_dialog() {
        if (busy_) return;
        const bool auto_install = _wgetenv(L"KON_UPDATE_YES") != nullptr;
        const auto outcome = run_update_dialog(root_, available_update_, auto_install, hwnd_);
        if (!outcome) return;
        if (outcome->action == UpdateDialogResult::Action::Skipped && !outcome->tag.empty()) {
            launcher_ui_detail::write_skipped_version(root_, outcome->tag);
            available_update_.reset();
            SetWindowTextW(update_btn_, L"Actualizaciones…");
        } else if (outcome->action == UpdateDialogResult::Action::Installed) {
            if (restart_cb_) {
                try {
                    restart_cb_(false);
                } catch (const std::exception& e) {
                    MessageBoxW(hwnd_, launcher_ui_detail::utf8_to_wide(e.what()).c_str(), L"K-On! Houkago Live!! Recompiled", MB_OK | MB_ICONERROR);
                    return;
                }
            }
            DestroyWindow(hwnd_);
        }
    }

    void open_folder(const std::filesystem::path& path) {
        std::error_code ec;
        std::filesystem::create_directories(path, ec);
        ShellExecuteW(hwnd_, L"open", path.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    void paint_window(HDC dc) {
        RECT client{};
        GetClientRect(hwnd_, &client);
        FillRect(dc, &client, brush_bg_);

        // Top cherry header banner.
        RECT header{0, 0, client.right, sc(66)};
        HBRUSH hb = CreateSolidBrush(launcher_ui_detail::kColPrimary);
        FillRect(dc, &header, hb);
        DeleteObject(hb);

        RECT accent{0, sc(66), client.right, sc(69)};
        HBRUSH ab = CreateSolidBrush(launcher_ui_detail::kColPrimaryHover);
        FillRect(dc, &accent, ab);
        DeleteObject(ab);

        if (icon_large_) {
            DrawIconEx(dc, sc(18), sc(13), icon_large_, sc(40), sc(40), 0, nullptr, DI_NORMAL);
        }
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        HGDIOBJ old_font = SelectObject(dc, font_title_);
        RECT title_rc{sc(70), sc(12), sc(495), sc(38)};
        DrawTextW(dc, L"K-On! Houkago Live!! Recompiled", -1, &title_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, font_sub_);
        SetTextColor(dc, RGB(255, 214, 232));
        RECT sub_rc{sc(70), sc(38), sc(495), sc(58)};
        DrawTextW(dc, L"Versión " KON_VERSION_WIDE L" · Port nativo para Windows", -1, &sub_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        // Rounded card helper.
        HPEN border_pen = CreatePen(PS_SOLID, 1, launcher_ui_detail::kColBorder);
        HGDIOBJ old_pen = SelectObject(dc, border_pen);
        auto draw_card = [&](int x1, int y1, int x2, int y2, HBRUSH fill, const wchar_t* heading) {
            HGDIOBJ ob = SelectObject(dc, fill);
            RoundRect(dc, sc(x1), sc(y1), sc(x2), sc(y2), sc(10), sc(10));
            SelectObject(dc, ob);
            if (heading) {
                SelectObject(dc, font_section_);
                SetTextColor(dc, launcher_ui_detail::kColPrimary);
                RECT hr{sc(x1 + 14), sc(y1 + 10), sc(x2 - 14), sc(y1 + 32)};
                DrawTextW(dc, heading, -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            }
        };

        draw_card(18, 78, 662, 148, brush_status_, nullptr);
        draw_card(18, 158, 334, 492, brush_card_, L"Vídeo y rendimiento");
        draw_card(346, 158, 662, 492, brush_card_, L"Juego, audio y controles");

        SelectObject(dc, old_pen);
        DeleteObject(border_pen);
        SelectObject(dc, old_font);
    }

    void draw_play_button(const DRAWITEMSTRUCT* dis) {
        if (!dis) return;
        HDC dc = dis->hDC;
        RECT rc = dis->rcItem;
        const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
        const bool selected = (dis->itemState & ODS_SELECTED) != 0;
        const bool focused = (dis->itemState & ODS_FOCUS) != 0;
        const COLORREF fill = disabled ? launcher_ui_detail::kColPrimaryDis
                            : selected ? launcher_ui_detail::kColPrimaryDown
                            : play_hover_ ? launcher_ui_detail::kColPrimaryHover
                            : launcher_ui_detail::kColPrimary;

        FillRect(dc, &rc, brush_bg_);
        HBRUSH br = CreateSolidBrush(fill);
        HPEN pen = CreatePen(PS_SOLID, focused ? 2 : 1, focused ? RGB(255, 210, 230) : fill);
        HGDIOBJ ob = SelectObject(dc, br);
        HGDIOBJ op = SelectObject(dc, pen);
        RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, sc(10), sc(10));
        SelectObject(dc, op);
        SelectObject(dc, ob);
        DeleteObject(pen);
        DeleteObject(br);

        wchar_t text[128]{};
        GetWindowTextW(dis->hwndItem, text, 128);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        HGDIOBJ of = SelectObject(dc, font_play_);
        DrawTextW(dc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, of);
    }

    static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<LauncherWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<LauncherWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            if (self) self->hwnd_ = hwnd;
            return TRUE;
        }
        case WM_CREATE:
            return (self && self->create_controls()) ? 0 : -1;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            if (self) {
                PAINTSTRUCT ps{};
                HDC dc = BeginPaint(hwnd, &ps);
                self->paint_window(dc);
                EndPaint(hwnd, &ps);
                return 0;
            }
            break;
        case WM_DRAWITEM:
            if (self && wp == launcher_ui_detail::kIdPlayBtn) {
                self->draw_play_button(reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
                return TRUE;
            }
            break;
        case WM_SETCURSOR:
            if (self && self->play_btn_) {
                const bool over = (reinterpret_cast<HWND>(wp) == self->play_btn_) && IsWindowEnabled(self->play_btn_);
                if (over != self->play_hover_) {
                    self->play_hover_ = over;
                    InvalidateRect(self->play_btn_, nullptr, FALSE);
                }
                if (over) {
                    SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649))); // IDC_HAND
                    return TRUE;
                }
            }
            break;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            if (self) {
                HDC dc = reinterpret_cast<HDC>(wp);
                HWND ctrl = reinterpret_cast<HWND>(lp);
                SetBkMode(dc, TRANSPARENT);
                if (ctrl == self->status_title_) {
                    SetTextColor(dc, self->status_color_);
                    return reinterpret_cast<LRESULT>(self->brush_status_);
                }
                if (ctrl == self->status_detail_) {
                    SetTextColor(dc, launcher_ui_detail::kColMuted);
                    return reinterpret_cast<LRESULT>(self->brush_status_);
                }
                if (std::find(self->card_muted_.begin(), self->card_muted_.end(), ctrl) != self->card_muted_.end()) {
                    SetTextColor(dc, launcher_ui_detail::kColMuted);
                    return reinterpret_cast<LRESULT>(self->brush_card_);
                }
                if (std::find(self->card_statics_.begin(), self->card_statics_.end(), ctrl) != self->card_statics_.end()
                    || std::find(self->card_checks_.begin(), self->card_checks_.end(), ctrl) != self->card_checks_.end()) {
                    SetTextColor(dc, launcher_ui_detail::kColText);
                    return reinterpret_cast<LRESULT>(self->brush_card_);
                }
                SetTextColor(dc, launcher_ui_detail::kColText);
                return reinterpret_cast<LRESULT>(self->brush_bg_);
            }
            break;
        case WM_DROPFILES:
            if (self) {
                HDROP drop = reinterpret_cast<HDROP>(wp);
                std::vector<std::filesystem::path> isos;
                if (!self->busy_) {
                    const UINT count = DragQueryFileW(drop, 0xFFFFFFFFu, nullptr, 0);
                    for (UINT i = 0; i < count; ++i) {
                        const UINT len = DragQueryFileW(drop, i, nullptr, 0);
                        std::wstring buf(len + 1, L'\0');
                        DragQueryFileW(drop, i, buf.data(), len + 1);
                        buf.resize(len);
                        std::filesystem::path p(buf);
                        std::error_code ec;
                        if (std::filesystem::is_regular_file(p, ec) && !ec) isos.push_back(std::move(p));
                    }
                }
                DragFinish(drop);
                if (!isos.empty()) self->start_install_isos(std::move(isos), false);
                return 0;
            }
            break;
        case WM_COMMAND:
            if (!self) break;
            switch (LOWORD(wp)) {
            case launcher_ui_detail::kIdRenderer:
                if (HIWORD(wp) == CBN_SELCHANGE) {
                    self->sync_renderer_dependent_controls();
                    self->save_settings_from_ui();
                }
                return 0;
            case launcher_ui_detail::kIdFps:
            case launcher_ui_detail::kIdScale:
            case launcher_ui_detail::kIdScreen:
            case launcher_ui_detail::kIdGpu:
            case launcher_ui_detail::kIdAudio:
            case launcher_ui_detail::kIdFpsPos:
            case launcher_ui_detail::kIdFpsSize:
            case launcher_ui_detail::kIdFpsStyle:
                if (HIWORD(wp) == CBN_SELCHANGE) self->save_settings_from_ui();
                return 0;
            case launcher_ui_detail::kIdLanguage:
                if (HIWORD(wp) == CBN_SELCHANGE) {
                    self->forced_language_.clear();
                    self->save_settings_from_ui();
                }
                return 0;
            case launcher_ui_detail::kIdShowFps:
                if (HIWORD(wp) == BN_CLICKED) {
                    self->sync_renderer_dependent_controls();
                    self->save_settings_from_ui();
                }
                return 0;
            case launcher_ui_detail::kIdDiscord:
            case launcher_ui_detail::kIdUpdatesChk:
                if (HIWORD(wp) == BN_CLICKED) self->save_settings_from_ui();
                return 0;
            case launcher_ui_detail::kIdControlsBtn:
                run_controls_dialog(hwnd, self->controls_file());
                return 0;
            case launcher_ui_detail::kIdAddIsoBtn:
                self->start_install_isos({}, false);
                return 0;
            case launcher_ui_detail::kIdUpdateBtn:
                self->open_update_dialog();
                return 0;
            case launcher_ui_detail::kIdSavesBtn:
                self->open_folder(self->root_ / "userdata");
                return 0;
            case launcher_ui_detail::kIdModsBtn:
                self->open_folder(self->root_ / "mods");
                return 0;
            case launcher_ui_detail::kIdRebuildBtn:
                if (!self->busy_ && self->build_.has_toolkit() && self->content_installed()) {
                    if (MessageBoxW(hwnd,
                            L"¿Quieres recompilar el ejecutable del juego desde tu ISO? Tus partidas y ajustes se conservan.",
                            L"Recompilar juego", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                        std::error_code ec;
                        std::filesystem::remove(self->build_.cache() / "built_with.txt", ec);
                        self->start_build_game(false);
                    }
                }
                return 0;
            case launcher_ui_detail::kIdCrashBtn:
                ShellExecuteW(hwnd, L"open", self->crash_file().wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return 0;
            case launcher_ui_detail::kIdPlayBtn:
            case IDOK:
                self->on_play_clicked();
                return 0;
            }
            break;
        case launcher_ui_detail::kMsgProgress:
            if (self) {
                std::unique_ptr<launcher_ui_detail::ProgressPayload> p(
                    reinterpret_cast<launcher_ui_detail::ProgressPayload*>(lp));
                SetWindowTextW(self->status_detail_, p->text.c_str());
                SendMessageW(self->progress_bar_, PBM_SETPOS, WPARAM(std::min(p->percent, 100u)), 0);
                return 0;
            }
            break;
        case launcher_ui_detail::kMsgWorkDone:
            if (self) {
                std::unique_ptr<launcher_ui_detail::WorkDonePayload> d(
                    reinterpret_cast<launcher_ui_detail::WorkDonePayload*>(lp));
                self->busy_ = false;
                if (self->work_thread_.joinable()) self->work_thread_.join();
                self->refresh_state_ui();
                if (!d->ok) {
                    const wchar_t* title = (d->kind == launcher_ui_detail::WorkKind::InstallIso
                                         || d->kind == launcher_ui_detail::WorkKind::InstallAndPlay)
                        ? L"Imagen no compatible o error al instalar"
                        : L"K-On! Houkago Live!! Recompiled";
                    MessageBoxW(hwnd, d->error.c_str(), title, MB_OK | MB_ICONERROR);
                } else if (d->kind == launcher_ui_detail::WorkKind::InstallAndPlay) {
                    if (self->build_.has_toolkit() && !self->build_.up_to_date()) self->start_build_game(true);
                    else self->launch_game_now();
                } else if (d->kind == launcher_ui_detail::WorkKind::BuildAndPlay) {
                    self->launch_game_now();
                }
                return 0;
            }
            break;
        case launcher_ui_detail::kMsgUpdateFound:
            if (self) {
                std::unique_ptr<launcher_ui_detail::UpdateFoundPayload> u(
                    reinterpret_cast<launcher_ui_detail::UpdateFoundPayload*>(lp));
                if (u->newer && u->release) {
                    self->available_update_ = *u->release;
                    const std::wstring label = L"⬇ Nueva " + launcher_ui_detail::utf8_to_wide(u->release->tag);
                    SetWindowTextW(self->update_btn_, label.c_str());
                }
                return 0;
            }
            break;
        case launcher_ui_detail::kMsgGameExited:
            if (self) {
                std::unique_ptr<launcher_ui_detail::GameExitPayload> e(
                    reinterpret_cast<launcher_ui_detail::GameExitPayload*>(lp));
                // Reload settings in case F3/F11 updated show_fps/fullscreen in-game.
                self->load_settings_to_ui();
                self->refresh_state_ui();
                ShowWindow(hwnd, SW_SHOWNORMAL);
                SetForegroundWindow(hwnd);
                if (e->new_crash_report) {
                    self->status_color_ = launcher_ui_detail::kColWarn;
                    SetWindowTextW(self->status_title_, L"El juego se cerró inesperadamente (se guardó ultimo_fallo.txt)");
                    SetWindowTextW(self->status_detail_, L"Pulsa «Último fallo» para ver el informe de diagnóstico.");
                    InvalidateRect(self->status_title_, nullptr, TRUE);
                }
                return 0;
            }
            break;
        case WM_CLOSE:
            if (self && self->busy_) {
                MessageBoxW(hwnd, L"Espera a que termine la operación en curso antes de cerrar el lanzador.",
                    L"K-On! Houkago Live!! Recompiled", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            if (self) self->save_settings_from_ui();
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (self) {
                std::lock_guard<std::mutex> lock(self->alive_->mutex);
                self->alive_->alive = false;
            }
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    std::filesystem::path root_;
    GameBuild build_;
    std::vector<std::filesystem::path> initial_isos_;
    std::string forced_language_;
    bool force_rebuild_ = false;
    std::function<void(bool)> restart_cb_;
    std::shared_ptr<launcher_ui_detail::SharedAlive> alive_;

    HWND hwnd_ = nullptr;
    HWND status_title_ = nullptr, status_detail_ = nullptr, progress_bar_ = nullptr;
    HWND fps_combo_ = nullptr, scale_combo_ = nullptr, screen_combo_ = nullptr;
    HWND renderer_combo_ = nullptr, gpu_combo_ = nullptr;
    HWND lang_combo_ = nullptr, audio_combo_ = nullptr;
    HWND fps_pos_combo_ = nullptr, fps_size_combo_ = nullptr, fps_style_combo_ = nullptr;
    HWND show_fps_chk_ = nullptr, discord_chk_ = nullptr, updates_chk_ = nullptr;
    HWND controls_btn_ = nullptr, add_iso_btn_ = nullptr, update_btn_ = nullptr;
    HWND saves_btn_ = nullptr, mods_btn_ = nullptr, rebuild_btn_ = nullptr, crash_btn_ = nullptr;
    HWND play_btn_ = nullptr, video_note_ = nullptr;
    std::vector<HWND> card_statics_, card_muted_, card_checks_;

    HFONT font_title_ = nullptr, font_sub_ = nullptr, font_section_ = nullptr;
    HFONT font_body_ = nullptr, font_small_ = nullptr, font_play_ = nullptr;
    HBRUSH brush_bg_ = nullptr, brush_card_ = nullptr, brush_status_ = nullptr;
    HICON icon_large_ = nullptr;

    std::vector<unsigned> fps_values_, scale_values_;
    std::vector<std::string> renderer_values_, gpu_values_, audio_values_;
    std::vector<std::string> fps_pos_values_, fps_size_values_, fps_style_values_;
    std::vector<launcher_ui_detail::LangOption> lang_options_;
    std::optional<ReleaseInfo> available_update_;
    COLORREF status_color_ = launcher_ui_detail::kColText;
    int dpi_ = 96;
    bool busy_ = false, play_hover_ = false;
    int exit_code_ = 0;

    std::thread update_thread_, work_thread_, game_wait_thread_;
};
} // namespace kon

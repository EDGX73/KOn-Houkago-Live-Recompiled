#pragma once
#include "native_port_settings.hpp"
#include "native_stats.hpp"
#include "ui_text.hpp"
#include "win_dialog_util.hpp"
#include <windows.h>
#include <array>
#include <filesystem>
#include <string>
#include <vector>
// Launcher statistics settings: one independent 0/1 switch per overlay entry
// (kStatKeys: show_fps, stat_speed, stat_resolution, stat_temperature,
// stat_frametime, stat_cpu, stat_memory, stat_battery). Saving writes only
// those keys, so other settings and unknown user keys stay untouched.
namespace kon {
namespace stats_dialog_detail {
struct State {
    std::filesystem::path settings_file;
    HWND hwnd = nullptr;
    std::array<HWND, unsigned(Stat::Count)> checks{};
    HFONT title_font = nullptr, body_font = nullptr, small_font = nullptr;
    bool accepted = false;
};
inline const wchar_t* stat_label(Stat stat) {
    switch (stat) {
    case Stat::Fps: return kon::tr(L"Mostrar contador de FPS", L"Show FPS counter");
    case Stat::Speed: return kon::tr(L"Velocidad del juego", L"Game speed");
    case Stat::Resolution: return kon::tr(L"Resolución", L"Resolution");
    case Stat::Temperature: return kon::tr(L"Temperatura de la GPU", L"GPU temperature");
    case Stat::FrameTime: return kon::tr(L"Tiempo por fotograma", L"Frame time");
    case Stat::Cpu: return kon::tr(L"Uso de CPU", L"CPU usage");
    case Stat::Memory: return kon::tr(L"Memoria", L"Memory");
    case Stat::Battery: return kon::tr(L"Batería", L"Battery");
    default: return L"";
    }
}
inline bool save(State& state) {
    PortSettings values;
    for (unsigned i = 0; i < unsigned(Stat::Count); ++i) {
        const bool on = SendMessageW(state.checks[i], BM_GETCHECK, 0, 0) == BST_CHECKED;
        values[kStatKeys[i]] = on ? "1" : "0";
    }
    if (!write_port_settings(state.settings_file, std::move(values))) {
        MessageBoxW(state.hwnd, kon::tr(
                L"No se pudo guardar config\\settings.ini. Comprueba los permisos y el espacio disponible.",
                L"Could not save config\\settings.ini. Check permissions and free space."),
            kon::tr(L"Ajustes sin guardar", L"Settings not saved"), MB_OK | MB_ICONERROR);
        return false;
    }
    state.accepted = true;
    return true;
}
inline LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* state = reinterpret_cast<State*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (message) {
    case WM_NCCREATE:
        state = static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        if (state) state->hwnd = hwnd;
        return TRUE;
    case WM_COMMAND:
        if (!state) break;
        switch (LOWORD(wparam)) {
        case IDOK:
            if (save(*state)) DestroyWindow(hwnd);
            return 0;
        case IDCANCEL:
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE) { DestroyWindow(hwnd); return 0; }
        if (wparam == VK_RETURN) { if (state && save(*state)) DestroyWindow(hwnd); return 0; }
        break;
    case WM_DESTROY:
        break;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(43, 43, 43));
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
    }
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}
} // namespace stats_dialog_detail

inline bool run_stats_dialog(HWND owner, const std::filesystem::path& settings_file) {
    using namespace stats_dialog_detail;
    const int dpi = win_ui::screen_dpi();
    const auto sc = [dpi](int value) { return win_ui::px(dpi, value); };
    WNDCLASSEXW window_class{sizeof window_class};
    window_class.style = CS_HREDRAW | CS_VREDRAW;
    window_class.lpfnWndProc = &procedure;
    window_class.hInstance = GetModuleHandleW(nullptr);
    window_class.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    window_class.hIcon = LoadIconW(window_class.hInstance, MAKEINTRESOURCEW(1));
    if (!window_class.hIcon) window_class.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
    window_class.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    window_class.lpszClassName = L"KOnStatsDialog";
    RegisterClassExW(&window_class);
    const int client_w = sc(530), client_h = sc(430);
    const DWORD ex_style = WS_EX_CONTROLPARENT | (owner ? 0u : WS_EX_APPWINDOW);
    RECT rect{0, 0, client_w, client_h};
    AdjustWindowRectEx(&rect, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, FALSE, ex_style);
    const int width = rect.right - rect.left, height = rect.bottom - rect.top;
    const int x = std::max(0, (GetSystemMetrics(SM_CXSCREEN) - width) / 2);
    const int y = std::max(0, (GetSystemMetrics(SM_CYSCREEN) - height) / 2);
    State state;
    state.settings_file = settings_file;
    const std::wstring title = std::wstring(kon::tr(L"Estadísticas en pantalla", L"On-screen statistics"))
        + L" - K-On! Houkago Live!! Recompiled";
    const HWND hwnd = CreateWindowExW(ex_style, L"KOnStatsDialog", title.c_str(),
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, x, y, width, height,
        owner, nullptr, window_class.hInstance, &state);
    if (!hwnd) return false;
    state.hwnd = hwnd;
    const auto instance = window_class.hInstance;
    state.title_font = win_ui::make_font(dpi, 14, FW_BOLD);
    state.body_font = win_ui::make_font(dpi, 10, FW_NORMAL);
    state.small_font = win_ui::make_font(dpi, 9, FW_NORMAL);
    const int margin = sc(20), inner = client_w - 2 * margin;
    const HWND heading = CreateWindowExW(0, L"STATIC", kon::tr(L"Estadísticas en pantalla", L"On-screen statistics"),
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, margin, sc(14), inner, sc(26), hwnd, nullptr, instance, nullptr);
    SendMessageW(heading, WM_SETFONT, reinterpret_cast<WPARAM>(state.title_font), TRUE);
    const HWND intro = CreateWindowExW(0, L"STATIC", kon::tr(
            L"Elige qué datos se muestran durante el juego. Se aplican al iniciar la partida.",
            L"Choose which figures are shown while playing. Applied when the game starts."),
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, margin, sc(42), inner, sc(36), hwnd, nullptr, instance, nullptr);
    SendMessageW(intro, WM_SETFONT, reinterpret_cast<WPARAM>(state.small_font), TRUE);
    int row_y = sc(88);
    for (unsigned i = 0; i < unsigned(Stat::Count); ++i) {
        const auto key = kStatKeys[i];
        auto saved = read_port_setting(settings_file, key);
        const bool on = saved ? (*saved != "0") : (i == unsigned(Stat::Fps));
        std::wstring label = std::to_wstring(i + 1) + L".  " + stat_label(static_cast<Stat>(i));
        const HWND check = CreateWindowExW(0, L"BUTTON", label.c_str(),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, margin + sc(6), row_y, inner, sc(26),
            hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(2001 + i)), instance, nullptr);
        SendMessageW(check, WM_SETFONT, reinterpret_cast<WPARAM>(state.body_font), TRUE);
        SendMessageW(check, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
        state.checks[i] = check;
        row_y += sc(32);
    }
    const int button_y = client_h - sc(52);
    const HWND cancel = CreateWindowExW(0, L"BUTTON", kon::tr(L"Cancelar", L"Cancel"),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, client_w - margin - sc(222), button_y, sc(104), sc(34),
        hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDCANCEL)), instance, nullptr);
    const HWND ok = CreateWindowExW(0, L"BUTTON", kon::tr(L"Guardar", L"Save"),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, client_w - margin - sc(110), button_y, sc(110), sc(34),
        hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDOK)), instance, nullptr);
    SendMessageW(cancel, WM_SETFONT, reinterpret_cast<WPARAM>(state.body_font), TRUE);
    SendMessageW(ok, WM_SETFONT, reinterpret_cast<WPARAM>(state.body_font), TRUE);
    {
        win_ui::OwnerGuard guard(owner);
        ShowWindow(hwnd, SW_SHOWNORMAL);
        SetForegroundWindow(hwnd);
        UpdateWindow(hwnd);
        SetFocus(ok);
        MSG msg{};
        while (IsWindow(hwnd)) {
            const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
            if (got <= 0) {
                if (got == 0) PostQuitMessage(int(msg.wParam));
                break;
            }
            if (!IsDialogMessageW(hwnd, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    }
    if (state.title_font) DeleteObject(state.title_font);
    if (state.body_font) DeleteObject(state.body_font);
    if (state.small_font) DeleteObject(state.small_font);
    return state.accepted;
}
} // namespace kon

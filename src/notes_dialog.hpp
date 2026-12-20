#pragma once
#include "release_notes.hpp"
#include "ui_text.hpp"
#include "win_dialog_util.hpp"
#include <windows.h>
#include <string>
#include <string_view>
// Post-update "What's new" screen: brief summary above a scrollable plain-text
// copy of the complete release notes of the installed version. Shown once per
// version by the launcher; works offline from novedades.md.
namespace kon {
namespace notes_dialog_detail {
inline LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_COMMAND:
        if (LOWORD(wparam) == IDOK || LOWORD(wparam) == IDCANCEL) { DestroyWindow(hwnd); return 0; }
        break;
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE || wparam == VK_RETURN) { DestroyWindow(hwnd); return 0; }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        SetBkColor(dc, RGB(255, 255, 255));
        SetTextColor(dc, RGB(43, 43, 43));
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
    }
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}
} // namespace notes_dialog_detail

inline void run_release_notes_dialog(HWND owner, std::string_view version, const release_notes::Notes& notes) {
    const int dpi = win_ui::screen_dpi();
    const auto sc = [dpi](int value) { return win_ui::px(dpi, value); };
    WNDCLASSEXW window_class{sizeof window_class};
    window_class.style = CS_HREDRAW | CS_VREDRAW;
    window_class.lpfnWndProc = &notes_dialog_detail::procedure;
    window_class.hInstance = GetModuleHandleW(nullptr);
    window_class.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    window_class.hIcon = LoadIconW(window_class.hInstance, MAKEINTRESOURCEW(1));
    if (!window_class.hIcon) window_class.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
    window_class.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    window_class.lpszClassName = L"KOnReleaseNotesDialog";
    RegisterClassExW(&window_class);

    const int client_w = sc(660), client_h = sc(540);
    const DWORD ex_style = WS_EX_CONTROLPARENT | (owner ? 0u : WS_EX_APPWINDOW);
    RECT rect{0, 0, client_w, client_h};
    AdjustWindowRectEx(&rect, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, FALSE, ex_style);
    const int width = rect.right - rect.left, height = rect.bottom - rect.top;
    const int x = std::max(0, (GetSystemMetrics(SM_CXSCREEN) - width) / 2);
    const int y = std::max(0, (GetSystemMetrics(SM_CYSCREEN) - height) / 2);
    const std::wstring title = std::wstring(kon::tr(L"Novedades de la versión ", L"What's new in version ")) + win_ui::utf8_to_wide(version)
        + L" - K-On! Houkago Live!! Recompiled";
    const HWND hwnd = CreateWindowExW(ex_style, L"KOnReleaseNotesDialog", title.c_str(),
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, x, y, width, height,
        owner, nullptr, window_class.hInstance, nullptr);
    if (!hwnd) return;
    const auto instance = window_class.hInstance;
    const HFONT bold = win_ui::make_font(dpi, 15, FW_BOLD);
    const HFONT body = win_ui::make_font(dpi, 10, FW_NORMAL);
    const HFONT small = win_ui::make_font(dpi, 9, FW_NORMAL);
    const HFONT button_font = win_ui::make_font(dpi, 10, FW_NORMAL);
    const int margin = sc(18), inner = client_w - 2 * margin;
    const std::wstring heading = std::wstring(kon::tr(L"Novedades de la versión ", L"What's new in version "))
        + win_ui::utf8_to_wide(version);
    const HWND heading_ctrl = CreateWindowExW(0, L"STATIC", heading.c_str(),
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, margin, sc(14), inner, sc(26), hwnd, nullptr, instance, nullptr);
    SendMessageW(heading_ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(bold), TRUE);

    int y_cursor = sc(46);
    HWND summary_ctrl = nullptr;
    if (!notes.summary.empty()) {
        const HWND summary_label = CreateWindowExW(0, L"STATIC", kon::tr(L"Resumen", L"Summary"),
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, margin, y_cursor, inner, sc(20), hwnd, nullptr, instance, nullptr);
        SendMessageW(summary_label, WM_SETFONT, reinterpret_cast<WPARAM>(small), TRUE);
        y_cursor += sc(22);
        const auto summary = win_ui::display_text(win_ui::utf8_to_wide(notes.summary), 2000);
        summary_ctrl = CreateWindowExW(0, L"STATIC", summary.c_str(),
            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, margin, y_cursor, inner, sc(128), hwnd, nullptr, instance, nullptr);
        SendMessageW(summary_ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(body), TRUE);
        y_cursor += sc(136);
    }
    const HWND detail_label = CreateWindowExW(0, L"STATIC", kon::tr(L"Detalle completo", L"Full details"),
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, margin, y_cursor, inner, sc(20), hwnd, nullptr, instance, nullptr);
    SendMessageW(detail_label, WM_SETFONT, reinterpret_cast<WPARAM>(small), TRUE);
    y_cursor += sc(22);
    const int button_y = client_h - sc(52);
    const int detail_h = std::max(sc(80), button_y - y_cursor - sc(12));
    const std::wstring detail_text = notes.detail.empty()
        ? std::wstring(kon::tr(L"(Esta versión no incluye notas.)", L"(This release has no notes.)"))
        : win_ui::display_text(win_ui::utf8_to_wide(notes.detail), 2000000);
    const HWND detail = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", detail_text.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
        margin, y_cursor, inner, detail_h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(2001)), instance, nullptr);
    SendMessageW(detail, WM_SETFONT, reinterpret_cast<WPARAM>(body), TRUE);
    SendMessageW(detail, EM_SETLIMITTEXT, 0, 0);
    SendMessageW(detail, EM_SETSEL, 0, 0);

    const HWND close = CreateWindowExW(0, L"BUTTON", kon::tr(L"Cerrar", L"Close"),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, client_w - margin - sc(120), button_y, sc(120), sc(34),
        hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDOK)), instance, nullptr);
    SendMessageW(close, WM_SETFONT, reinterpret_cast<WPARAM>(button_font), TRUE);

    {
        win_ui::OwnerGuard guard(owner);
        ShowWindow(hwnd, SW_SHOWNORMAL);
        SetForegroundWindow(hwnd);
        UpdateWindow(hwnd);
        SetFocus(close);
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
    DeleteObject(bold); DeleteObject(body); DeleteObject(small); DeleteObject(button_font);
}
} // namespace kon

#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ui_text.hpp"
#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
// Small Win32 helpers shared by the launcher's modal dialogs (notes, update,
// release board, statistics). No game data and no external dependencies.
namespace kon::win_ui {
inline std::wstring utf8_to_wide(std::string_view text) {
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(std::size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), out.data(), n);
    return out;
}
inline int screen_dpi() {
    int dpi = 96;
    if (HDC dc = GetDC(nullptr)) { dpi = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(nullptr, dc); }
    return std::max(96, dpi);
}
inline int px(int dpi, int value) { return MulDiv(value, dpi, 96); }
inline HFONT make_font(int dpi, int points, int weight) {
    return CreateFontW(-MulDiv(points, dpi, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}
inline std::wstring windows_lines(const std::wstring& input) {
    std::wstring out;
    out.reserve(input.size() + 16);
    for (std::size_t i = 0; i < input.size(); ++i) {
        const wchar_t c = input[i];
        if (c == L'\r') {
            if (i + 1 < input.size() && input[i + 1] == L'\n') continue;
            out += L"\r\n";
        } else if (c == L'\n') out += L"\r\n";
        else out += c;
    }
    return out;
}
// Untrusted or externally supplied text shown in a control: control
// characters removed, line endings normalised, size bounded.
inline std::wstring display_text(const std::wstring& input, std::size_t max_chars = 200000) {
    std::wstring out;
    out.reserve(std::min(input.size(), max_chars + 16));
    for (std::size_t i = 0; i < input.size() && out.size() < max_chars; ++i) {
        wchar_t c = input[i];
        if (c == L'\r') {
            if (i + 1 < input.size() && input[i + 1] == L'\n') ++i;
            out += L'\n';
        } else if (c == L'\n') out += L'\n';
        else if (c == L'\t') out += L"  ";
        else if (c >= 0x20 && c != 0x7F) out += c;
    }
    if (input.size() > max_chars && out.size() >= max_chars) out += L"\u2026";
    return windows_lines(out);
}
struct OwnerGuard {
    HWND owner = nullptr;
    explicit OwnerGuard(HWND h) : owner(h) { if (owner) EnableWindow(owner, FALSE); }
    ~OwnerGuard() { if (owner && IsWindow(owner)) { EnableWindow(owner, TRUE); SetActiveWindow(owner); } }
    OwnerGuard(const OwnerGuard&) = delete;
    OwnerGuard& operator=(const OwnerGuard&) = delete;
};
} // namespace kon::win_ui

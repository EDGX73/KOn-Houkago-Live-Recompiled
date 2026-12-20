#pragma once
#include "bug_report.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>
// "Report a bug" window, shared by the launcher and the in-game menu.
namespace kon {
namespace bug_report_detail {
inline std::wstring wide(const std::string& s) { std::wstring w(std::size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), L'\0'); MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size())); return w; }
inline std::string narrow(const std::wstring& w) { std::string s(std::size_t(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), '\0'); WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr); return s; }
inline std::wstring window_text(HWND h) { std::wstring t(std::size_t(GetWindowTextLengthW(h)) + 1, L'\0'); t.resize(std::size_t(GetWindowTextW(h, t.data(), int(t.size())))); return t; }
inline std::wstring windows_lines(const std::wstring& in) { std::wstring out; for (const wchar_t c : in) { if (c == L'\n' && (out.empty() || out.back() != L'\r')) out += L'\r'; out += c; } return out; }
inline std::string unix_lines(std::string s) { std::erase(s, '\r'); return s; }
inline std::string registry_text(const wchar_t* key, const wchar_t* name) {
    wchar_t value[256]{}; DWORD size = sizeof value - sizeof(wchar_t);
    return RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS ? narrow(value) : std::string{};
}
inline std::string system_text(const std::string& presenter) {
    std::string out = "K-On! Houkago Live!! Recompiled " KON_VERSION_STRING "\nWindows ";
    constexpr auto nt = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    out += registry_text(nt, L"DisplayVersion") + " (" + registry_text(nt, L"CurrentBuildNumber") + ")";
    if (const auto cpu = registry_text(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString"); !cpu.empty()) out += "\nCPU: " + cpu;
    DISPLAY_DEVICEW gpu{}; gpu.cb = sizeof gpu; std::string last;
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &gpu, 0); ++i) if (const auto name = narrow(gpu.DeviceString); name != last) { out += "\nGPU: " + name; last = name; }
    MEMORYSTATUSEX memory{}; memory.dwLength = sizeof memory;
    if (GlobalMemoryStatusEx(&memory)) out += "\nRAM: " + std::to_string((memory.ullTotalPhys + (1ull << 29)) >> 30) + " GB";
    if (!presenter.empty()) out += "\nRenderer: " + presenter;
    return out;
}
inline std::vector<std::string> private_names(const std::filesystem::path& root) {
    std::vector<std::string> names;
    for (const wchar_t* key : {L"USERPROFILE", L"USERNAME", L"COMPUTERNAME", L"USERDOMAIN"}) if (const wchar_t* v = _wgetenv(key)) names.push_back(narrow(v));
    names.push_back(narrow(root.wstring()));
    return names;
}
inline std::filesystem::path downloads_folder() {
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DEFAULT, nullptr, &known)) && known) {
        std::filesystem::path folder(known);
        CoTaskMemFree(known);
        return folder;
    }
    if (known) CoTaskMemFree(known);
    if (const wchar_t* profile = _wgetenv(L"USERPROFILE")) return std::filesystem::path(profile) / L"Downloads";
    return {};
}
inline bool to_clipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    bool ok = false;
    if (const auto memory = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t))) {
        if (void* p = GlobalLock(memory)) { std::memcpy(p, text.c_str(), (text.size() + 1) * sizeof(wchar_t)); GlobalUnlock(memory); ok = SetClipboardData(CF_UNICODETEXT, memory) != nullptr; }
        if (!ok) GlobalFree(memory);
    }
    CloseClipboard();
    return ok;
}
struct Window {
    BugReport report; std::vector<std::string> names;
    std::filesystem::path root; std::vector<std::string> game_log_tail; bool game_log_available = false;
    HWND title = nullptr, happened = nullptr, preview = nullptr, attach = nullptr, game_log = nullptr; bool done = false, sent = false;
    BugReport current() const {
        BugReport r = report;
        r.title = clean_report(narrow(window_text(title)), names);
        r.happened = clean_report(unix_lines(narrow(window_text(happened))), names);
        if (SendMessageW(attach, BM_GETCHECK, 0, 0) != BST_CHECKED) r.failure.clear();
        if (game_log_available && game_log && SendMessageW(game_log, BM_GETCHECK, 0, 0) == BST_CHECKED) {
            r.game_log_file = game_log_attachment_name(std::time(nullptr));
            r.game_log_lines = game_log_tail;
        } else {
            r.game_log_file.clear();
            r.game_log_lines.clear();
        }
        return r;
    }
    void refresh() const { const auto r = current(); SetWindowTextW(preview, windows_lines(wide(r.body(true))).c_str()); }
    void send(HWND hwnd) {
        auto r = current();
        std::filesystem::path attachment;
        if (!r.game_log_file.empty()) {
            const auto folder = downloads_folder();
            if (folder.empty()) { MessageBoxW(hwnd, tr(L"No se pudo encontrar la carpeta Descargas.", L"The Downloads folder could not be found."), title_text(), MB_OK | MB_ICONWARNING); return; }
            attachment = folder / r.game_log_file;
            const auto text = build_game_log_attachment_text(root, report.system, report.settings, names);
            bool wrote = false;
            {
                std::ofstream out(attachment, std::ios::binary | std::ios::trunc);
                if (out) { out.write(text.data(), std::streamsize(text.size())); out.flush(); wrote = bool(out); }
            }
            if (!wrote) { MessageBoxW(hwnd, tr(L"No se pudo guardar el registro de la partida en Descargas.", L"The game log could not be saved to Downloads."), title_text(), MB_OK | MB_ICONWARNING); return; }
            r.game_log_lines = game_log_tail_lines(root, names, kReportLogTailLines);
        }
        const auto link = issue_link(r);
        if (link.needs_clipboard && !to_clipboard(hwnd, windows_lines(wide(r.body(true))))) { MessageBoxW(hwnd, tr(L"No se pudo copiar el informe. Vuelve a intentarlo.", L"The report could not be copied. Try again."), title_text(), MB_OK | MB_ICONWARNING); return; }
        if (link.needs_clipboard) MessageBoxW(hwnd, tr(L"El informe es demasiado largo para el enlace, así que está copiado. Cuando se abra GitHub, borra el texto del cuadro y pega el informe con Ctrl + V.", L"The report is too long for the link, so it has been copied. When GitHub opens, clear the text box and paste the report with Ctrl + V."), title_text(), MB_OK | MB_ICONINFORMATION);
        if (!attachment.empty()) {
            const auto select = L"/select,\"" + attachment.wstring() + L"\"";
            ShellExecuteW(hwnd, L"open", L"explorer.exe", select.c_str(), nullptr, SW_SHOWNORMAL);
        }
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd, L"open", wide(link.url).c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32) { MessageBoxW(hwnd, tr(L"No se pudo abrir el navegador.", L"The browser could not be opened."), title_text(), MB_OK | MB_ICONWARNING); return; }
        sent = true; done = true;
    }
    static const wchar_t* title_text() { return tr(L"Reportar un fallo", L"Report a bug"); }
    static LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
        else if (self && message == WM_COMMAND) {
            const int id = LOWORD(w);
            if (id == IDCANCEL) self->done = true;
            else if (id == 101) self->send(hwnd);
            else if ((HIWORD(w) == EN_CHANGE && (id == 100 || id == 102)) || id == 103 || id == 105) { if (self->preview && self->attach) self->refresh(); }
            return 0;
        } else if (self && message == WM_CLOSE) { self->done = true; return 0; }
        return DefWindowProcW(hwnd, message, w, l);
    }
};
} // namespace bug_report_detail

// Modal to `owner`, with its own message loop on the calling thread. Returns
// true when the browser was opened.
inline bool show_bug_report(HWND owner, const std::filesystem::path& root, const std::string& presenter = {}, bool after_crash = false) {
    using namespace bug_report_detail;
    Window state;
    state.names = private_names(root);
    state.root = root;
    state.game_log_available = has_game_log(root);
    state.game_log_tail = game_log_tail_lines(root, state.names, kReportLogTailLines);
    state.report.system = clean_report(system_text(presenter), state.names);
    state.report.settings = clean_report(report_settings(root / "config" / "settings.ini"), state.names);
    state.report.failure = clean_report(report_failure(root / "ultimo_fallo.txt"), state.names);
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW wc{}; wc.lpfnWndProc = Window::procedure; wc.hInstance = instance; wc.lpszClassName = L"KonBugReport"; wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE); wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    using GetDpi = UINT(WINAPI*)(HWND); unsigned dpi = 96;
    if (const auto get = reinterpret_cast<GetDpi>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"))) dpi = std::max(96u, get(owner));
    const auto px = [dpi](int v) { return MulDiv(v, int(dpi), 96); };
    RECT work{}; MONITORINFO monitor{}; monitor.cbSize = sizeof monitor; GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor); work = monitor.rcWork;
    const int width = std::min<int>(px(620), work.right - work.left), height = std::min<int>(px(680), work.bottom - work.top);
    const HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME | (GetWindowLongPtrW(owner, GWL_EXSTYLE) & WS_EX_TOPMOST), L"KonBugReport", Window::title_text(), WS_POPUP | WS_CAPTION | WS_SYSMENU,
        (work.left + work.right - width) / 2, (work.top + work.bottom - height) / 2, width, height, owner, nullptr, instance, &state);
    if (!hwnd) return false;
    const HFONT font = CreateFontW(-px(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    RECT client{}; GetClientRect(hwnd, &client);
    const int m = px(14), inner = client.right - 2 * m;
    const auto make = [&](const wchar_t* type, const wchar_t* text, DWORD style, int y, int h, int id, int x = -1, int w = 0) {
        const HWND c = CreateWindowExW(std::wcscmp(type, L"EDIT") == 0 ? WS_EX_CLIENTEDGE : 0, type, text, WS_CHILD | WS_VISIBLE | style, x < 0 ? m : x, y, w ? w : inner, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE); return c;
    };
    int y = px(10);
    make(L"STATIC", after_crash ? tr(L"El juego se cerró por un fallo. Cuenta qué estabas haciendo.", L"The game closed because of a failure. Tell us what you were doing.") : tr(L"Cuenta qué ha pasado. Se abrirá GitHub con el informe ya rellenado.", L"Tell us what happened. GitHub will open with the report filled in."), SS_LEFT, y, px(20), 0); y += px(24);
    make(L"STATIC", tr(L"Título", L"Title"), SS_LEFT, y, px(18), 0); y += px(20);
    state.title = make(L"EDIT", after_crash ? tr(L"El juego se cerró inesperadamente", L"The game closed unexpectedly") : L"", ES_AUTOHSCROLL | WS_TABSTOP, y, px(26), 100); y += px(34);
    make(L"STATIC", tr(L"Qué hacías y qué pasó", L"What you were doing and what happened"), SS_LEFT, y, px(18), 0); y += px(20);
    state.happened = make(L"EDIT", L"", ES_MULTILINE | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP, y, px(96), 102); y += px(104);
    SendMessageW(state.title, EM_SETLIMITTEXT, 120, 0); SendMessageW(state.happened, EM_SETLIMITTEXT, 4000, 0);
    const HWND attach = make(L"BUTTON", tr(L"Incluir el último informe de fallo", L"Include the last failure report"), BS_AUTOCHECKBOX | WS_TABSTOP, y, px(22), 103);
    if (state.report.failure.empty()) EnableWindow(attach, FALSE); else if (after_crash) SendMessageW(attach, BM_SETCHECK, BST_CHECKED, 0);
    y += px(28);
    const HWND log_check = make(L"BUTTON", tr(L"Guardar el registro de la partida para adjuntarlo", L"Save the game log to attach it"), BS_AUTOCHECKBOX | WS_TABSTOP, y, px(22), 105);
    if (state.game_log_available) SendMessageW(log_check, BM_SETCHECK, BST_CHECKED, 0); else EnableWindow(log_check, FALSE);
    y += px(26);
    make(L"STATIC", tr(L"El archivo se guarda en Descargas y puedes abrirlo y revisarlo antes de adjuntarlo.", L"The file is saved to Downloads and you can open and review it before attaching it."), SS_LEFT, y, px(34), 0); y += px(36);
    make(L"STATIC", tr(L"Esto es todo lo que se publicará. Las issues de GitHub son públicas y necesitas una cuenta.", L"This is everything that will be published. GitHub issues are public and you need an account."), SS_LEFT, y, px(38), 0); y += px(40);
    const int buttons = client.bottom - px(44);
    const HWND preview = make(L"EDIT", L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL | WS_TABSTOP, y, std::max(px(40), buttons - y - px(10)), 104);
    state.attach = attach; state.game_log = log_check; state.preview = preview; SendMessageW(preview, EM_SETLIMITTEXT, 0, 0); state.refresh();
    make(L"BUTTON", tr(L"Cancelar", L"Cancel"), BS_PUSHBUTTON | WS_TABSTOP, buttons, px(32), IDCANCEL, client.right - m - px(110), px(110));
    make(L"BUTTON", tr(L"Abrir en GitHub", L"Open in GitHub"), BS_DEFPUSHBUTTON | WS_TABSTOP, buttons, px(32), 101, client.right - m - px(270), px(150));
    EnableWindow(owner, FALSE); ShowWindow(hwnd, SW_SHOW); SetForegroundWindow(hwnd); SetFocus(after_crash ? state.happened : state.title);
    MSG msg{};
    while (!state.done) {
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) { if (!got) PostQuitMessage(int(msg.wParam)); break; }
        if (!IsWindow(hwnd)) break; // the owner was destroyed
        if (!IsDialogMessageW(hwnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (!IsWindow(hwnd)) break;
    }
    if (IsWindow(owner)) { EnableWindow(owner, TRUE); SetForegroundWindow(owner); }
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    DeleteObject(font);
    return state.sent;
}
} // namespace kon

#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "native_button_map.hpp"
#include "ui_text.hpp"
#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

// Modal Win32 dialog to view and edit config/controls.ini for keyboard and
// Xbox / PlayStation / Nintendo / generic controllers.
namespace kon {
namespace controls_dialog_detail {
constexpr int kDeviceCombo = 2001;
constexpr int kActionBase = 2100; // 2100..2107
constexpr int kResetButton = 2201;
constexpr int kSaveButton = 2202;
constexpr int kCancelButton = 2203;

struct ActionSpec {
    const char* key;
    const wchar_t* label;
    std::uint32_t bit;
};

inline constexpr std::array<ActionSpec, 8> kActions{{
    {"cross", L"Cruz (×)", psp_button::cross},
    {"circle", L"Círculo (○)", psp_button::circle},
    {"square", L"Cuadrado (□)", psp_button::square},
    {"triangle", L"Triángulo (△)", psp_button::triangle},
    {"l", L"Botón L", psp_button::l},
    {"r", L"Botón R", psp_button::r},
    {"start", L"START", psp_button::start},
    {"select", L"SELECT", psp_button::select},
}};

struct DeviceSpec {
    const char* section;
    const wchar_t* label;
    std::array<const char*, 8> defaults; // matches kActions order
};

inline constexpr std::array<DeviceSpec, 5> kDevices{{
    {"keyboard", L"Teclado", {"Z", "X", "A", "S", "Q", "W", "ENTER", "BACKSPACE"}},
    {"xbox", L"Mando Xbox", {"B", "A", "X", "Y", "LB", "RB", "MENU", "VIEW"}},
    {"playstation", L"Mando PlayStation", {"CROSS", "CIRCLE", "SQUARE", "TRIANGLE", "L1", "R1", "OPTIONS", "SHARE"}},
    {"nintendo", L"Mando Nintendo (Switch Pro)", {"B", "A", "Y", "X", "L", "R", "PLUS", "MINUS"}},
    {"generic", L"Mando genérico (botones 1–16)", {"2", "3", "1", "4", "5", "6", "10", "9"}},
}};

inline const wchar_t* action_label(std::size_t index) {
    static constexpr const wchar_t* kEnglish[8] = {
        L"Cross (×)", L"Circle (○)", L"Square (□)", L"Triangle (△)",
        L"L button", L"R button", L"START", L"SELECT",
    };
    return kon::tr(kActions[index].label, kEnglish[index]);
}

inline const wchar_t* device_label(std::size_t index) {
    static constexpr const wchar_t* kEnglish[5] = {
        L"Keyboard", L"Xbox controller", L"PlayStation controller",
        L"Nintendo controller (Switch Pro)", L"Generic controller (buttons 1–16)",
    };
    return kon::tr(kDevices[index].label, kEnglish[index]);
}

inline std::vector<std::string> options_for_device(std::size_t idx) {
    if (idx == 0) {
        std::vector<std::string> keys;
        for (char c = 'A'; c <= 'Z'; ++c) keys.emplace_back(1, c);
        for (char c = '0'; c <= '9'; ++c) keys.emplace_back(1, c);
        for (const char* k : {"ENTER", "BACKSPACE", "SPACE", "TAB", "SHIFT", "CTRL", "UP", "DOWN", "LEFT", "RIGHT"})
            keys.emplace_back(k);
        return keys;
    }
    if (idx == 1) return {"A", "B", "X", "Y", "LB", "RB", "MENU", "VIEW"};
    if (idx == 2) return {"CROSS", "CIRCLE", "SQUARE", "TRIANGLE", "L1", "R1", "OPTIONS", "SHARE"};
    if (idx == 3) return {"A", "B", "X", "Y", "L", "R", "PLUS", "MINUS"};
    std::vector<std::string> nums;
    for (int i = 1; i <= 16; ++i) nums.push_back(std::to_string(i));
    return nums;
}

inline std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(n > 0 ? std::size_t(n) : 0u, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

inline std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? std::size_t(n) : 0u, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::string trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

inline std::string to_lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline std::string to_upper(std::string s) {
    for (auto& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

inline std::string normalize_binding(std::size_t dev, std::string value) {
    value = to_upper(trim(value));
    if (dev == 0) {
        if (value == "BKSP") return "BACKSPACE";
        if (value == "RETURN") return "ENTER";
    } else if (dev == 1) {
        if (value == "START") return "MENU";
        if (value == "BACK") return "VIEW";
    } else if (dev == 2) {
        if (value == "CREATE") return "SHARE";
    }
    return value;
}

struct ControlsState {
    std::array<std::array<std::string, 8>, 5> bindings{};

    ControlsState() { reset_all(); }

    void reset_device(std::size_t dev) {
        for (std::size_t a = 0; a < 8; ++a) bindings[dev][a] = kDevices[dev].defaults[a];
    }

    void reset_all() {
        for (std::size_t d = 0; d < 5; ++d) reset_device(d);
    }

    void load(const std::filesystem::path& file) {
        reset_all();
        std::ifstream in(file);
        if (!in) return;
        std::string line;
        int cur_dev = -1;
        while (std::getline(in, line)) {
            if (const auto c = line.find_first_of("#;"); c != std::string::npos) line.erase(c);
            line = trim(line);
            if (line.empty()) continue;
            if (line.front() == '[' && line.back() == ']') {
                const auto sec = to_lower(trim(line.substr(1, line.size() - 2)));
                cur_dev = -1;
                for (std::size_t d = 0; d < kDevices.size(); ++d) {
                    if (sec == kDevices[d].section) { cur_dev = int(d); break; }
                }
                continue;
            }
            if (cur_dev < 0) continue;
            const auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            const auto act = to_lower(trim(line.substr(0, eq)));
            const auto val = normalize_binding(std::size_t(cur_dev), line.substr(eq + 1));
            const auto valid = options_for_device(std::size_t(cur_dev));
            if (std::find(valid.begin(), valid.end(), val) == valid.end()) continue;
            for (std::size_t a = 0; a < kActions.size(); ++a) {
                if (act == kActions[a].key) { bindings[std::size_t(cur_dev)][a] = val; break; }
            }
        }
    }

    bool save(const std::filesystem::path& file) const {
        std::error_code ec;
        if (!file.parent_path().empty()) std::filesystem::create_directories(file.parent_path(), ec);
        const auto tmp = std::filesystem::path(file).concat(".tmp");
        {
            std::ofstream out(tmp, std::ios::trunc);
            if (!out) return false;
            out << "# Reasignacion de botones del port (se lee al iniciar el juego).\n"
                << "# Editado desde el lanzador de K-On! Houkago Live!! Recompiled.\n";
            for (std::size_t d = 0; d < kDevices.size(); ++d) {
                out << "\n[" << kDevices[d].section << "]\n";
                for (std::size_t a = 0; a < kActions.size(); ++a) {
                    out << kActions[a].key << "=" << bindings[d][a] << "\n";
                }
            }
            out.flush();
            if (!out) return false;
        }
        std::filesystem::rename(tmp, file, ec);
        return !ec;
    }
};
} // namespace controls_dialog_detail

class ControlsDialog {
public:
    ControlsDialog(HWND owner, std::filesystem::path file)
        : owner_(owner), file_(std::move(file)) {
        if (HDC dc = GetDC(owner_)) {
            dpi_ = GetDeviceCaps(dc, LOGPIXELSX);
            ReleaseDC(owner_, dc);
        }
        if (dpi_ < 96) dpi_ = 96;
        state_.load(file_);
    }

    ~ControlsDialog() {
        if (font_) DeleteObject(font_);
        if (bold_) DeleteObject(bold_);
        if (small_) DeleteObject(small_);
        if (bg_brush_) DeleteObject(bg_brush_);
    }

    bool run() {
        WNDCLASSEXW wc{sizeof wc};
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &ControlsDialog::window_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
        wc.hbrBackground = nullptr;
        wc.lpszClassName = L"KOnControlsDialog";
        RegisterClassExW(&wc);

        RECT rc{0, 0, sc(470), sc(338)};
        const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
        AdjustWindowRectEx(&rc, style, FALSE, WS_EX_CONTROLPARENT);
        const int w = rc.right - rc.left, h = rc.bottom - rc.top;
        int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
        int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
        if (owner_ && IsWindow(owner_)) {
            RECT orc{};
            GetWindowRect(owner_, &orc);
            x = orc.left + ((orc.right - orc.left) - w) / 2;
            y = orc.top + ((orc.bottom - orc.top) - h) / 2;
        }

        if (owner_) EnableWindow(owner_, FALSE);
        hwnd_ = CreateWindowExW(WS_EX_CONTROLPARENT, L"KOnControlsDialog",
            kon::tr(L"Controles - K-On! Houkago Live!! Recompiled", L"Controls - K-On! Houkago Live!! Recompiled"),
            style, x, y, w, h, owner_, nullptr, wc.hInstance, this);
        if (!hwnd_) {
            if (owner_) EnableWindow(owner_, TRUE);
            return false;
        }
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        UpdateWindow(hwnd_);

        MSG msg{};
        BOOL gm = 0;
        while (!done_) {
            gm = GetMessageW(&msg, nullptr, 0, 0);
            if (gm <= 0) break;
            if (!hwnd_ || !IsDialogMessageW(hwnd_, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        const bool got_quit = !done_ && gm == 0;
        if (hwnd_ && IsWindow(hwnd_)) DestroyWindow(hwnd_);
        if (got_quit) PostQuitMessage(int(msg.wParam));
        if (owner_ && IsWindow(owner_)) {
            EnableWindow(owner_, TRUE);
            SetForegroundWindow(owner_);
        }
        return saved_;
    }

private:
    int sc(int v) const { return MulDiv(v, dpi_, 96); }
    HFONT make_font(int pt, int weight) const {
        return CreateFontW(-MulDiv(pt, dpi_, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    }

    void read_current_device_ui() {
        for (std::size_t a = 0; a < 8; ++a) {
            if (!combos_[a]) continue;
            const int sel = int(SendMessageW(combos_[a], CB_GETCURSEL, 0, 0));
            if (sel < 0) continue;
            wchar_t buf[64]{};
            SendMessageW(combos_[a], CB_GETLBTEXT, WPARAM(sel), reinterpret_cast<LPARAM>(buf));
            state_.bindings[device_][a] = controls_dialog_detail::wide_to_utf8(buf);
        }
    }

    void populate_device_ui(std::size_t dev) {
        device_ = dev;
        const auto opts = controls_dialog_detail::options_for_device(dev);
        for (std::size_t a = 0; a < 8; ++a) {
            HWND cb = combos_[a];
            SendMessageW(cb, CB_RESETCONTENT, 0, 0);
            int match = 0;
            for (std::size_t i = 0; i < opts.size(); ++i) {
                const auto wopt = controls_dialog_detail::utf8_to_wide(opts[i]);
                SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wopt.c_str()));
                if (opts[i] == state_.bindings[dev][a]) match = int(i);
            }
            SendMessageW(cb, CB_SETCURSEL, WPARAM(match), 0);
        }
    }

    bool create_controls() {
        font_ = make_font(10, FW_NORMAL);
        bold_ = make_font(10, FW_SEMIBOLD);
        small_ = make_font(9, FW_NORMAL);
        bg_brush_ = CreateSolidBrush(RGB(255, 247, 250));
        const auto inst = GetModuleHandleW(nullptr);
        const int m = sc(18);
        int y = sc(14);

        HWND title = CreateWindowExW(0, L"STATIC",
            kon::tr(L"Configuración de botones (config/controls.ini)", L"Button configuration (config/controls.ini)"),
            WS_CHILD | WS_VISIBLE | SS_LEFT, m, y, sc(434), sc(22), hwnd_, nullptr, inst, nullptr);
        SendMessageW(title, WM_SETFONT, reinterpret_cast<WPARAM>(bold_), TRUE);
        y += sc(28);

        HWND dev_lbl = CreateWindowExW(0, L"STATIC", kon::tr(L"Dispositivo:", L"Device:"),
            WS_CHILD | WS_VISIBLE | SS_LEFT, m, y + sc(4), sc(105), sc(20), hwnd_, nullptr, inst, nullptr);
        SendMessageW(dev_lbl, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);

        device_combo_ = CreateWindowExW(0, L"COMBOBOX", nullptr,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
            m + sc(110), y, sc(324), sc(200), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(controls_dialog_detail::kDeviceCombo)), inst, nullptr);
        SendMessageW(device_combo_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        for (std::size_t d = 0; d < controls_dialog_detail::kDevices.size(); ++d) {
            SendMessageW(device_combo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(controls_dialog_detail::device_label(d)));
        }
        SendMessageW(device_combo_, CB_SETCURSEL, 0, 0);
        y += sc(38);

        for (std::size_t a = 0; a < 8; ++a) {
            const int col = int(a / 4);
            const int row = int(a % 4);
            const int x = m + col * sc(222);
            const int ry = y + row * sc(34);
            HWND lbl = CreateWindowExW(0, L"STATIC", controls_dialog_detail::action_label(a),
                WS_CHILD | WS_VISIBLE | SS_LEFT, x, ry + sc(4), sc(104), sc(20), hwnd_, nullptr, inst, nullptr);
            SendMessageW(lbl, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);

            combos_[a] = CreateWindowExW(0, L"COMBOBOX", nullptr,
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                x + sc(106), ry, sc(104), sc(260), hwnd_,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(controls_dialog_detail::kActionBase + int(a))),
                inst, nullptr);
            SendMessageW(combos_[a], WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        }
        y += sc(4 * 34 + 10);

        note_ = CreateWindowExW(0, L"STATIC",
            kon::tr(L"Teclado fijo: Flechas = cruceta · I/J/K/L = stick analógico · F1 = ayuda · F3 = FPS · F8 = online · F11 = pantalla completa.",
                    L"Fixed keyboard: Arrows = D-pad · I/J/K/L = analog stick · F1 = help · F3 = FPS · F8 = online · F11 = fullscreen."),
            WS_CHILD | WS_VISIBLE | SS_LEFT, m, y, sc(434), sc(36), hwnd_, nullptr, inst, nullptr);
        SendMessageW(note_, WM_SETFONT, reinterpret_cast<WPARAM>(small_), TRUE);
        y += sc(48);

        HWND reset_btn = CreateWindowExW(0, L"BUTTON", kon::tr(L"Restaurar dispositivo", L"Reset device"),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            m, y, sc(166), sc(32), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(controls_dialog_detail::kResetButton)), inst, nullptr);
        HWND save_btn = CreateWindowExW(0, L"BUTTON", kon::tr(L"Guardar", L"Save"),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
            sc(470) - m - sc(200), y, sc(96), sc(32), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(controls_dialog_detail::kSaveButton)), inst, nullptr);
        HWND cancel_btn = CreateWindowExW(0, L"BUTTON", kon::tr(L"Cancelar", L"Cancel"),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            sc(470) - m - sc(96), y, sc(96), sc(32), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(controls_dialog_detail::kCancelButton)), inst, nullptr);
        for (HWND b : {reset_btn, save_btn, cancel_btn})
            SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);

        populate_device_ui(0);
        return true;
    }

    static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<ControlsDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<ControlsDialog*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            if (self) self->hwnd_ = hwnd;
            return TRUE;
        }
        case WM_CREATE:
            return (self && self->create_controls()) ? 0 : -1;
        case WM_ERASEBKGND:
            if (self && self->bg_brush_) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                FillRect(reinterpret_cast<HDC>(wp), &rc, self->bg_brush_);
                return 1;
            }
            break;
        case WM_CTLCOLORSTATIC:
            if (self && self->bg_brush_) {
                HDC dc = reinterpret_cast<HDC>(wp);
                SetBkMode(dc, TRANSPARENT);
                if (reinterpret_cast<HWND>(lp) == self->note_) SetTextColor(dc, RGB(102, 102, 102));
                else SetTextColor(dc, RGB(43, 43, 43));
                return reinterpret_cast<LRESULT>(self->bg_brush_);
            }
            break;
        case WM_COMMAND:
            if (!self) break;
            if (LOWORD(wp) == controls_dialog_detail::kDeviceCombo && HIWORD(wp) == CBN_SELCHANGE) {
                self->read_current_device_ui();
                const int sel = int(SendMessageW(self->device_combo_, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && sel < 5) self->populate_device_ui(std::size_t(sel));
                return 0;
            }
            if (LOWORD(wp) == controls_dialog_detail::kResetButton) {
                self->state_.reset_device(self->device_);
                self->populate_device_ui(self->device_);
                return 0;
            }
            if (LOWORD(wp) == controls_dialog_detail::kSaveButton || LOWORD(wp) == IDOK) {
                self->read_current_device_ui();
                if (!self->state_.save(self->file_)) {
                    MessageBoxW(hwnd, kon::tr(L"No se pudo guardar config/controls.ini.", L"Could not save config/controls.ini."),
                        kon::tr(L"Controles", L"Controls"), MB_OK | MB_ICONERROR);
                    return 0;
                }
                self->saved_ = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (LOWORD(wp) == controls_dialog_detail::kCancelButton || LOWORD(wp) == IDCANCEL) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (self) self->done_ = true;
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            if (self) self->hwnd_ = nullptr;
            break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    HWND owner_ = nullptr, hwnd_ = nullptr, device_combo_ = nullptr, note_ = nullptr;
    std::array<HWND, 8> combos_{};
    std::filesystem::path file_;
    controls_dialog_detail::ControlsState state_;
    std::size_t device_ = 0;
    int dpi_ = 96;
    bool done_ = false, saved_ = false;
    HFONT font_ = nullptr, bold_ = nullptr, small_ = nullptr;
    HBRUSH bg_brush_ = nullptr;
};

inline bool run_controls_dialog(HWND owner, const std::filesystem::path& file) {
    ControlsDialog dialog(owner, file);
    return dialog.run();
}
} // namespace kon

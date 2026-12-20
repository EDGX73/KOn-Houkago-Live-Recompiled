#pragma once
#include "kon_version.h"
#include "native_game_menu.hpp"
#include "native_port_settings.hpp"
#include "native_stats.hpp"
#include "native_video_settings.hpp"
#include "ui_text.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <functional>
#include <string>
#include <vector>
// In-game menu of the Windows version, opened with F1 or START + SELECT and
// drawn over the picture with GDI. It belongs to the presentation thread:
// keys, mouse and controller arrive there, also while the game is stopped.
namespace kon {
class WindowsGameMenu {
public:
    enum class Page { Closed, Main, Statistics, Controls, Exit, Countdown };
    struct Hooks {
        std::function<void(const std::string&, const std::string&)> save; // one key of settings.ini
        std::function<void()> online, report, exit, changed;
        std::function<bool()> fullscreen;
        std::function<void(bool)> set_fullscreen;
        std::function<bool()> auto_video;
        std::function<void(bool)> set_auto_video;
        std::atomic<bool>* show_fps = nullptr;
        std::atomic<int>*position = nullptr, *size = nullptr, *style = nullptr;
    };
    enum Key { Up, Down, Left, Right, Accept, Back };
    Hooks hooks;

    bool visible() const { return page_ != Page::Closed; }
    Page page() const { return page_; }
    void open() {
        if (visible()) return;
        auto& m = GameMenu::instance();
        fps_ = m.fps.load(); scale_ = m.scale.load();
        in_song_ = m.in_song.load(); network_ = m.network.load();
        row_ = main_row_ = 0; page_ = Page::Main;
        m.set_open(true);
        changed();
    }
    // Return to the game: at once, or after 3-2-1 when a song was stopped.
    void resume(std::uint64_t now_ms) {
        if (page_ == Page::Closed) return;
        if (in_song_ && GameMenu::instance().paused.load()) { page_ = Page::Countdown; countdown_end_ = now_ms + 3000; shown_second_ = 0; changed(); }
        else close();
    }
    void close() { page_ = Page::Closed; GameMenu::instance().set_open(false); changed(); }
    // Presentation thread, while visible. Returns true when the picture changed.
    bool tick(std::uint64_t now_ms) {
        if (page_ != Page::Countdown) return false;
        if (now_ms >= countdown_end_) { close(); return true; }
        const auto second = unsigned((countdown_end_ - now_ms + 999) / 1000);
        if (second == shown_second_) return false;
        shown_second_ = second; changed(); return true;
    }
    void key(Key k, std::uint64_t now_ms) {
        if (page_ == Page::Closed) return;
        if (page_ == Page::Countdown) { if (k == Back) { page_ = Page::Main; row_ = 0; changed(); } return; }
        const int count = int(rows().size());
        switch (k) {
        case Up: row_ = (row_ + count - 1) % count; break;
        case Down: row_ = (row_ + 1) % count; break;
        case Left: activate(row_, -1, now_ms); break;
        case Right: activate(row_, 1, now_ms); break;
        case Accept: activate(row_, 0, now_ms); break;
        case Back: if (page_ == Page::Main) resume(now_ms); else go(Page::Main); break;
        }
        changed();
    }
    // `x`,`y` in the coordinates of the last drawing.
    void pointer(int x, int y, bool click, std::uint64_t now_ms) {
        for (std::size_t i = 0; i < hit_.size(); ++i) {
            const POINT p{x, y};
            if (!PtInRect(&hit_[i], p)) continue;
            if (row_ != int(i)) { row_ = int(i); changed(); }
            if (click) { activate(row_, x < (hit_[i].left + hit_[i].right) * 2 / 3 && has_value(row_) ? -1 : 1, now_ms); changed(); }
            return;
        }
    }
    RECT layout(int width, int height) const {
        if (page_ == Page::Countdown) { // a small box: the player must see the notes
            const int side = height / 4;
            return {(width - side) / 2, (height - side) / 2, (width + side) / 2, (height + side) / 2};
        }
        const int w = std::min(width - 8, std::max(int(width * 0.62), std::min(width - 8, 300)));
        const int h = std::min(height - 8, int(height * 0.86));
        return {(width - w) / 2, (height - h) / 2, (width - w) / 2 + w, (height - h) / 2 + h};
    }
    void draw(HDC dc, int width, int height) {
        const RECT box = layout(width, height);
        const int saved = SaveDC(dc);
        SetBkMode(dc, TRANSPARENT);
        const HBRUSH panel = CreateSolidBrush(RGB(26, 21, 38)), edge = CreateSolidBrush(RGB(120, 100, 150)), pick = CreateSolidBrush(RGB(136, 14, 79));
        FillRect(dc, &box, panel); FrameRect(dc, &box, edge);
        const int px = std::max(11, int(box.bottom - box.top) / 19), pad = px;
        const HFONT normal = font(px, FW_NORMAL), bold = font(px, FW_SEMIBOLD), small = font(std::max(10, px * 4 / 5), FW_NORMAL), big = font(std::max(12, int(box.bottom - box.top) * 3 / 4), FW_BOLD);
        hit_.clear();
        if (page_ == Page::Countdown) {
            SelectObject(dc, big); SetTextColor(dc, RGB(255, 255, 255));
            RECT r = box; DrawTextW(dc, std::to_wstring(std::max(1u, shown_second_)).c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            RECT head{box.left + pad, box.top + pad * 2 / 3, box.right - pad, box.top + pad * 2 / 3 + px * 3 / 2};
            SelectObject(dc, bold); SetTextColor(dc, RGB(255, 196, 225));
            DrawTextW(dc, title(), -1, &head, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dc, small); SetTextColor(dc, RGB(175, 165, 195));
            if (page_ == Page::Main) DrawTextW(dc, L"v" KON_VERSION_WIDE, -1, &head, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            int y = head.bottom + px / 2;
            const auto note = message();
            if (!note.empty()) {
                SelectObject(dc, small); SetTextColor(dc, RGB(225, 220, 235));
                RECT r{box.left + pad, y, box.right - pad, box.bottom};
                RECT calc = r; DrawTextW(dc, note.c_str(), -1, &calc, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
                DrawTextW(dc, note.c_str(), -1, &r, DT_WORDBREAK | DT_NOPREFIX);
                y = calc.bottom + px / 2;
            }
            const auto list = rows();
            const int step = std::min(px * 3 / 2, std::max(1, int(box.bottom - y - px * 2) / std::max(1, int(list.size()))));
            for (std::size_t i = 0; i < list.size(); ++i, y += step) {
                const RECT r{box.left + pad / 2, y, box.right - pad / 2, y + step};
                hit_.push_back(r);
                if (int(i) == row_) FillRect(dc, &r, pick);
                RECT t{r.left + pad / 2, r.top, r.right - pad / 2, r.bottom};
                SelectObject(dc, int(i) == row_ ? bold : normal); SetTextColor(dc, RGB(255, 255, 255));
                DrawTextW(dc, list[i].label.c_str(), -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                if (!list[i].value.empty()) DrawTextW(dc, (L"‹  " + list[i].value + L"  ›").c_str(), -1, &t, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            }
            SelectObject(dc, small); SetTextColor(dc, RGB(175, 165, 195));
            RECT foot{box.left + pad, box.bottom - px * 3 / 2, box.right - pad, box.bottom - px / 3};
            DrawTextW(dc, tr(L"↑↓ elegir   ←→ cambiar   Intro/A aceptar   Esc/B volver", L"↑↓ select   ←→ change   Enter/A accept   Esc/B back"), -1, &foot, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        RestoreDC(dc, saved);
        for (const HFONT f : {normal, bold, small, big}) DeleteObject(f);
        for (const HBRUSH b : {panel, edge, pick}) DeleteObject(b);
    }
private:
    enum class Item { Resume, AutoVideo, Fps, Scale, Screen, Stats, Controls, Online, Report, Exit, StatSwitch, Position, Size, Style, Back, ConfirmExit };
    struct Row { Item item; std::wstring label, value; unsigned stat = 0; };
    Page page_ = Page::Closed;
    int row_ = 0, main_row_ = 0; // main_row_: where the main page was left
    unsigned fps_ = 30, scale_ = 1, shown_second_ = 0;
    bool in_song_ = false, network_ = false;
    std::uint64_t countdown_end_ = 0;
    std::vector<RECT> hit_;

    void changed() { if (hooks.changed) hooks.changed(); }
    void go(Page p) {
        if (page_ == Page::Main) main_row_ = row_;
        page_ = p; row_ = p == Page::Main ? main_row_ : 0;
    }
    static HFONT font(int px, int weight) {
        return CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    }
    const wchar_t* title() const {
        switch (page_) {
        case Page::Statistics: return tr(L"Estadísticas en pantalla", L"On-screen statistics");
        case Page::Controls: return tr(L"Controles", L"Controls");
        case Page::Exit: return tr(L"¿Salir al lanzador?", L"Exit to the launcher?");
        default: return tr(L"Menú", L"Menu");
        }
    }
    std::wstring message() const {
        if (page_ == Page::Exit) return tr(L"Se perderá lo que no hayas guardado en el juego.", L"Anything you have not saved in the game will be lost.");
        if (page_ == Page::Main && network_) return tr(L"Partida en red: el juego sigue en marcha mientras el menú está abierto.", L"Network play: the game keeps running while this menu is open.");
        if (page_ == Page::Controls) return tr(
            L"Flechas: cruceta   ·   I J K L: stick\nS: Triángulo   X: Círculo   Z: Cruz   A: Cuadrado\nQ: L   W: R   Intro: START   Retroceso: SELECT\n"
            L"La barra inferior del juego indica qué botón confirma y cuál vuelve.\n\nF1 o START + SELECT (1 s): este menú\nF3: mostrar u ocultar los FPS\nF8: jugar online\nF11 o Alt + Intro: pantalla completa\n\nEstas son las teclas originales. Puedes cambiarlas en el lanzador.",
            L"Arrows: d-pad   ·   I J K L: stick\nS: Triangle   X: Circle   Z: Cross   A: Square\nQ: L   W: R   Enter: START   Backspace: SELECT\n"
            L"The bar at the bottom of the game shows which button confirms and which goes back.\n\nF1 or START + SELECT (1 s): this menu\nF3: show or hide FPS\nF8: online play\nF11 or Alt + Enter: full screen\n\nThese are the default keys. You can change them in the launcher.");
        return {};
    }
    static const wchar_t* on_off(bool on) { return on ? tr(L"Sí", L"On") : tr(L"No", L"Off"); }
    std::vector<Row> rows() const {
        const auto back = Row{Item::Back, tr(L"Volver", L"Back"), {}};
        switch (page_) {
        case Page::Main: {
            std::vector<Row> list;
            list.push_back({Item::Resume, tr(L"Seguir jugando", L"Resume"), {}});
            if (hooks.auto_video && hooks.set_auto_video)
                list.push_back({Item::AutoVideo, tr(L"Calidad automática", L"Automatic quality"), on_off(hooks.auto_video())});
            list.push_back({Item::Fps, tr(L"Fotogramas por segundo", L"Frames per second"), std::to_wstring(fps_) + (fps_ == 30 ? tr(L" (original)", L" (original)") : L"")});
            if (GameMenu::instance().scale_limit.load() > 1) // the CPU renderer has only one
                list.push_back({Item::Scale, tr(L"Resolución interna", L"Internal resolution"), std::to_wstring(scale_) + L"×  " + std::to_wstring(scale_ * 272) + L"p"});
            list.push_back({Item::Screen, tr(L"Pantalla completa", L"Full screen"), on_off(hooks.fullscreen && hooks.fullscreen())});
            list.push_back({Item::Stats, tr(L"Estadísticas en pantalla…", L"On-screen statistics…"), {}});
            list.push_back({Item::Controls, tr(L"Controles…", L"Controls…"), {}});
            list.push_back({Item::Online, tr(L"Jugar online…", L"Online play…"), {}});
            list.push_back({Item::Report, tr(L"Reportar un fallo…", L"Report a bug…"), {}});
            list.push_back({Item::Exit, tr(L"Salir al lanzador", L"Exit to the launcher"), {}});
            return list;
        }
        case Page::Statistics: {
            const unsigned mask = stats_mask().load();
            const auto stat = [&](Stat s, const wchar_t* name) { const unsigned b = stat_bit(s); return Row{Item::StatSwitch, name, on_off(s == Stat::Fps ? hooks.show_fps && hooks.show_fps->load() : (mask & b) != 0), unsigned(s)}; };
            const int pos = hooks.position ? hooks.position->load() : 0, size = hooks.size ? hooks.size->load() : 0, style = hooks.style ? hooks.style->load() : 0;
            const wchar_t* places[]{tr(L"Arriba izq.", L"Top left"), tr(L"Arriba der.", L"Top right"), tr(L"Abajo izq.", L"Bottom left"), tr(L"Abajo der.", L"Bottom right")};
            const wchar_t* sizes[]{tr(L"Pequeño", L"Small"), tr(L"Mediano", L"Medium"), tr(L"Grande", L"Large")};
            return {stat(Stat::Fps, L"FPS"), stat(Stat::Speed, tr(L"Velocidad del juego", L"Game speed")), stat(Stat::Resolution, tr(L"Resolución", L"Resolution")),
                stat(Stat::Temperature, tr(L"Temperatura de la GPU", L"GPU temperature")), stat(Stat::FrameTime, tr(L"Tiempo por fotograma", L"Frame time")),
                stat(Stat::Cpu, tr(L"Uso de CPU", L"CPU usage")), stat(Stat::Memory, tr(L"Memoria", L"Memory")), stat(Stat::Battery, tr(L"Batería", L"Battery")),
                {Item::Position, tr(L"Posición", L"Position"), places[pos & 3]}, {Item::Size, tr(L"Tamaño", L"Size"), sizes[std::clamp(size, 0, 2)]},
                {Item::Style, tr(L"Fondo", L"Background"), on_off(style != 0)}, back};
        }
        case Page::Exit: return {{Item::Back, tr(L"Cancelar", L"Cancel"), {}}, {Item::ConfirmExit, tr(L"Salir", L"Exit"), {}}};
        default: return {back};
        }
    }
    bool has_value(int i) const { const auto list = rows(); return i >= 0 && i < int(list.size()) && !list[std::size_t(i)].value.empty(); }
    void save(const char* key, const std::string& value) { if (hooks.save) hooks.save(key, value); }
    // direction 0: accept (Enter); on a value it steps forward.
    void activate(int index, int direction, std::uint64_t now_ms) {
        const auto list = rows();
        if (index < 0 || index >= int(list.size())) return;
        const Row& r = list[std::size_t(index)];
        if (r.value.empty() && direction < 0) return;
        const int step = direction < 0 ? -1 : 1;
        switch (r.item) {
        case Item::Resume: resume(now_ms); break;
        case Item::Back: go(Page::Main); break;
        case Item::Stats: go(Page::Statistics); break;
        case Item::Controls: go(Page::Controls); break;
        case Item::Exit: go(Page::Exit); break;
        case Item::ConfirmExit: if (hooks.exit) hooks.exit(); break;
        case Item::Online: if (hooks.online) hooks.online(); break;
        case Item::Report: if (hooks.report) hooks.report(); break;
        case Item::Screen: if (hooks.set_fullscreen && hooks.fullscreen) hooks.set_fullscreen(!hooks.fullscreen()); break;
        case Item::AutoVideo:
            if (hooks.auto_video && hooks.set_auto_video) hooks.set_auto_video(!hooks.auto_video());
            break;
        case Item::Fps: {
            std::vector<unsigned> rates{30, 60, 120, 165};
            if (const unsigned hz = GameMenu::instance().screen_hz.load(); hz > 30 && hz <= 240) rates.push_back(hz);
            std::sort(rates.begin(), rates.end());
            rates.erase(std::unique(rates.begin(), rates.end()), rates.end());
            const int count = int(rates.size());
            int at = 0;
            for (int i = 0; i < count; ++i) if (rates[i] <= fps_) at = i; // a custom rate steps to its neighbours
            if (step < 0 && rates[at] < fps_) ++at;
            fps_ = rates[(at + step + count) % count];
            request_video({.fps = fps_}); // applied when the game goes on
            save("logic_fps", std::to_string(fps_)); // leaving from the menu keeps it too
            if (hooks.set_auto_video) hooks.set_auto_video(false);
            break;
        }
        case Item::Scale: {
            const unsigned limit = std::max(1u, GameMenu::instance().scale_limit.load());
            scale_ = unsigned((int(scale_) - 1 + step + int(limit)) % int(limit)) + 1;
            request_video({.scale = scale_});
            save("internal_scale", std::to_string(scale_));
            if (hooks.set_auto_video) hooks.set_auto_video(false);
            break;
        }
        case Item::StatSwitch:
            if (r.stat == unsigned(Stat::Fps)) { if (hooks.show_fps) { const bool on = !hooks.show_fps->load(); *hooks.show_fps = on; save("show_fps", on ? "1" : "0"); } }
            else { const unsigned bit = 1u << r.stat, mask = stats_mask().fetch_xor(bit) ^ bit; save(kStatKeys[r.stat], mask & bit ? "1" : "0"); }
            break;
        case Item::Position: if (hooks.position) { static constexpr const char* ids[]{"top_left", "top_right", "bottom_left", "bottom_right"}; const int v = (hooks.position->load() + step + 4) % 4; *hooks.position = v; save("fps_position", ids[v]); } break;
        case Item::Size: if (hooks.size) { static constexpr const char* ids[]{"small", "medium", "large"}; const int v = (hooks.size->load() + step + 3) % 3; *hooks.size = v; save("fps_size", ids[v]); } break;
        case Item::Style: if (hooks.style) { const int v = hooks.style->load() ? 0 : 1; *hooks.style = v; save("fps_style", v ? "pill" : "clean"); } break;
        }
    }
};
} // namespace kon

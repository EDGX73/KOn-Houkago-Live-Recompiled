#pragma once
#include "native_controls.hpp"
#include <atomic>
#include <cstdint>
namespace kon {
// State shared by the in-game menu (window thread on Windows, GameActivity on
// Android) and the runtime (game thread). The interface opens and closes the
// menu; the runtime stops the game's clock, audio and input while it is open.
// In local/online play the other consoles keep running, so only the input is
// held back and the game goes on.
struct GameMenu {
    std::atomic<bool> open{false};
    std::atomic<bool> auto_video{false};     // automatic quality (native_auto_video.hpp)
    std::atomic<bool> auto_available{false}; // it needs the Vulkan rasterizer
    std::atomic<unsigned> screen_hz{0};      // offered as a frame rate too
    // Times the menu was closed: the game rereads what was chosen in it, even
    // when it did not finish a frame meanwhile.
    std::atomic<unsigned> closed{0};
    void set_open(bool on) { if (open.exchange(on) && !on) ++closed; }
    std::atomic<bool> paused{false};   // the game is really stopped behind the menu
    std::atomic<bool> in_song{false};  // the interface counts down before resuming
    std::atomic<bool> network{false};  // local/online play: never pause
    std::atomic<unsigned> fps{30}, scale{1}, scale_limit{1}; // what the runtime uses now
    static GameMenu& instance() { static GameMenu menu; return menu; }
};

// START + SELECT held for one second opens the menu from any device. Neither
// button reaches the game from the moment both are down until both are up.
// After the menu closes, what is still held stays hidden until it is released:
// the press that closed the menu must not act on the game.
class MenuButtons {
public:
    static constexpr std::uint32_t kSelect = 0x1u, kStart = 0x8u, kBoth = kSelect | kStart;
    static constexpr std::uint64_t kHoldUs = 1000000u;
    // Returns true once when the menu must open.
    bool filter(HostPad& pad, std::uint64_t now_us, bool menu_open) {
        bool fire = false;
        if (!combo_ && !menu_open && (pad.buttons & kBoth) == kBoth) { combo_ = true; fired_ = false; since_ = now_us; }
        if (combo_) {
            if (!(pad.buttons & kBoth)) combo_ = false;
            else {
                if ((pad.buttons & kBoth) != kBoth) fired_ = true; // released early: this hold no longer counts
                else if (!fired_ && now_us - since_ >= kHoldUs) fired_ = fire = true;
                pad.buttons &= ~kBoth;
            }
        }
        if (menu_open) { was_open_ = true; pad = HostPad{}; return fire; }
        if (was_open_) { was_open_ = false; held_ = pad.buttons; }
        held_ &= pad.buttons;
        pad.buttons &= ~held_;
        return fire;
    }
private:
    bool combo_ = false, fired_ = false, was_open_ = false;
    std::uint64_t since_ = 0;
    std::uint32_t held_ = 0;
};
} // namespace kon

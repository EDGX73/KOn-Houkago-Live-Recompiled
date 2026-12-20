#pragma once
#include "platform/display_phase.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

// PC frame-rate modes (tools/apply_logic_rate_patch.py).  The original game
// runs its logic at 30 FPS and counts time in 1/60 s ticks (one PSP vblank,
// 1001000/60 us).  For every logic frame this paces the frame and computes the
// game time it represents, published to the patched generated code:
//   kon_logic_frame_ticks    whole ticks this frame (fractions accumulate)
//   kon_logic_frame_ticks_f  exact ticks this frame (0.5 at 120 FPS)
//   kon_logic_step30         whole 30 FPS frames this frame (for 30 FPS timers)
//   kon_logic_fps            logic frames per second
//   kon_logic_smooth_factor  per-frame factor equivalent to the original 1/2
// The 30 FPS mode targets two PSP vblanks, including elapsed time on late frames.
extern "C" {
extern std::uint32_t kon_logic_frame_ticks,kon_logic_step30,kon_logic_fps;
extern float kon_logic_frame_ticks_f,kon_logic_smooth_factor;
}
namespace kon {
// Optional mirror of the published rate. Android needs it because the game
// module is a separate shared object with its own copy of the kon_logic_*
// symbols (android/host_symbols.cpp): the runtime writes both, so the patched
// corpus inside the module sees the same ticks/steps as the runtime.
namespace detail {
struct RateMirror {
    std::uint32_t* ticks{};
    std::uint32_t* step30{};
    std::uint32_t* fps{};
    float* exact{};
    float* smooth{};
};
inline RateMirror& rate_mirror() noexcept { static RateMirror mirror; return mirror; }
} // namespace detail
inline void bind_rate_mirror(std::uint32_t* ticks,std::uint32_t* step30,std::uint32_t* fps,float* exact,float* smooth) noexcept {
    auto& mirror=detail::rate_mirror();
    if(ticks && step30 && fps && exact && smooth)mirror={ticks,step30,fps,exact,smooth};
    else mirror={};
}
inline bool rate_mirror_bound() noexcept { return detail::rate_mirror().ticks!=nullptr; }
} // namespace kon
namespace kon {
class NativeLogicRate {
public:
    static constexpr unsigned kOriginal=30;
    static constexpr double kTickUs=1001000.0/60.0;
    static bool supported(unsigned fps){return fps>=30 && fps<=240;}
    // Takes effect at the next logic frame; safe at any moment.
    void set_target(unsigned fps){
        if(!supported(fps) || fps==target_)return;
        // Discard any old catch-up deadline, not the time already spent in
        // this frame. The first deadline at the new rate uses its real start.
        target_=fps;due_=last_start_;
        realign_=original() && have_last_;
    }
    unsigned target()const{return target_;}
    bool original()const{return target_==kOriginal;}
    bool needs_initial_vblank()const{return original() && (!have_last_ || realign_);}
    void align_original(std::uint64_t deadline){
        if(realign_ && !fixed_step_)advance(double(deadline)-last_start_);
        else original_frame();
        due_=last_start_=double(deadline);have_last_=true;realign_=false;
    }
    // Diagnostics (RAM snapshots, traces): every frame is exactly one period of
    // game time regardless of how long it really took.
    void set_fixed_step(bool fixed){fixed_step_=fixed;}
    // Diagnostics (--speed-audit): frames alternate 0.6 and 1.4 periods (same
    // average rate), so values advanced per frame instead of by game time
    // stand out.
    void set_jitter(bool jitter){jitter_=jitter;}
    // Original mode: the game's own vblank wait, published constants.
    // Whole 60 Hz ticks and 30 FPS steps published so far (diagnostics).
    std::uint64_t published_ticks=0,published_steps30=0;
    // The same game time with its fractions (on-screen speed).
    double published_exact=0.0;
    void original_frame(){published_ticks+=2;published_exact+=2.0;published_steps30+=1;publish(2u,2.0,1u,30u);acc60_=acc30_=0.0;have_last_=realign_=false;}
    // PC modes: called when a logic frame ends at `now` (us).  Returns when the
    // next frame starts.  Frames are due on a fixed timeline (one period
    // apart): after an occasional slow frame the next ones start at once until
    // the timeline is met again, so the average rate reaches the target; more
    // than two periods behind, the timeline restarts from now.  The step
    // published is the real game time between the two frame starts.
    std::uint64_t pace(std::uint64_t now){
        // PC rates are exact (165 FPS is 165 frames per real second); game time
        // still counts PSP ticks of 1001000/60 us from the real elapsed time.
        double period=original()?2.0*kTickUs:1000000.0/double(target_),shift=0.0;
        // In step with the screen, when its refresh matches the target rate.
        const auto& display=platform::DisplayPhase::instance();
        const double locked=original() || fixed_step_ || jitter_?0.0:platform::DisplayPhase::locked_period(period,display.period_us.load(std::memory_order_relaxed));
        if(locked>0.0){period=locked;shift=platform::DisplayPhase::step(display.error_us.load(std::memory_order_relaxed));}
        if(jitter_)period*=(flip_=!flip_)?0.6:1.4;
        double start=double(now),elapsed=period;
        if(have_last_){
            due_+=period+shift;
            // Locked: whole refreshes are skipped, keeping the alignment.
            if(const double late=double(now)-due_;late>2.0*period)due_=locked>0.0?due_+std::floor(late/period)*period:double(now);
            start=std::max(double(now),due_);elapsed=fixed_step_?period:start-last_start_;
        }else due_=start;
        last_start_=start;have_last_=true;realign_=false;
        advance(elapsed);
        return static_cast<std::uint64_t>(std::ceil(start));
    }
private:
    void advance(double elapsed){
        // Keep elapsed time even below 15 FPS. Bound long discontinuities
        // separately. Do not divide by zero on identical clock readings.
        const double ticks=std::clamp(elapsed,1.0,250000.0)/kTickUs;
        acc60_+=ticks;const auto whole=std::floor(acc60_+1e-9);acc60_-=whole;
        acc30_+=ticks*0.5;const auto step30=std::floor(acc30_+1e-9);acc30_-=step30;
        published_exact+=ticks;published_ticks+=std::uint64_t(whole);published_steps30+=std::uint64_t(step30);
        publish(static_cast<std::uint32_t>(whole),ticks,static_cast<std::uint32_t>(step30),
                static_cast<std::uint32_t>(std::clamp(std::lround(60.0/ticks),1l,long(target_))));
    }
    static void publish(std::uint32_t ticks,double exact,std::uint32_t step30,std::uint32_t fps){
        kon_logic_frame_ticks=ticks;kon_logic_frame_ticks_f=static_cast<float>(exact);kon_logic_step30=step30;kon_logic_fps=fps;
        kon_logic_smooth_factor=static_cast<float>(1.0-std::pow(0.5,exact*0.5));
        if(auto& mirror=detail::rate_mirror();mirror.ticks){
            *mirror.ticks=ticks;*mirror.exact=kon_logic_frame_ticks_f;*mirror.step30=step30;
            *mirror.fps=fps;*mirror.smooth=kon_logic_smooth_factor;
        }
    }
    unsigned target_=kOriginal;double last_start_=0.0,due_=0.0;bool have_last_=false,realign_=false,fixed_step_=false,jitter_=false,flip_=false;double acc60_=0.0,acc30_=0.0;
};

// Evaluate windows of delivered frames, not individual shader compilation
// stalls. Never persist a temporary scale. A failed recovery backs off to
// avoid repeatedly reallocating GPU planes during a song.
class AdaptiveScale {
    unsigned limit_=1, current_=1, frames_=0, slow_=0, fast_=0, recovery_=20, target_=0;
    std::uint64_t start_=0;
public:
    void reset(unsigned limit){
        limit_=current_=std::clamp(limit,1u,4u);
        target_=frames_=slow_=fast_=0;start_=0;recovery_=20;
    }
    unsigned sample(std::uint64_t now,unsigned target,bool allow_recover=true){
        if(limit_==1)return 0;
        // A partial window from a different target is neither a missed
        // deadline nor evidence that a previous downshift can be undone.
        if(!target || target!=target_ || now<start_ || now-start_>2000000){
            target_=target;frames_=slow_=fast_=0;start_=now;return 0;
        }
        ++frames_;
        // In sustained 3D scenes react after two slow half-seconds. Require
        // two separate windows so a single long frame cannot lower quality.
        if(now-start_<(allow_recover?1000000u:500000u))return 0;
        const double fraction=frames_*1000000.0/(double(now-start_)*target);
        frames_=0;start_=now;
        slow_=fraction<(allow_recover?0.88:0.93)?slow_+1:0;
        fast_=allow_recover && fraction>=0.98?fast_+1:0;
        if(slow_>=2 && current_>1){
            slow_=fast_=0;return --current_;
        }
        if(allow_recover && fast_>=recovery_ && current_<limit_){
            fast_=0;recovery_=std::min(300u,recovery_*2);return ++current_;
        }
        return 0;
    }
};
}

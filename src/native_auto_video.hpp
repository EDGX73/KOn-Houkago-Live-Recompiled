#pragma once
// Automatic video quality (docs/AUTOAJUSTE.md): the screen's refresh rate at
// the highest internal resolution this device keeps without stutter. Pure
// logic; boot_probe.cpp feeds it finished frames and applies its choices.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <utility>
namespace kon {
struct AutoVideoChoice {
    unsigned fps=60,scale=1;
    bool operator==(const AutoVideoChoice&)const=default;
};
// Learned in earlier sessions (auto_fps, auto_scale, auto_hz, auto_tries).
struct AutoVideoMemory {unsigned fps=0,scale=0,hz=0,tries=0;};

class AutoVideo {
public:
    static constexpr unsigned kTries=2;             // later starts that check again a lowered choice
    static constexpr std::uint64_t kWindowUs=1000000,kSettleUs=3000000,kStallUs=250000;
    static constexpr unsigned kWindows=10,kSlowWindows=6; // 6 slow seconds of the last 10
    static constexpr unsigned kHeldWindows=90;      // smooth 3D seconds that confirm a retried choice
    // Smallest scale whose 272-line steps cover 95 % of the screen, up to 4x.
    static unsigned covering_scale(unsigned height){
        for(unsigned scale=1;scale<4;++scale)if(std::uint64_t(scale)*272u*20u>=std::uint64_t(height)*19u)return scale;
        return 4u;
    }
    // Quality first drops at the full rate; then half the rate starts again
    // from the top. At 30 FPS and 1x there is nothing left to give up.
    static bool lower(AutoVideoChoice& choice,unsigned hz,unsigned top,bool scale_helps=true){
        if(choice.scale>1 && scale_helps){--choice.scale;return true;}
        const unsigned half=std::max(30u,(std::max(choice.fps,30u)+1u)/2u);
        if(half<choice.fps && (choice.fps>=hz*9u/10u || choice.scale==1 || !scale_helps)){choice={half,top};return true;}
        if(choice.scale>1){--choice.scale;return true;}
        return false;
    }
    void start(unsigned hz,unsigned height,AutoVideoMemory memory={}){
        hz_=std::clamp(hz,30u,240u);top_=covering_scale(height);capped_=false;held_=0;learned_changed_=false;
        choice_={hz_,top_};learned_={};learned_.hz=hz_;retrying_=false;
        if(memory.hz==hz_ && memory.fps>=30 && memory.scale>=1){
            const AutoVideoChoice known{std::min(memory.fps,hz_),std::clamp(memory.scale,1u,top_)};
            learned_={known.fps,known.scale,hz_,memory.tries};
            // A background task or a hot device may have caused the drop: the
            // next starts try the previous step again before believing it.
            if(!(known==choice_)){
                if(memory.tries<kTries){choice_=higher(known);retrying_=true;}
                else choice_=known;
            }
        }
        restart();
    }
    AutoVideoChoice choice()const{return choice_;}
    AutoVideoMemory learned()const{return learned_;}
    // What to save changed since the last call.
    bool take_learned(){return std::exchange(learned_changed_,false);}
    // The last slow second, for the log.
    double measured_rate()const{return measured_rate_;}
    double measured_late()const{return measured_late_;}
    bool learned_pending()const{return learned_changed_;}
    unsigned hz()const{return hz_;}
    unsigned top()const{return top_;}
    // The system holds the panel at a lower rate (battery saver, a 60 Hz
    // limit): follow it for this session only.
    bool panel(double period_us,std::uint64_t now){
        if(capped_ || period_us<=0.0)return false;
        const auto actual=unsigned(std::lround(1000000.0/period_us));
        if(actual<30u || actual*10u>=choice_.fps*9u){panel_since_=0;return false;}
        if(!panel_since_){panel_since_=std::max<std::uint64_t>(now,1);return false;}
        if(now-panel_since_<kSettleUs)return false;
        capped_=true;hz_=actual;choice_={actual,top_};restart();return true;
    }
    // One finished frame: its start-to-end work, the time it ended and
    // whether the scene is 3D (only those prove that a retried choice holds).
    // True when the choice changed.
    bool frame(std::uint64_t now,std::uint64_t work_us,bool heavy=true){
        if(!window_start_){window_start_=now;last_=now;if(!settled_)settled_=now+kSettleUs;return false;}
        const bool stalled=now<last_ || now-last_>kStallUs; // loading, pause, window switch
        last_=now;
        if(stalled || now<settled_){window_start_=now;frames_=late_=0;if(stalled)windows_.clear();return false;}
        ++frames_;
        if(double(work_us)>1150000.0/choice_.fps)++late_;
        const auto passed=now-window_start_;
        if(passed<kWindowUs)return false;
        const double rate=double(frames_)*1000000.0/(double(passed)*choice_.fps);
        const double late=double(late_)/frames_;const bool slow=rate<0.97 || late>0.06;
        if(slow){measured_rate_=rate;measured_late_=late;}
        window_start_=now;frames_=late_=0;
        if(retrying_ && heavy && !slow && ++held_>=kHeldWindows){
            learned_={choice_.fps,choice_.scale,hz_,0};retrying_=false;learned_changed_=true;
        }
        windows_.push_back({slow,std::min(rate,1.0)});
        if(windows_.size()>kWindows)windows_.pop_front();
        unsigned slow_count=0;double sum=0.0;
        for(const auto& w:windows_)if(w.slow){++slow_count;sum+=w.rate;}
        if(slow_count<kSlowWindows)return false;
        // If the previous resolution step did not help, resolution is not the
        // limit: do not give up all the quality for nothing.
        const double average=sum/slow_count;
        const bool helps=!(last_was_scale_ && average<0.97 && average<last_average_+0.03);
        const auto before=choice_;
        if(!lower(choice_,hz_,top_,helps)){windows_.clear();return false;}
        last_was_scale_=choice_.fps==before.fps;last_average_=average;
        if(!capped_){
            learned_changed_=true;
            learned_={choice_.fps,choice_.scale,hz_,learned_.tries};
            if(retrying_){++learned_.tries;retrying_=false;}
        }
        const bool scale_only=last_was_scale_;restart();last_was_scale_=scale_only;last_average_=average;
        return true;
    }
private:
    AutoVideoChoice higher(AutoVideoChoice from)const{
        AutoVideoChoice at{hz_,top_},previous=at;
        while(!(at==from)){previous=at;if(!lower(at,hz_,top_))return from;}
        return previous;
    }
    void restart(){window_start_=settled_=last_=panel_since_=0;frames_=late_=0;windows_.clear();last_was_scale_=false;last_average_=0.0;}
    struct Window {bool slow;double rate;};
    AutoVideoChoice choice_{};AutoVideoMemory learned_{};
    unsigned hz_=60,top_=1,frames_=0,late_=0,held_=0;
    std::uint64_t window_start_=0,settled_=0,last_=0,panel_since_=0;
    bool capped_=false,retrying_=false,last_was_scale_=false,learned_changed_=false;
    double last_average_=0.0,measured_rate_=1.0,measured_late_=0.0;
    std::deque<Window> windows_;
};
}

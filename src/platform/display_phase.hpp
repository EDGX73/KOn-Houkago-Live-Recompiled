#pragma once
// Keeps the frame timeline in step with the screen. A 120 FPS timeline and a
// "120 Hz" panel differ by about 0.1 %, so every few seconds a frame missed
// its refresh, and while both were almost aligned any small delay did. The
// presenter measures where in the refresh cycle its frames arrive; the frame
// pacer moves its timeline by microseconds to leave them most of a period of
// margin. Game time still advances by the real time between frames, so music,
// animation and judgement keep their speed. Without the Android 13 vsync
// callback nothing is published and the timeline runs on its own.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#ifdef __ANDROID__
#include <android/looper.h>
#include <chrono>
#include <cstdlib>
#include <dlfcn.h>
#include <mutex>
#include <thread>
#endif
namespace kon::platform {
struct DisplayPhase {
    std::atomic<double> period_us{0.0}; // refresh period, 0 = unknown
    std::atomic<double> error_us{0.0};  // shift that would put frames where they should arrive
    static DisplayPhase& instance(){static DisplayPhase phase;return phase;}
    // Frame period in whole refreshes when `nominal` matches them, else 0.
    // "120 Hz" panels are up to 2 % off (the AYN Thor's runs at 118.1).
    static double locked_period(double nominal,double refresh){
        if(refresh<=0.0 || nominal<=0.0)return 0.0;
        const double locked=refresh*std::max(1.0,std::round(nominal/refresh));
        return std::abs(locked/nominal-1.0)<0.025?locked:0.0;
    }
    // Timeline correction for one frame: slow enough to be invisible.
    static double step(double error){return std::clamp(error*0.01,-40.0,40.0);}
    // `time` against the nearest wanted arrival, in (-refresh/2, refresh/2].
    static double wrap(double difference,double refresh){return difference-refresh*std::round(difference/refresh);}
};
// Frames posted but not shown yet, from post times alone: the compositor takes
// one per deadline. In step with the screen an extra queued frame would stay
// for ever as added lag, so a lasting one is reported and the timeline slides
// back one refresh, over a couple of seconds, until it is gone.
class PostBacklog {
public:
    void posted(double time,double deadline,double period){
        // The grid is predicted again every sample: count from post to post.
        const double passed=last_>0.0?std::floor((time-deadline)/period)-std::floor((last_-deadline)/period):1000.0;
        last_=time;
        depth_=std::max(0.0,depth_-passed)+1.0;
        lowest_=std::min(lowest_,depth_);
        if(depth_<2.0)lasting_=false;
        if(++count_>=30u){lasting_=lowest_>=2.0;lowest_=depth_;count_=0;}
    }
    bool lasting()const{return lasting_;}
    double depth()const{return depth_;}
    void reset(){*this=PostBacklog{};}
private:
    double last_=0.0,depth_=0.0,lowest_=1000.0;unsigned count_=0;bool lasting_=false;
};
// Real refresh period from the times the compositor gives its frames. Some
// systems announce the nominal one: the AYN Thor says 8.333 ms and shows a
// frame every 8.467 ms, which dropped more than one frame per second.
class RefreshMeter {
public:
    double sample(double shown,double announced){
        if(std::abs(announced/nominal_-1.0)>0.05){nominal_=announced;elapsed_=refreshes_=0.0;last_=0.0;}
        const double passed=shown-last_,count=std::round(passed/period());
        if(last_>0.0 && passed>0.0 && passed<400000.0){elapsed_=elapsed_*0.98+passed;refreshes_=refreshes_*0.98+count;}
        last_=shown;return period();
    }
    double period()const{
        const double measured=refreshes_>100.0?elapsed_/refreshes_:nominal_;
        return std::abs(measured/nominal_-1.0)<0.025?measured:nominal_;
    }
private:
    double nominal_=1.0,elapsed_=0.0,refreshes_=0.0,last_=0.0;
};
#ifdef __ANDROID__
// Refresh period and buffer deadlines as the compositor predicts them.
class VsyncSampler {
public:
    ~VsyncSampler(){stop();}
    void start(){
        if(thread_.joinable() || std::getenv("KON_NO_DISPLAY_PHASE"))return;
        auto* library=dlopen("libandroid.so",RTLD_NOW);if(!library)return;
        const auto load=[&](auto& function,const char* name){function=reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(library,name));return function!=nullptr;};
        if(!load(choreographer_,"AChoreographer_getInstance") || !load(post_,"AChoreographer_postVsyncCallback") ||
           !load(length_,"AChoreographerFrameCallbackData_getFrameTimelinesLength") ||
           !load(deadline_,"AChoreographerFrameCallbackData_getFrameTimelineDeadlineNanos") ||
           !load(shown_,"AChoreographerFrameCallbackData_getFrameTimelineExpectedPresentationTimeNanos"))return;
        stop_=false;
        thread_=std::thread([this]{
            ALooper_prepare(0);auto* choreographer=choreographer_();if(!choreographer)return;
            while(!stop_){
                sampled_=false;post_(choreographer,&VsyncSampler::callback,this);
                for(unsigned n=0;n<10 && !sampled_ && !stop_;++n)ALooper_pollOnce(100,nullptr,nullptr,nullptr);
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            // A callback still queued dies with this thread's looper.
        });
    }
    void stop(){stop_=true;if(thread_.joinable())thread_.join();std::lock_guard lock(mutex_);period_us_=deadline_us_=cosine_=sine_=0.0;backlog_.reset();DisplayPhase::instance().period_us=0.0;DisplayPhase::instance().error_us=0.0;}
    // Presenter: a frame was ready at `ready`, before any wait for a window
    // buffer (that wait follows the screen and would hide the real phase).
    void arrived(std::chrono::steady_clock::time_point ready,bool copied){
        double deadline,period;{std::lock_guard lock(mutex_);deadline=deadline_us_;period=period_us_;}
        auto& phase=DisplayPhase::instance();
        const double now=std::chrono::duration<double,std::micro>(ready.time_since_epoch()).count();
        if(period<=0.0 || now-deadline>1000000.0){phase.period_us=0.0;phase.error_us=0.0;cosine_=sine_=0.0;backlog_.reset();return;}
        // Wanted: almost a period before the deadline, as copying it to the
        // window takes part of that; drawn by the GPU it is handed over at
        // once and needs room on the early side too, or any jitter puts two
        // frames in one refresh and none in the next. Late frames have that margin; early ones
        // just wait their turn. The average is taken around the cycle.
        const double angle=DisplayPhase::wrap(deadline-(copied?0.95:0.75)*period-now,period)*kTurn/period;
        cosine_+=(std::cos(angle)-cosine_)/32.0;sine_+=(std::sin(angle)-sine_)/32.0;
        phase.error_us=backlog_.lasting()?period:std::atan2(sine_,cosine_)*period/kTurn;phase.period_us=period;
    }
    // Presenter: the frame was handed to the compositor just now.
    void posted(){
        double deadline,period;{std::lock_guard lock(mutex_);deadline=deadline_us_;period=period_us_;}
        if(period>0.0)backlog_.posted(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now().time_since_epoch()).count(),deadline,period);
    }
    const PostBacklog& backlog()const{return backlog_;}
private:
    static constexpr double kTurn=6.283185307179586;
    static void callback(const void* data,void* self_){
        auto& self=*static_cast<VsyncSampler*>(self_);self.sampled_=true;
        if(self.length_(data)<2)return;
        const double shown=self.shown_(data,0)/1000.0,period=self.shown_(data,1)/1000.0-shown;
        if(period<2000.0 || period>50000.0)return;
        // The announced deadline includes time an app may not need: buffers
        // arriving up to one refresh before the frame is shown still make it
        // (measured: 8.4 ms at 120 Hz, 5 ms after the announced deadline).
        const double first=std::max(self.deadline_(data,0)/1000.0,shown-period);
        std::lock_guard lock(self.mutex_);self.deadline_us_=first;self.period_us_=self.meter_.sample(shown,period);
    }
    std::thread thread_;std::atomic<bool> stop_{false};bool sampled_=false;
    std::mutex mutex_;double deadline_us_=0.0,period_us_=0.0;RefreshMeter meter_; // sampler thread only
    double cosine_=0.0,sine_=0.0;PostBacklog backlog_; // presenter thread only
    void*(*choreographer_)()=nullptr;void(*post_)(void*,void(*)(const void*,void*),void*)=nullptr;
    std::size_t(*length_)(const void*)=nullptr;std::int64_t(*deadline_)(const void*,std::size_t)=nullptr,(*shown_)(const void*,std::size_t)=nullptr;
};
#endif
}

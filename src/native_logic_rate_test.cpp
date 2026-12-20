#include "native_logic_rate.hpp"
#include <cstdio>
#include <cstdlib>
#include <cmath>

extern "C" {
std::uint32_t kon_logic_frame_ticks=2,kon_logic_step30=1,kon_logic_fps=30;
float kon_logic_frame_ticks_f=2.0f,kon_logic_smooth_factor=0.5f;
}
namespace {
void check(bool ok,const char* what){if(!ok){std::fprintf(stderr,"FAIL: %s\n",what);std::exit(1);}}
struct Totals{std::uint64_t ticks=0,steps=0;double exact=0;};
// Runs logic frames that each take `work` us and returns what they published
// and the time reached.
std::uint64_t run(kon::NativeLogicRate& rate,std::uint64_t now,std::uint64_t until,double work,Totals& totals){
    while(now<until){
        now=rate.pace(now);totals.ticks+=kon_logic_frame_ticks;totals.steps+=kon_logic_step30;totals.exact+=kon_logic_frame_ticks_f;
        now+=static_cast<std::uint64_t>(work);
    }
    return now;
}
}
int main(){
    {
        kon::NativeLogicRate rate;
        rate.set_target(165);
        auto start=rate.pace(1'000'000);
        double total=kon_logic_frame_ticks_f;
        const auto elapsed=[&](std::uint64_t next){
            check(std::abs(kon_logic_frame_ticks_f*rate.kTickUs-double(next-start))<1.1,
                  "Changing FPS published time not covered by the frame");
            start=next;
            total+=kon_logic_frame_ticks_f;
            check(rate.published_ticks==std::uint64_t(total) && rate.published_steps30==std::uint64_t(total/2),
                  "Changing FPS lost the fractional part of a game timer");
        };
        rate.set_target(60);
        elapsed(rate.pace(start+5000));
        rate.set_target(120);
        elapsed(rate.pace(start+70'000));
        check(kon_logic_step30>=2,"A late transition must advance the game's timers");
        rate.set_target(30);
        check(rate.needs_initial_vblank(),"Switching back to 30 FPS must align to vblank");
        rate.align_original(start+24'000);elapsed(start+24'000);
        check(!rate.needs_initial_vblank(),"Original mode should only realign once");
        elapsed(rate.pace(start+5000));
        rate.set_target(165);elapsed(rate.pace(start+8000));
        rate.set_target(30);rate.align_original(start+44'000);elapsed(start+44'000);
    }
    {
        for(bool recover:{false,true}){
            kon::AdaptiveScale scale;scale.reset(2);
            std::uint64_t now=100;
            const unsigned steps=recover?20:10;
            scale.sample(now,30,recover);
            // One slow window and most of another one at the previous target.
            for(unsigned i=0;i<steps*2-1;++i)
                check(!scale.sample(now+=50'000,30,recover),"Unexpected scale change before retarget");
            check(!scale.sample(now+=50'000,60,recover),"Mixed FPS targets caused a false downshift");
            for(unsigned i=1;i<=steps*2;++i)
                check(scale.sample(now+=50'000,60,recover)==(i==steps*2?1u:0u),
                      "Expected two complete slow windows after retarget");
        }
    }
    for(unsigned target:{30u,60u,120u,165u}){
        kon::NativeLogicRate slow;
        slow.set_target(target);
        std::uint64_t t=10'000;
        slow.pace(t);
        const auto initial=slow.published_ticks;
        for(unsigned i=0;i<600;++i){
            t+=i%2?40'000:100'000;
            check(slow.pace(t)==t,"Do not wait a second time on a late frame");
            check(kon_logic_fps>0 && std::isfinite(kon_logic_frame_ticks_f),"Finite late frame");
        }
        check(std::abs(double(slow.published_ticks-initial)*slow.kTickUs-42'000'000.0)<slow.kTickUs,
              "Maintain wall time below 15 FPS even in original mode");
        slow.pace(t+20'000'000);
        check(kon_logic_frame_ticks_f<=15.0f,"Long interruption must not jump a whole scene");
    }
    {
        kon::AdaptiveScale scale;scale.reset(3);
        std::uint64_t now=100;scale.sample(now,60);
        for(unsigned i=1;i<=90;++i){
            const auto next=scale.sample(now+=33'334,60);
            check(next==(i==60?2u:0u),"Downshift after sustained pressure only");
        }
        for(unsigned i=1;i<=1200;++i)
            check(scale.sample(now+=16'667,60)==(i==1200?3u:0u),"Slow recovery");
        // Mid-song suppression: when allow_recover=false, keep lowered scale steady without upshift spikes.
        scale.reset(2);now=100;scale.sample(now,60);
        for(unsigned i=1;i<=60;++i)scale.sample(now+=33'334,60);
        for(unsigned i=1;i<=1800;++i)
            check(scale.sample(now+=16'667,60,false)==0u,"Must not upshift mid-song while allow_recover is false");
        unsigned recovered=0;
        for(unsigned i=1;i<=1200;++i)recovered=std::max(recovered,scale.sample(now+=16'667,60,true));
        check(recovered==2u,"Must recover once allow_recover returns true");
        scale.reset(2);now=100;scale.sample(now,60,false);
        for(unsigned i=1;i<=54;++i)
            check(scale.sample(now+=18'519,60,false)==(i==54?1u:0u),"54 FPS in 3D must downshift after one second");
        scale.reset(2);now=100;scale.sample(now,60,false);
        check(!scale.sample(now+=520'000,60,false),"A single stall should not downshift");
        for(unsigned i=1;i<=90;++i)
            check(!scale.sample(now+=16'667,60,false),"Normal frames after a stall must keep the original scale");
        scale.reset(1);
        for(int i=0;i<200;++i)check(scale.sample(now+=60'000,60)==0,"Respect 1x floor");
    }
    kon::NativeLogicRate rate;
    rate.original_frame();
    check(kon_logic_frame_ticks==2 && kon_logic_step30==1 && kon_logic_fps==30 && kon_logic_smooth_factor==0.5f,"30 FPS mode must publish the original constants");
    // Android mirror: the module's own kon_logic_* copies must receive exactly
    // what the runtime publishes (otherwise the patched corpus stays at 30).
    std::uint32_t mirror_ticks=0,mirror_step=0,mirror_fps=0;float mirror_exact=0,mirror_smooth=0;
    kon::NativeLogicRate mirrored;
    kon::bind_rate_mirror(&mirror_ticks,&mirror_step,&mirror_fps,&mirror_exact,&mirror_smooth);
    mirrored.original_frame();
    check(kon::rate_mirror_bound() && mirror_ticks==2 && mirror_step==1 && mirror_fps==30 && mirror_exact==2.0f && mirror_smooth==0.5f,"Rate mirror did not receive the published constants");
    {
        // In step with the screen: whole refreshes, a bounded shift, real
        // elapsed time as the step, and no effect on rates that do not match.
        using Phase=kon::platform::DisplayPhase;auto& phase=Phase::instance();
        check(Phase::locked_period(1e6/120,8323.5)==8323.5 && Phase::locked_period(1e6/60,8323.5)==16647.0 && Phase::locked_period(1e6/90,8323.5)==0.0 && Phase::locked_period(1e6/120,16647.0)==0.0 && Phase::locked_period(1e6/120,0.0)==0.0,"Refresh matching");
        check(Phase::step(1e9)==40.0 && Phase::step(-100.0)==-1.0 && Phase::wrap(8000.0,8323.5)==-323.5,"Phase correction bounds");
        {kon::platform::RefreshMeter meter;double shown=1e6,period=0.0;
         for(unsigned n=0;n<200;++n){shown+=12*8467.0;period=meter.sample(shown+(n%3)*300.0,8333.3);}
         check(std::abs(period-8467.0)<6.0 && Phase::locked_period(1e6/120,period)==period,"A 118 Hz panel announced as 120");
         for(unsigned n=0;n<3;++n){shown+=100000.0;period=meter.sample(shown,16666.7);}
         check(period==16666.7,"A new refresh rate starts again");}
        kon::NativeLogicRate locked;locked.set_target(120);phase.period_us=8323.5;phase.error_us=0.0;
        auto t=locked.pace(30'000'000);const auto first=t;for(unsigned n=0;n<1200;++n)t=locked.pace(t+3000);
        check(t-first>=1200u*8323.5-2 && t-first<=1200u*8323.5+2,"Frames do not follow the refresh");
        t=locked.pace(t+50'000);const auto late=t;t=locked.pace(t+1000);t=locked.pace(t+1000);t=locked.pace(t+1000);
        check(t>late && std::abs(std::remainder(double(t-first),8323.5))<3.0,"A long frame lost the alignment");
        phase.error_us=-500.0;const auto before=t;t=locked.pace(t+1000);check(t-before>=8318 && t-before<=8320,"Phase shift");
        phase.period_us=0.0;phase.error_us=0.0;
        // One frame per refresh leaves no backlog whatever its jitter; an
        // extra one lasts until the posts slide past a deadline.
        kon::platform::PostBacklog backlog;double post=1'000'000.0;
        for(unsigned n=0;n<300;++n)backlog.posted(post+=n%2?9000.0:7647.0,999'000.0,8323.5);
        check(!backlog.lasting() && backlog.depth()<3.0,"Jitter reported as backlog");
        backlog.reset();post=1'004'000.0;for(unsigned n=0;n<10;++n)backlog.posted(post+=8323.5,1'000'000.0,8323.5);
        backlog.posted(post+100.0,1'000'000.0,8323.5);for(unsigned n=0;n<130;++n)backlog.posted(post+=8323.5,1'000'000.0,8323.5);
        check(backlog.lasting() && backlog.depth()==2.0,"Lasting extra frame not noticed");
        for(unsigned n=0;n<420;++n)backlog.posted(post+=8343.5,1'000'000.0,8323.5);
        check(!backlog.lasting() && backlog.depth()==1.0,"Sliding one refresh did not drain the extra frame");
    }
    mirrored.set_target(60);mirrored.pace(20'000'000);
    check(mirror_ticks==kon_logic_frame_ticks && mirror_step==kon_logic_step30 && mirror_fps==kon_logic_fps && mirror_exact==kon_logic_frame_ticks_f && mirror_smooth==kon_logic_smooth_factor,"Rate mirror diverged from the runtime globals");
    kon::bind_rate_mirror(&mirror_ticks,&mirror_step,&mirror_fps,nullptr,&mirror_smooth);
    check(!kon::rate_mirror_bound(),"Partially exported module retained a rate mirror");
    mirror_ticks=123;
    mirrored.original_frame();
    check(mirror_ticks==123,"Incomplete mirror retained a pointer to a previous session");
    kon::bind_rate_mirror(nullptr,nullptr,nullptr,nullptr,nullptr);
    check(!kon::rate_mirror_bound(),"Rate mirror could not be unbound");
    std::uint64_t now=5'000'000;
    for(const unsigned fps:{60u,120u,144u,165u}){
        // Fast frames: paced at the target rate; 4 s of game time whatever the rate.
        rate.set_target(fps);Totals fast;const auto begin=now;now=run(rate,now,now+4'004'000,1000.0,fast);
        const double seconds=double(now-begin)/1001000.0;
        check(std::fabs(fast.exact/60.0-seconds)<0.02,"Game time must follow real time at any rate");
        check(kon_logic_fps==fps && std::fabs(kon_logic_frame_ticks_f-float(1000000.0/fps/kon::NativeLogicRate::kTickUs))<1e-4,"Paced frames publish one exact period");
        // Halves the remaining distance every 2 ticks of game time, at any rate.
        check(std::fabs(std::pow(1.0-kon_logic_smooth_factor,2.0/kon_logic_frame_ticks_f)-0.5)<1e-4,"Smoothing must be frame-rate independent");
        check(fast.ticks+1>=std::uint64_t(fast.exact) && fast.ticks<=std::uint64_t(fast.exact)+1 && std::fabs(double(fast.steps)-fast.exact/2.0)<=1.0,"Whole ticks and 30 FPS steps accumulate exactly");
        // Slow frames (9 ms at 165 FPS): no waiting for another refresh, real duration.
        Totals slow;const auto slow_begin=now;now=run(rate,now,now+2'002'000,9000.0,slow);
        check(std::fabs(slow.exact/60.0-double(now-slow_begin)/1001000.0)<0.02,"Late frames carry their real duration");
    }
    rate.set_target(165);Totals late;now=rate.pace(now);now=rate.pace(now+9000);
    check(std::fabs(kon_logic_frame_ticks_f-9000.0f/1001000.0f*60.0f)<1e-3 && kon_logic_fps==111,"A 9 ms frame is 111 FPS of game time");
    {
        // Occasional slow frame at 120 FPS: the following fast frames start at
        // once until the fixed timeline is met, so the average rate holds.
        rate.set_target(120);Totals mixed;std::uint64_t t=now;const auto begin=t;unsigned frames=0;
        for(unsigned n=0;n<1200;++n){t=rate.pace(t);++frames;t+=(n%10==0)?12000:6000;mixed.exact+=kon_logic_frame_ticks_f;}
        const double fps=double(frames)*1000000.0/double(t-begin);
        check(fps>119.0 && fps<=120.5,"Fixed timeline: one 12 ms frame in ten keeps 120 FPS on average");
        check(std::fabs(mixed.exact/60.0-double(t-begin)/1001000.0)<0.02,"Catching up keeps game time equal to real time");
        // Far behind (a long stall): the timeline restarts instead of racing.
        const auto stalled=rate.pace(t+500'000);check(stalled==t+500'000,"A stall starts the next frame at once");
        const auto next=rate.pace(stalled+1000);check(next>=stalled+1000+7000,"After a stall pacing resumes from the new start");
        now=next;
    }
    rate.set_target(30);rate.original_frame();
    check(kon_logic_frame_ticks==2 && kon_logic_step30==1 && kon_logic_fps==30,"Returning to 30 FPS restores the original step");
    std::puts("PASS: 30 FPS constants, 60/120/144/165 FPS game time, overrun frames, smoothing and live switching");
}

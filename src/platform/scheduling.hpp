#pragma once
// Scheduling hints for the threads a frame waits for. On phones a thread that
// sleeps between frames is easily resumed on an efficiency core or at a low
// clock, where the same work takes several times longer. Android only: thread
// priority, the faster clusters and a performance hint session (API 33, loaded
// at run time). Every call is a hint, so failures are ignored; elsewhere no-op.
//
// Environment, read once per process (numbers outside the range are clamped,
// anything that is not a number keeps the default):
//   KON_NO_SCHED_HINTS          disables every hint
//   KON_BUILD_THREADS=1..8      draw helpers on any system; 0 (default) = automatic
//   KON_ADPF_TARGET_PCT=50..100 share of the period the work should fit in (85)
//   KON_ADPF_WORKERS=0|1        helpers take part in the hint session (1)
//   KON_SCHED_AFFINITY=0|1      keep frame threads on the fast CPUs (1)
//   KON_SCHED_NO_PRIME=0|1      leave out the fastest cluster if four fast CPUs remain (0)
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <string_view>
#include <system_error>
#include <thread>
#ifdef __ANDROID__
#include <cstdio>
#include <dlfcn.h>
#include <iostream>
#include <mutex>
#include <sched.h>
#include <string>
#include <sys/resource.h>
#include <unistd.h>
#include <utility>
#include <vector>
#endif
namespace kon::platform {
enum class FrameThread {Main,Worker};
namespace scheduling_detail {
inline int env_number(const char* name,int fallback,int low,int high){
    const char* value=std::getenv(name);if(!value)return fallback;
    std::string_view text=value;
    while(!text.empty() && (text.back()=='\r' || text.back()==' ' || text.back()=='\t'))text.remove_suffix(1); // CRLF settings files
    int number=0;const auto* end=text.data()+text.size();const auto parsed=std::from_chars(text.data(),end,number);
    return parsed.ec==std::errc{} && parsed.ptr==end?std::clamp(number,low,high):fallback;
}
inline unsigned build_threads(){static const auto count=unsigned(env_number("KON_BUILD_THREADS",0,0,8));return count;}
#ifdef __ANDROID__
inline bool enabled(){static const bool on=!std::getenv("KON_NO_SCHED_HINTS");return on;}
inline int adpf_target_pct(){static const int pct=env_number("KON_ADPF_TARGET_PCT",85,50,100);return pct;}
inline bool adpf_workers(){static const bool on=env_number("KON_ADPF_WORKERS",1,0,1)!=0;return on;}
inline bool affinity(){static const bool on=env_number("KON_SCHED_AFFINITY",1,0,1)!=0;return on;}
inline bool no_prime(){static const bool on=env_number("KON_SCHED_NO_PRIME",0,0,1)!=0;return on;}
// CPUs outside the slowest cluster, or none when that would leave too few.
inline const std::vector<unsigned>& fast_cpus(){
    static const std::vector<unsigned> cpus=[]{
        std::vector<std::pair<unsigned,long>> speeds;long slowest=0,fastest=0;
        for(unsigned n=0;n<CPU_SETSIZE;++n){
            const auto path="/sys/devices/system/cpu/cpu"+std::to_string(n)+"/cpufreq/cpuinfo_max_freq";
            auto* file=std::fopen(path.c_str(),"r");if(!file)break;
            long khz=0;const bool read=std::fscanf(file,"%ld",&khz)==1;std::fclose(file);
            if(!read || khz<=0)return std::vector<unsigned>{};
            speeds.emplace_back(n,khz);slowest=n?std::min(slowest,khz):khz;fastest=std::max(fastest,khz);
        }
        std::vector<unsigned> fast;for(const auto& [n,khz]:speeds)if(khz>slowest)fast.push_back(n);
        if(fast.size()<4)fast.clear();
        if(no_prime()){
            std::vector<unsigned> rest;for(const auto& [n,khz]:speeds)if(khz>slowest && khz<fastest)rest.push_back(n);
            if(rest.size()>=4)return rest;
        }
        return fast;
    }();
    return cpus;
}
#endif
}
// Helpers that prepare draws in parallel. On Android two workers gave the best
// pacing and power trade-off; KON_BUILD_THREADS=1..8 overrides it explicitly.
inline unsigned frame_helpers(){
    if(const auto count=scheduling_detail::build_threads())return count;
#ifdef __ANDROID__
    return 2u;
#else
    const unsigned all=std::thread::hardware_concurrency()<2u?2u:std::thread::hardware_concurrency()>16u?16u:std::thread::hardware_concurrency();
    return all-1u;
#endif
}
#ifdef __ANDROID__
namespace scheduling_detail {
class HintSession {
public:
    static HintSession& instance(){static HintSession session;return session;}
    void add(int tid){std::lock_guard lock(mutex_);threads_.push_back(tid);changed_=true;}
    void remove(int tid){std::lock_guard lock(mutex_);if(std::erase(threads_,tid))changed_=true;}
    void frame(std::int64_t work_ns,std::int64_t target_ns){
        if(work_ns<=0 || target_ns<=0)return;
        std::lock_guard lock(mutex_);
        if(changed_){
            changed_=false;if(session_)close_(session_);
            session_=!report_ || threads_.empty()?nullptr:create_(manager_,threads_.data(),threads_.size(),target_ns);target_=target_ns;
            // Settings in effect, once per session; also without one, so every log identifies its test.
            std::cout<<"performance_hint_session="<<(session_!=nullptr)<<" threads="<<threads_.size()<<" fast_cpus="<<fast_cpus().size()
                <<" helpers="<<frame_helpers()<<" adpf_pct="<<adpf_target_pct()<<" adpf_workers="<<adpf_workers()
                <<" affinity="<<affinity()<<" no_prime="<<no_prime()<<" cpus=";
            const char* separator="";for(const auto n:fast_cpus()){std::cout<<separator<<n;separator=",";}
            std::cout<<std::endl;
        }
        if(!session_)return;
        if(target_!=target_ns){update_(session_,target_ns);target_=target_ns;}
        report_(session_,work_ns);
    }
private:
    HintSession(){
        auto* library=dlopen("libandroid.so",RTLD_NOW|RTLD_NOLOAD);if(!library)return;
        const auto get=reinterpret_cast<void*(*)()>(dlsym(library,"APerformanceHint_getManager"));
        create_=reinterpret_cast<decltype(create_)>(dlsym(library,"APerformanceHint_createSession"));
        update_=reinterpret_cast<decltype(update_)>(dlsym(library,"APerformanceHint_updateTargetWorkDuration"));
        close_=reinterpret_cast<decltype(close_)>(dlsym(library,"APerformanceHint_closeSession"));
        const auto report=reinterpret_cast<decltype(report_)>(dlsym(library,"APerformanceHint_reportActualWorkDuration"));
        if(get && create_ && update_ && close_ && report && (manager_=get()))report_=report;
    }
    std::mutex mutex_;std::vector<std::int32_t> threads_;bool changed_=false;
    void *manager_=nullptr,*session_=nullptr;std::int64_t target_=0;
    void*(*create_)(void*,const std::int32_t*,std::size_t,std::int64_t)=nullptr;
    int(*update_)(void*,std::int64_t)=nullptr;int(*report_)(void*,std::int64_t)=nullptr;void(*close_)(void*)=nullptr;
};
}
#endif
// Lives as long as the thread takes part in producing frames.
class FrameThreadScope {
public:
    explicit FrameThreadScope([[maybe_unused]] FrameThread role){
#ifdef __ANDROID__
        using namespace scheduling_detail;
        if(!enabled())return;
        tid_=gettid();setpriority(PRIO_PROCESS,static_cast<id_t>(tid_),role==FrameThread::Main?-8:-4);
        if(const auto& cpus=fast_cpus();affinity() && !cpus.empty()){
            cpu_set_t set;CPU_ZERO(&set);for(const auto n:cpus)CPU_SET(n,&set);
            sched_setaffinity(tid_,sizeof set,&set);
        }
        if(role==FrameThread::Main || adpf_workers())HintSession::instance().add(tid_);
#endif
    }
    ~FrameThreadScope(){
#ifdef __ANDROID__
        if(tid_)scheduling_detail::HintSession::instance().remove(tid_);
#endif
    }
    FrameThreadScope(const FrameThreadScope&)=delete;FrameThreadScope& operator=(const FrameThreadScope&)=delete;
private:
    [[maybe_unused]] int tid_=0;
};
// Real work of the frame just finished against its period.
inline void report_frame([[maybe_unused]] std::uint64_t work_us,[[maybe_unused]] unsigned fps){
#ifdef __ANDROID__
    // Ask for the work to fit in part of the period: the rest absorbs heavier frames.
    using namespace scheduling_detail;
    if(fps && enabled())HintSession::instance().frame(std::int64_t(work_us)*1000,10000000ll*adpf_target_pct()/fps);
#endif
}
}

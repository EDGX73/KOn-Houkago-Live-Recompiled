#pragma once
// Scheduling hints for the threads a frame waits for. On phones a thread that
// sleeps between frames is easily resumed on an efficiency core or at a low
// clock, where the same work takes several times longer. Android only: thread
// priority, the faster clusters and a performance hint session (API 33, loaded
// at run time). Every call is a hint, so failures are ignored; elsewhere no-op.
#include <cstdint>
#include <thread>
#ifdef __ANDROID__
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <iostream>
#include <mutex>
#include <sched.h>
#include <string>
#include <sys/resource.h>
#include <unistd.h>
#include <vector>
#endif
namespace kon::platform {
enum class FrameThread {Main,Worker};
#ifdef __ANDROID__
namespace scheduling_detail {
inline bool enabled(){static const bool on=!std::getenv("KON_NO_SCHED_HINTS");return on;}
// CPUs outside the slowest cluster, or none when that would leave too few.
inline const std::vector<unsigned>& fast_cpus(){
    static const std::vector<unsigned> cpus=[]{
        std::vector<std::pair<unsigned,long>> speeds;long slowest=0;
        for(unsigned n=0;n<CPU_SETSIZE;++n){
            const auto path="/sys/devices/system/cpu/cpu"+std::to_string(n)+"/cpufreq/cpuinfo_max_freq";
            auto* file=std::fopen(path.c_str(),"r");if(!file)break;
            long khz=0;const bool read=std::fscanf(file,"%ld",&khz)==1;std::fclose(file);
            if(!read || khz<=0)return std::vector<unsigned>{};
            speeds.emplace_back(n,khz);slowest=n?std::min(slowest,khz):khz;
        }
        std::vector<unsigned> fast;for(const auto& [n,khz]:speeds)if(khz>slowest)fast.push_back(n);
        if(fast.size()<4)fast.clear();
        return fast;
    }();
    return cpus;
}
class HintSession {
public:
    static HintSession& instance(){static HintSession session;return session;}
    void add(int tid){std::lock_guard lock(mutex_);threads_.push_back(tid);changed_=true;}
    void remove(int tid){std::lock_guard lock(mutex_);std::erase(threads_,tid);changed_=true;}
    void frame(std::int64_t work_ns,std::int64_t target_ns){
        if(!report_ || work_ns<=0 || target_ns<=0)return;
        std::lock_guard lock(mutex_);
        if(changed_){
            changed_=false;if(session_)close_(session_);
            session_=threads_.empty()?nullptr:create_(manager_,threads_.data(),threads_.size(),target_ns);target_=target_ns;
            std::cout<<"performance_hint_session="<<(session_!=nullptr)<<" threads="<<threads_.size()<<" fast_cpus="<<fast_cpus().size()<<std::endl;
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
        if(const auto& cpus=fast_cpus();!cpus.empty()){
            cpu_set_t set;CPU_ZERO(&set);for(const auto n:cpus)CPU_SET(n,&set);
            sched_setaffinity(tid_,sizeof set,&set);
        }
        HintSession::instance().add(tid_);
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
// Helpers that prepare draws in parallel. On a phone one per fast core not
// already taken by the game and render threads; more of them only add wake-ups
// and the chance that a frame waits for one resumed late.
inline unsigned frame_helpers(){
    const unsigned all=std::thread::hardware_concurrency()<2u?2u:std::thread::hardware_concurrency()>16u?16u:std::thread::hardware_concurrency();
#ifdef __ANDROID__
    if(scheduling_detail::enabled())if(const auto fast=unsigned(scheduling_detail::fast_cpus().size()))return std::max(fast-2u,2u);
#endif
    return all-1u;
}
// Real work of the frame just finished against its period.
inline void report_frame([[maybe_unused]] std::uint64_t work_us,[[maybe_unused]] unsigned fps){
#ifdef __ANDROID__
    // Ask for the work to fit in 70 % of the period: the rest absorbs heavier frames.
    if(fps && scheduling_detail::enabled())scheduling_detail::HintSession::instance().frame(std::int64_t(work_us)*1000,700000000ll/fps);
#endif
}
}

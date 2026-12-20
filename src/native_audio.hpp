#pragma once
#include <cstdlib>
#include <iostream>
#include "platform/audio.hpp"
#include "native_audio_mixer.hpp"
#include "native_wait.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <string>
#include <vector>
#ifdef __ANDROID__
#include <cerrno>
#include <poll.h>
#include <pthread.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>
#endif
namespace kon {
// Pacing math shared by the audio worker and unit tests. `steps` counts
// 64-frame chunks already mixed since start, `cursor` is frames already mixed
// in the current host block and `remaining` is frames from the next mix
// position to the earliest channel-buffer completion (0 = none).
struct AudioCadence {
    static constexpr unsigned kAndroidQuantumFrames=256; // 5.8 ms at 44100 Hz
    struct Plan {unsigned chunks;std::uint64_t due_us,wake_frame;};
    static Plan plan(std::uint64_t steps,unsigned cursor,unsigned block,std::uint64_t remaining,std::uint64_t origin_frame,std::uint64_t start_us,std::uint64_t block_start_us,unsigned quantum_frames){
        const auto block_chunks=block/64u,cursor_chunks=cursor/64u;
        if(!block_chunks || !quantum_frames || quantum_frames%64u || cursor_chunks>=block_chunks)throw std::invalid_argument("Invalid audio cadence state");
        const auto quantum_chunks=std::uint64_t(quantum_frames/64u);
        // A fixed larger step is split at the next buffer completion so tokens
        // keep their exact 64-frame schedule and the 24 ms cushion never drops.
        auto limit=std::min(steps+quantum_chunks-steps%quantum_chunks,steps+std::uint64_t(block_chunks-cursor_chunks));
        if(remaining)limit=std::min(limit,steps+(remaining+63u)/64u);
        const auto count=static_cast<unsigned>(limit-steps);
        const auto last=steps+count-1u;
        const auto due=std::max(start_us+(last+1u)*64000000ull/44100u,
                                block_start_us+std::uint64_t(cursor_chunks+count-1u)*40000000ull/44100u);
        return {count,due,origin_frame+limit*64u};
    }
};
#ifdef __ANDROID__
// Eventfd-backed interruptible wait: the worker sleeps until its next mix
// deadline, while pause/resume/shutdown or a newly submitted buffer that moves
// the next completion earlier can wake it at once. Falls back to the platform
// timer if eventfd is unavailable.
class AudioWake {
public:
    AudioWake(){fd_=eventfd(0,EFD_NONBLOCK|EFD_CLOEXEC);}
    ~AudioWake(){if(fd_>=0)::close(fd_);}
    AudioWake(const AudioWake&)=delete;AudioWake& operator=(const AudioWake&)=delete;
    void notify()const{if(fd_>=0){const std::uint64_t one=1;[[maybe_unused]]const auto written=::write(fd_,&one,sizeof(one));}}
    // Returns true when notify() woke the wait before due_us.
    bool wait_until(std::uint64_t due_us){
        auto now=now_us();
        while(now<due_us){
            if(fd_<0){
                const auto step=due_us-now;
                if(step>60000000u){fallback_.wait_for(60000000u);now=now_us();continue;}
                fallback_.wait_for(step);return false;
            }
            const auto left=due_us-now;
            timespec timeout{static_cast<time_t>(left/1000000u),static_cast<long>((left%1000000u)*1000u)};
            pollfd p{fd_,POLLIN,0};
            const auto result=::ppoll(&p,1,&timeout,nullptr);
            if(result<0 && errno==EINTR){now=now_us();continue;}
            if(result<=0)return false;
            std::uint64_t drain=0;[[maybe_unused]]const auto got=::read(fd_,&drain,sizeof(drain));
            return true;
        }
        return false;
    }
    void wait_for(std::uint64_t microseconds){if(microseconds)wait_until(now_us()+microseconds);}
private:
    static std::uint64_t now_us(){return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
    int fd_=-1;
    NativeWait fallback_;
};
#endif
// One continuous host stream (platform/audio.hpp). The native mixer owns PCM, copies channels
// at 44100 Hz, and reports completed copy tokens independently of DAC playback.
// No guest memory or recompiled functions execute on the audio worker.
class NativeAudio {
public:
    static constexpr std::uint32_t busy=0x80260002u,invalid_channel=0x80260003u,not_reserved=0x80260008u;
    struct Output {std::uint32_t value,wait_token=0;};
    using Diagnostics=NativeAudioMixer::Diagnostics;
    // Silent test runs: the device and its sample clock run as usual, but only zeros are played.
    static bool& muted(){static bool value=false;return value;}
    // Host block size in frames (multiple of 64, 256..4096). Two blocks are
    // kept ahead of the device, so output latency is about two blocks:
    // config/settings.ini audio_block_ms or KON_AUDIO_BLOCK_FRAMES; set before
    // the first channel is reserved.
    static unsigned& block_frames(){static unsigned value=[]{const char* f=std::getenv("KON_AUDIO_BLOCK_FRAMES");return f?clamp_block(unsigned(std::strtoul(f,nullptr,10))):kDefaultBlockFrames;}();return value;}
    // 1024 frames: ~46 ms (was 2048, ~93 ms). Full songs at 165 FPS gave no
    // device underruns with 2048, 1024 or 512 frames on the Radeon 780M laptop.
    static constexpr unsigned kDefaultBlockFrames=1024;
    static unsigned clamp_block(unsigned frames){return std::clamp((frames+32u)/64u*64u,256u,4096u);}
    // Times the device had played everything sent (an audible dropout).
    std::uint64_t device_underruns()const{return underruns_.load(std::memory_order_relaxed);}
    // Estimated time, in std::chrono::steady_clock epoch microseconds (the
    // same clock as the worker's internal pacing), when the next queued channel
    // buffer will finish copying and release its completion token; 0 when no
    // channel has queued PCM. Lock-free and updated under the audio mutex; it
    // is a wake hint that can move earlier after a submit or later after pause,
    // so callers re-check completed()/has_pending() after waking.
    std::uint64_t next_completion_us()const{return next_completion_us_.load(std::memory_order_acquire);}
    // Blocking writers may queue about 24 ms ahead (KON_AUDIO_QUEUE_MS; 0 keeps
    // the original one-buffer-ahead behaviour).
    NativeAudio(){
        double ms=24.0;
        if(const char* raw=std::getenv("KON_AUDIO_QUEUE_MS")){
            try{const double parsed=std::stod(raw);if(std::isfinite(parsed))ms=std::clamp(parsed,0.0,200.0);}catch(const std::exception&){ms=24.0;}
        }
        mixer_.min_queued_frames=static_cast<std::uint64_t>(ms*44.1);
        for(auto& value:completed_)value.store(0,std::memory_order_relaxed);
        pace_block_=block_frames();pace_origin_frames_=2u*pace_block_;pace_start_us_=now_us();
        pace_block_start_us_=pace_start_us_;pace_next_frame_=pace_origin_frames_;
    }
    ~NativeAudio(){stopping_.store(true);
#ifdef __ANDROID__
        wake_.notify();
#endif
        if(worker_.joinable())worker_.join();}  // then device_ closes
    NativeAudio(const NativeAudio&)=delete;NativeAudio& operator=(const NativeAudio&)=delete;
    std::uint32_t reserve(std::int32_t requested,unsigned frames,unsigned format){
        std::lock_guard lock(mutex_);check_failure();
        if(requested<0){requested=-1;for(unsigned n=0;n<8;++n)if(!mixer_.channels[n].reserved && mixer_.channels[n].queue.empty()){requested=n;break;}if(requested<0)return 0x80260005u;}
        if(static_cast<unsigned>(requested)>=8 || mixer_.channels[requested].reserved || !mixer_.channels[requested].queue.empty())return invalid_channel;
        if(!valid_frames(frames))return 0x80260006u;if(format!=0 && format!=0x10)return 0x80260007u;
        // Leave the channel available if opening the device or creating its
        // worker fails. The worker takes mutex_ before consuming channel data.
        if(!device_.is_open())device_.open();
        if(!worker_.joinable())worker_=std::thread([this]{run();});
        mixer_.reserve(requested,frames,format);publish_state();
        return requested;
    }
    std::uint32_t release(unsigned channel){std::lock_guard lock(mutex_);check_failure();if(channel>=8)return invalid_channel;auto& c=mixer_.channels[channel];if(!c.reserved)return not_reserved;c.reserved=false;return 0;}
    std::uint32_t set_frames(unsigned channel,unsigned frames){std::lock_guard lock(mutex_);check_failure();if(channel>=8)return invalid_channel;if(!valid_frames(frames))return 0x80260006u;if(!mixer_.channels[channel].reserved)return 0x80260001u;mixer_.channels[channel].frames=frames;return 0;}
    std::uint32_t set_format(unsigned channel,unsigned format){std::lock_guard lock(mutex_);check_failure();if(channel>=8)return invalid_channel;if(!mixer_.channels[channel].reserved)return not_reserved;if(format!=0 && format!=0x10)return 0x80260007u;mixer_.channels[channel].format=format;return 0;}
    std::uint32_t set_volume(unsigned channel,std::int32_t left,std::int32_t right){std::lock_guard lock(mutex_);check_failure();return volume(channel,left,right);}
    unsigned sample_count(unsigned channel)const{std::lock_guard lock(mutex_);check_failure();return channel<8 && mixer_.channels[channel].reserved?mixer_.channels[channel].frames:0;}
    unsigned channel_format(unsigned channel)const{std::lock_guard lock(mutex_);check_failure();return channel<8?mixer_.channels[channel].format:0;}
    Output output(unsigned channel,std::int32_t left,std::int32_t right,std::span<const std::int16_t> source,bool blocking){
        std::lock_guard lock(mutex_);check_failure();const auto error=volume(channel,left,right);if(error)return {error};auto& c=mixer_.channels[channel];
        if(!blocking && !c.queue.empty())return {busy};const auto now=now_us();const auto previous=mixer_.submit(channel,source,now);
        publish_state(now);
#ifdef __ANDROID__
        if(planned_wake_frame_){
            const auto remaining=mixer_.frames_to_next_completion();
            if(remaining && pace_next_frame_+remaining<planned_wake_frame_)wake_.notify();
        }
#endif
        return {c.frames,blocking?previous:0u};
    }
    void poll(){check_failure_fast();}
    // Resuming returns once the device plays again (bounded): restarting the
    // fast path takes about 155 ms on a Galaxy S24 Ultra, and a game clock that
    // ran meanwhile left the music behind the notes for the rest of the song.
    void set_paused(bool paused){paused_.store(paused,std::memory_order_release);
#ifdef __ANDROID__
        wake_.notify();
#endif
        if(paused || !worker_.joinable())return;
        const auto limit=now_us()+600000u;
        while(held_.load(std::memory_order_acquire) && !failed_.load(std::memory_order_acquire) && now_us()<limit)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    bool completed(unsigned channel,std::uint32_t token){check_failure_fast();return channel<8 && completed_[channel].load(std::memory_order_acquire)>=token;}
    bool has_pending()const{check_failure_fast();return pending_.load(std::memory_order_acquire);}
    std::uint32_t rest_frames(unsigned channel){std::lock_guard lock(mutex_);check_failure();if(channel>=8)return invalid_channel;if(!mixer_.channels[channel].reserved)return not_reserved;return mixer_.remaining(channel);}
    Diagnostics diagnostics(unsigned channel)const{std::lock_guard lock(mutex_);check_failure();return mixer_.diagnostics(channel);}
private:
    mutable std::mutex mutex_;NativeAudioMixer mixer_;platform::PcmOutput device_;std::thread worker_;std::atomic<bool> stopping_{false},paused_{false},held_{false};std::exception_ptr failure_;std::atomic<std::uint64_t> underruns_{0};
    std::array<std::atomic<std::uint32_t>,8> completed_{};std::atomic<bool> pending_{false},failed_{false};
    std::atomic<std::uint64_t> next_completion_us_{0};
    // Schedule snapshot kept under mutex_ so submit() can publish an estimate
    // and decide whether a new buffer needs an early worker wake.
    unsigned pace_block_=0,pace_cursor_=0;std::uint64_t pace_origin_frames_=0,pace_start_us_=0,pace_block_start_us_=0,pace_next_frame_=0,planned_wake_frame_=0;
#ifdef __ANDROID__
    AudioWake wake_;
#endif
#ifdef KON_ANDROID_DIAG
    // Local measurement builds only: the mixed PCM in mix.pcm and, every five
    // seconds, how often a channel ran dry.
    void diagnose(std::span<const std::int16_t> pcm,std::uint64_t timeline){
        static std::FILE* file=std::fopen("mix.pcm","wb");static std::uint64_t last=0;
        if(file)std::fwrite(pcm.data(),2,pcm.size(),file);
        const auto now=now_us();if(now-last<5000000u)return;
        last=now;std::lock_guard lock(mutex_);
        for(unsigned n=0;n<8;++n)if(const auto d=mixer_.diagnostics(n);d.submitted_frames)
            __android_log_print(ANDROID_LOG_INFO,"kon","audio ch=%u frames=%u queued=%u gaps=%llu gap_us=%llu max_gap_us=%llu timeline=%llu played=%llu xruns=%d",n,mixer_.channels[n].frames,d.queued_buffers,(unsigned long long)d.gap_count,(unsigned long long)d.gap_microseconds,(unsigned long long)d.max_gap_microseconds,(unsigned long long)timeline,(unsigned long long)device_.played_frames(),device_.xruns());
    }
#endif
    static std::uint64_t now_us(){return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
    static bool valid_frames(unsigned n){return n>0 && n<=65472 && !(n&63u);}
    void check_failure()const{if(failure_)std::rethrow_exception(failure_);}
    void check_failure_fast()const{if(failed_.load(std::memory_order_acquire)){std::lock_guard lock(mutex_);check_failure();}}
    std::uint64_t completion_time_us(std::uint64_t frame,std::uint64_t now)const{
        if(!pace_start_us_ || !pace_block_)return now;
        const std::uint64_t nominal=static_cast<std::uint64_t>(frame>=pace_origin_frames_?pace_start_us_+(frame-pace_origin_frames_)*1000000ull/44100u:pace_start_us_);
        const auto ahead=frame>pace_next_frame_?frame-pace_next_frame_:0;
        const auto chunks=(ahead+63u)/64u;
        const std::uint64_t catchup=static_cast<std::uint64_t>(pace_block_start_us_+std::uint64_t(pace_cursor_/64u+(chunks?chunks-1u:0))*40000000ull/44100u);
        return std::max(nominal,std::max(catchup,now));
    }
    // Called with mutex_ held.
    void publish_state(std::uint64_t now=0){
        if(!now)now=now_us();
        for(unsigned n=0;n<8;++n)completed_[n].store(mixer_.channels[n].completed,std::memory_order_release);
        pending_.store(mixer_.pending(),std::memory_order_release);
        const auto remaining=mixer_.frames_to_next_completion();
        next_completion_us_.store(remaining?completion_time_us(pace_next_frame_+remaining,now):0,std::memory_order_release);
    }
    std::uint32_t volume(unsigned channel,int left,int right){if(channel>=8)return invalid_channel;if(left>0xFFFF || right>0xFFFF)return 0x8026000Bu;auto& c=mixer_.channels[channel];if(!c.reserved)return not_reserved;if(left>=0)c.left=left;if(right>=0)c.right=right;return 0;}
    void run(){
#ifdef __ANDROID__
        pthread_setname_np(pthread_self(),"kon-audio");
#endif
#ifdef _WIN32
        platform::AudioThreadPriority audio_priority;
#endif
        std::vector<std::int16_t> silence;
        // A transient device error must not end the game: warn (at most once per
        // second), clamp the clock and keep the worker alive. The outer catch is
        // only a last resort now.
        std::uint64_t last_warning_us=0,device_errors=0;
        const auto warn=[&](const char* what){
            const auto now=now_us();
            if(now-last_warning_us<1000000u)return;
            last_warning_us=now;std::cerr<<"native_audio_error="<<what<<" count="<<device_errors<<'\n';
        };
        const auto retire=[&]{try{device_.retire();}catch(const std::exception& error){++device_errors;warn(error.what());}};
        const auto send=[&](std::span<const std::int16_t> samples){
            try{if(muted()){silence.assign(samples.size(),0);device_.submit(silence);}else device_.submit(samples);}
            catch(const std::exception& error){++device_errors;warn(error.what());}
        };
        const auto playback=[&]{
            try{
                const auto played=device_.played_frames();bool clamped=false;
                {std::lock_guard lock(mutex_);const auto before=mixer_.clock_regressions();mixer_.played(played);clamped=mixer_.clock_regressions()!=before;publish_state();}
                if(clamped){++device_errors;warn("device clock moved backwards (clamped)");}
            }catch(const std::exception& error){++device_errors;warn(error.what());}
        };
        try{
            const unsigned block=block_frames();std::vector<std::int16_t> staging(block*2u,0);
            // Prime two host blocks (output latency ~2 blocks: 46 ms at 1024
            // frames); original PCM keeps its exact sample order.
            send(staging);send(staging);std::uint64_t timeline=2u*block,steps=0;unsigned cursor=0;auto start=now_us(),block_start=start;
            {std::lock_guard lock(mutex_);pace_block_=block;pace_origin_frames_=2u*block;pace_start_us_=start;pace_block_start_us_=block_start;pace_cursor_=0;pace_next_frame_=2u*block;planned_wake_frame_=0;publish_state(start);}
#ifdef __ANDROID__
            auto& wake=wake_;
            while(!stopping_.load()){
                if(paused_.load(std::memory_order_acquire)){
                    const auto pause_begin=now_us();held_.store(true,std::memory_order_release);
                    try{device_.set_paused(true);}catch(const std::exception& error){++device_errors;warn(error.what());}
                    while(paused_.load(std::memory_order_acquire) && !stopping_.load())wake.wait_for(10000);
                    if(!stopping_.load())try{device_.set_paused(false);}catch(const std::exception& error){++device_errors;warn(error.what());}
                    start+=now_us()-pause_begin;block_start=now_us();
                    {std::lock_guard lock(mutex_);pace_start_us_=start;pace_block_start_us_=block_start;planned_wake_frame_=0;publish_state();}
                    held_.store(false,std::memory_order_release);
                    continue;
                }
                retire();
                const auto plan=[&]{
                    const auto p=AudioCadence::plan(steps,cursor,block,mixer_.frames_to_next_completion(),2u*block,start,block_start,AudioCadence::kAndroidQuantumFrames);
                    planned_wake_frame_=p.wake_frame;return p;
                };
                AudioCadence::Plan p;
                {std::lock_guard lock(mutex_);p=plan();}
                if(now_us()<p.due_us){wake.wait_until(p.due_us);continue;}
                {
                    std::lock_guard lock(mutex_);
                    p=plan();const auto mix_now=now_us();if(mix_now<p.due_us)continue;
                    planned_wake_frame_=0;
                    for(unsigned n=0;n<p.chunks;++n)
                        mixer_.mix(std::span(staging).subspan((cursor+n*64u)*2u,128u),timeline+cursor+n*64u,mix_now);
                    steps+=p.chunks;cursor+=p.chunks*64u;
                    pace_cursor_=cursor;pace_next_frame_=timeline+cursor;// next mix position
                    publish_state(mix_now);
                }
                if(cursor==block){
                    while(device_.queued()>=4 && !stopping_.load()){wake.wait_for(500);retire();playback();}
                    if(stopping_.load())break;
                    retire();playback();
                    if(device_.tracks_queue() && !device_.queued())underruns_.fetch_add(1,std::memory_order_relaxed);
#ifdef KON_ANDROID_DIAG
                    diagnose(staging,timeline);
#endif
                    send(staging);timeline+=block;cursor=0;
                    const auto sent=now_us();block_start=sent;
                    {std::lock_guard lock(mutex_);pace_cursor_=0;pace_block_start_us_=block_start;pace_next_frame_=timeline;publish_state(sent);}
                }
            }
#else
            NativeWait wait;
            while(!stopping_.load()){
                if(paused_.load(std::memory_order_acquire)){
                    const auto pause_begin=now_us();held_.store(true,std::memory_order_release);
                    try{device_.set_paused(true);}catch(const std::exception& error){++device_errors;warn(error.what());}
                    while(paused_.load(std::memory_order_acquire) && !stopping_.load())wait.wait_for(10000);
                    if(!stopping_.load())try{device_.set_paused(false);}catch(const std::exception& error){++device_errors;warn(error.what());}
                    start+=now_us()-pause_begin;block_start=now_us();
                    {std::lock_guard lock(mutex_);pace_start_us_=start;pace_block_start_us_=block_start;publish_state();}
                    held_.store(false,std::memory_order_release);
                    continue;
                }
                retire();playback();
                // A device that takes whole blocks late (AAudio's legacy path
                // on some Android consoles) leaves this thread behind after
                // every write. Mixing the next block at once would empty the
                // game's 24 ms queue and insert silence: catch up at no more
                // than 1.6 times real time instead.
                const auto next=AudioCadence::plan(steps,cursor,block,0,2u*block,start,block_start,64).due_us;const auto now=now_us();
                if(now<next){wait.wait_for(std::min<std::uint64_t>(next-now,1000u));continue;}
                {
                    std::lock_guard lock(mutex_);
                    mixer_.mix(std::span(staging).subspan(cursor*2u,128u),timeline+cursor,now);
                    cursor+=64;++steps;
                    pace_cursor_=cursor;pace_next_frame_=timeline+cursor;publish_state(now);
                }
                if(cursor==block){
                    while(device_.queued()>=4 && !stopping_.load()){wait.wait_for(500);retire();playback();}
                    if(stopping_.load())break;retire();if(device_.tracks_queue() && !device_.queued())underruns_.fetch_add(1,std::memory_order_relaxed);
#ifdef KON_ANDROID_DIAG
                    diagnose(staging,timeline);
#endif
                    send(staging);timeline+=block;cursor=0;block_start=now_us();
                    {std::lock_guard lock(mutex_);pace_cursor_=0;pace_block_start_us_=block_start;pace_next_frame_=timeline;publish_state(block_start);}
                }
            }
#endif
        }catch(...){std::lock_guard lock(mutex_);failure_=std::current_exception();failed_.store(true,std::memory_order_release);}
        // Buffers remain alive until the real driver has relinquished them.
        device_.stop();
    }
};
}

#pragma once
// PCM output (platform layer): one continuous 44100 Hz stereo 16-bit stream.
// Buffers are queued in order; the device's own sample clock reports how many
// frames have actually been played. Windows: waveOut. Elsewhere, until AAudio
// (Android) is added: a silent device that plays in real time, so headless runs
// keep the game's audio clock moving exactly as a device would.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include "audio_timestamp.hpp"
#include <deque>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#include <atomic>
#elif defined(__ANDROID__)
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <time.h>
#endif
namespace kon::platform {
#ifdef _WIN32
// The mixer thread only wakes every 1.45 ms to copy 64 frames, but at normal
// priority a busy 4-thread CPU (game, render and geometry threads) could keep
// it waiting for a whole scheduler quantum (~30 ms) and let the device run
// dry. Keep MMCSS registration scoped to the worker, including error exits.
class AudioThreadPriority {
    using SetCharacteristics=HANDLE(WINAPI*)(LPCWSTR,LPDWORD);
    using Revert=BOOL(WINAPI*)(HANDLE);
    HMODULE avrt_=LoadLibraryExW(L"avrt.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    HANDLE registration_=nullptr;
    Revert revert_=nullptr;
public:
    AudioThreadPriority() noexcept {
        if(avrt_){
            const auto set=reinterpret_cast<SetCharacteristics>(reinterpret_cast<void*>(GetProcAddress(avrt_,"AvSetMmThreadCharacteristicsW")));
            revert_=reinterpret_cast<Revert>(reinterpret_cast<void*>(GetProcAddress(avrt_,"AvRevertMmThreadCharacteristics")));
            DWORD task=0;
            if(set && revert_)registration_=set(L"Pro Audio",&task);
        }
        if(!registration_)SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL);
    }
    ~AudioThreadPriority(){
        if(registration_)revert_(registration_);
        if(avrt_)FreeLibrary(avrt_);
    }
    AudioThreadPriority(const AudioThreadPriority&)=delete;
    AudioThreadPriority& operator=(const AudioThreadPriority&)=delete;
};
class PcmOutput {
public:
    PcmOutput()=default;
    ~PcmOutput(){if(device_)waveOutClose(device_);}
    PcmOutput(const PcmOutput&)=delete;PcmOutput& operator=(const PcmOutput&)=delete;
    bool is_open()const{return device_!=nullptr;}
    void open(){
        WAVEFORMATEX wave{};wave.wFormatTag=WAVE_FORMAT_PCM;wave.nChannels=2;wave.nSamplesPerSec=44100;wave.wBitsPerSample=16;wave.nBlockAlign=4;wave.nAvgBytesPerSec=176400;
        checked(waveOutOpen(&device_,WAVE_MAPPER,&wave,reinterpret_cast<DWORD_PTR>(&completion),0,CALLBACK_FUNCTION),"Open continuous Windows audio");
    }
    // Copies the interleaved samples into a new device buffer and queues it.
    void submit(std::span<const std::int16_t> samples){
        auto b=std::make_unique<Buffer>();b->samples.assign(samples.begin(),samples.end());
        b->header.lpData=reinterpret_cast<LPSTR>(b->samples.data());b->header.dwBufferLength=b->samples.size()*2u;b->header.dwUser=reinterpret_cast<DWORD_PTR>(b.get());
        checked(waveOutPrepareHeader(device_,&b->header,sizeof(WAVEHDR)),"Prepare continuous PCM buffer");const auto result=waveOutWrite(device_,&b->header,sizeof(WAVEHDR));
        if(result!=MMSYSERR_NOERROR){waveOutUnprepareHeader(device_,&b->header,sizeof(WAVEHDR));checked(result,"Submit continuous PCM buffer");}
        submitted_+=samples.size()/2u;queue_.push_back(std::move(b));
    }
    // Releases the buffers the device has finished.
    void retire(){while(!queue_.empty() && queue_.front()->done.load(std::memory_order_acquire)){checked(waveOutUnprepareHeader(device_,&queue_.front()->header,sizeof(WAVEHDR)),"Retire continuous PCM buffer");queue_.pop_front();}}
    std::size_t queued()const{return queue_.size();}
    bool tracks_queue()const noexcept{return true;}
    // Frames played according to the driver's sample clock (64-bit, monotonic).
    std::uint64_t played_frames(){
        MMTIME time{};time.wType=TIME_SAMPLES;checked(waveOutGetPosition(device_,&time,sizeof(time)),"Read continuous audio sample clock");
        if(time.wType!=TIME_SAMPLES)throw std::runtime_error("Audio driver did not provide its sample clock");
        const auto current=time.u.sample;
        if(current<previous_position_){
            // Only count a real 32-bit wrap (~27 h at 44.1 kHz); small backwards
            // driver jitter must not jump the clock by +2^32 or go backwards.
            if(previous_position_-current>0x80000000u){position_high_+=0x100000000ull;previous_position_=current;}
        }else previous_position_=current;
        const auto position=std::max<std::uint32_t>(current,previous_position_);
        const auto played=position_high_+position;
        return std::min(played,submitted_);
    }
    // The in-game menu stops the music at once, with its queued blocks kept.
    void set_paused(bool paused){if(device_){if(paused)waveOutPause(device_);else waveOutRestart(device_);}}
    // Stops playback; buffers stay alive until the driver has relinquished them.
    void stop(){waveOutReset(device_);for(auto& b:queue_)waveOutUnprepareHeader(device_,&b->header,sizeof(WAVEHDR));}
private:
    struct Buffer {WAVEHDR header{};std::vector<std::int16_t> samples;std::atomic<bool> done{false};};
    HWAVEOUT device_=nullptr;std::deque<std::unique_ptr<Buffer>> queue_;
    std::uint64_t submitted_=0,position_high_=0;std::uint32_t previous_position_=0;
    static void checked(MMRESULT error,const char* operation){if(error!=MMSYSERR_NOERROR)throw std::runtime_error(std::string(operation)+" Windows audio error="+std::to_string(error));}
    static void CALLBACK completion(HWAVEOUT,UINT message,DWORD_PTR,DWORD_PTR first,DWORD_PTR){if(message==WOM_DONE){auto* h=reinterpret_cast<WAVEHDR*>(first);reinterpret_cast<Buffer*>(h->dwUser)->done.store(true,std::memory_order_release);}}
};
#elif defined(__ANDROID__)
// AAudio output: one blocking stereo 44100 Hz stream. NativeAudio submits a
// block and the write call paces it; frames played come from the device
// timestamp, so the game's audio clock is the real hardware clock.
class PcmOutput {
public:
    PcmOutput()=default;
    ~PcmOutput(){if(stream_)AAudioStream_close(stream_);}
    PcmOutput(const PcmOutput&)=delete;PcmOutput& operator=(const PcmOutput&)=delete;
    bool is_open()const{return stream_!=nullptr || fallback_;}
    void open(){
        // The mixer keeps two 1024-frame blocks ahead. A fast path may hand out
        // half of its capacity by default (S24 Ultra, Android 17: 1068 of 2116
        // frames), which one block fills: it then ran dry before the next one.
        // Ask for room for both blocks, then for more capacity, and only as a
        // last resort take the normal path and its extra latency.
        open_stream(AAUDIO_PERFORMANCE_MODE_LOW_LATENCY,kAheadFrames);
        if(stream_ && !grow_buffer())open_stream(AAUDIO_PERFORMANCE_MODE_LOW_LATENCY,2*kAheadFrames);
        if(stream_ && !grow_buffer()){open_stream(AAUDIO_PERFORMANCE_MODE_NONE,kAheadFrames);if(stream_)grow_buffer();}
        if(!stream_){fallback_=true;open_=true;return;}
        __android_log_print(ANDROID_LOG_INFO,"kon","native_audio_stream buffer=%d/%d burst=%d mode=%d",AAudioStream_getBufferSizeInFrames(stream_),AAudioStream_getBufferCapacityInFrames(stream_),AAudioStream_getFramesPerBurst(stream_),AAudioStream_getPerformanceMode(stream_));
        if(AAudioStream_requestStart(stream_)!=AAUDIO_OK){AAudioStream_close(stream_);stream_=nullptr;fallback_=true;open_=true;return;}
    }
    void submit(std::span<const std::int16_t> samples){
        if(fallback_){
            const auto frames=samples.size()/2u;
            std::this_thread::sleep_for(std::chrono::microseconds(frames*1000000u/44100u));
            submitted_+=frames;
            return;
        }
        if(!stream_)throw std::runtime_error("AAudio output is not open");
        const auto frames=static_cast<std::int32_t>(samples.size()/2u);
        std::int32_t written=0;
        bool retried_disconnect=false;
        while(written<frames){
            const auto n=AAudioStream_write(stream_,samples.data()+std::size_t(written)*2u,frames-written,100000000);
            // A zero-length write exhausted the full timeout. Retrying forever
            // here prevents the mixer from seeing pause and shutdown requests.
            if(n<=0){
                if(n==AAUDIO_ERROR_DISCONNECTED && !retried_disconnect){
                    retried_disconnect=true;
                    __android_log_print(ANDROID_LOG_WARN,"kon","native_audio_disconnected: reopening stream immediately");
                    reopen();
                    if(!stream_ || fallback_){
                        submitted_+=std::uint64_t(written);
                        return;
                    }
                    continue;
                }
                submitted_+=std::uint64_t(written);
                note_write_failure(n<0?n:AAUDIO_ERROR_TIMEOUT);
                return;
            }
            written+=n;
        }
        submitted_+=std::uint64_t(frames);
        failed_writes_=0;
    }
    void retire(){}
    std::size_t queued()const{return 0;}
    bool tracks_queue()const noexcept{return false;}
    std::uint64_t played_frames(){
        if(fallback_)return submitted_;
        if(!stream_)return base_+last_position_;
        int64_t position=0,nanoseconds=0;
        const auto result=AAudioStream_getTimestamp(stream_,CLOCK_MONOTONIC,&position,&nanoseconds);
        const bool had_mark=timestamps_.seen;
        if(!timestamps_.accept(result,static_cast<long long>(position))){
            // Warm-up (INVALID_STATE before the first mark): expected, no warning;
            // keep the estimate. A real error holds the last position.
            if(!timestamps_.seen)return submitted_;
            note_clock_failure();return base_+last_position_;
        }
        if(!had_mark)base_=timestamp_base(base_,submitted_,std::uint64_t(position));
        const auto current=std::uint64_t(position);
        if(current>last_position_)last_position_=current;
        const auto total=base_+last_position_;
        return std::min(total,submitted_);
    }
    void set_paused(bool paused){
        if(!stream_ || paused==paused_)return;
        paused_=paused;
        if(paused){
            AAudioStream_requestPause(stream_);
        }else{
            timestamps_=TimestampGate{};
            if(AAudioStream_requestStart(stream_)!=AAUDIO_OK)reopen();
        }
    }
    void stop(){if(stream_)AAudioStream_requestStop(stream_);}
    int xruns()const{return stream_?AAudioStream_getXRunCount(stream_):0;}
private:
    static constexpr std::int32_t kAheadFrames=2048;
    void open_stream(aaudio_performance_mode_t mode,std::int32_t capacity){
        if(stream_){AAudioStream_close(stream_);stream_=nullptr;}
        AAudioStreamBuilder* builder=nullptr;
        if(AAudio_createStreamBuilder(&builder)!=AAUDIO_OK || !builder)throw std::runtime_error("AAudio builder");
        AAudioStreamBuilder_setDirection(builder,AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setPerformanceMode(builder,mode);
        AAudioStreamBuilder_setSharingMode(builder,AAUDIO_SHARING_MODE_SHARED);
        AAudioStreamBuilder_setFormat(builder,AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setChannelCount(builder,2);
        AAudioStreamBuilder_setSampleRate(builder,44100);
        AAudioStreamBuilder_setBufferCapacityInFrames(builder,capacity);
        if(AAudioStreamBuilder_openStream(builder,&stream_)!=AAUDIO_OK)stream_=nullptr;
        AAudioStreamBuilder_delete(builder);
    }
    bool grow_buffer(){
        if(AAudioStream_getBufferSizeInFrames(stream_)>=kAheadFrames)return true;
        return AAudioStream_setBufferSizeInFrames(stream_,kAheadFrames+AAudioStream_getFramesPerBurst(stream_))>=kAheadFrames;
    }
    void note_write_failure(std::int32_t error){
        ++failed_writes_;++write_errors_;
        if(failed_writes_==1 || failed_writes_%64==0)
            __android_log_print(ANDROID_LOG_WARN,"kon","native_audio_write_failed error=%d consecutive=%u (game keeps running, silent block)",int(error),failed_writes_);
        // A transient error is skipped; a persistent one means the stream died.
        if(failed_writes_>=3)reopen();
    }
    void note_clock_failure(){
        if(clock_failures_++%64==0)
            __android_log_print(ANDROID_LOG_WARN,"kon","native_audio_timestamp_failed failures=%llu (holding last played frame)",static_cast<unsigned long long>(clock_failures_));
    }
    // Reopens after a persistent failure. The new stream starts near frame 0, so
    // the frames already played are kept as a base: the game clock stays monotonic.
    void reopen(){
        if(stream_){AAudioStream_requestStop(stream_);AAudioStream_close(stream_);stream_=nullptr;}
        base_+=last_position_;last_position_=0;failed_writes_=0;timestamps_=TimestampGate{}; // the new stream warms up again
        __android_log_print(ANDROID_LOG_WARN,"kon","native_audio_reopen base=%llu",static_cast<unsigned long long>(base_));
        open();
    }
    AAudioStream* stream_=nullptr;
    TimestampGate timestamps_;
    std::uint64_t submitted_=0,base_=0,last_position_=0,write_errors_=0,clock_failures_=0;
    unsigned failed_writes_=0;
    bool fallback_=false,open_=false,paused_=false;
};
#else
class PcmOutput {
public:
    bool is_open()const{return open_;}
    void open(){open_=true;}
    void submit(std::span<const std::int16_t> samples){
        advance();submitted_+=samples.size()/2u;ends_.push_back(submitted_);
        if(!running_){running_=true;last_=Clock::now();}
    }
    void retire(){advance();while(!ends_.empty() && ends_.front()<=played_)ends_.pop_front();}
    std::size_t queued()const{return ends_.size();}
    bool tracks_queue()const noexcept{return true;}
    std::uint64_t played_frames(){advance();return played_;}
    void set_paused(bool){}
    void stop(){ends_.clear();running_=false;}
private:
    using Clock=std::chrono::steady_clock;
    // Real-time consumption; like a device, the clock stops when it runs dry
    // and resumes with the next buffer.
    void advance(){
        if(!running_)return;
        const auto now=Clock::now();
        const auto due=static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(now-last_).count())*44100u/1000000u;
        if(!due)return;
        played_=std::min(submitted_,played_+due);
        last_+=std::chrono::microseconds(due*1000000u/44100u);
        if(played_==submitted_){running_=false;}
    }
    bool open_=false,running_=false;std::uint64_t submitted_=0,played_=0;std::deque<std::uint64_t> ends_;Clock::time_point last_{};
};
#endif
}

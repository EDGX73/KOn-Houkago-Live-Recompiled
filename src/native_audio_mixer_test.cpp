#include "native_audio_mixer.hpp"
#include "platform/audio_timestamp.hpp"
#include <iostream>
void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
int main(){try{
    kon::NativeAudioMixer mix;mix.reserve(0,64,0);mix.reserve(1,64,0x10);
    mix.channels[0].left=mix.channels[0].right=0x8000;mix.channels[1].left=0x10000;mix.channels[1].right=0x4000;
    std::vector<std::int16_t> stereo(128),mono(64),out(64);
    for(unsigned n=0;n<64;++n){stereo[n*2]=n%2?20000:-20000;stereo[n*2+1]=n%2?-10000:10000;mono[n]=n%2?-12000:12000;}
    require(!mix.submit(0,stereo,100) && !mix.submit(1,mono,100),"First mixer packet invented a wait");
    require(mix.submit(0,stereo,100)==1,"Second mixer packet lost preceding token");
    mix.mix(out,4096,200);
    require(mix.channels[0].completed==0 && mix.remaining(0)==96 && mix.diagnostics(0).completed_frames==32,"Partial copy released the whole source buffer");
    for(unsigned n=0;n<32;++n)require(out[n*2]==(n%2?-4000:4000) && out[n*2+1]==(n%2?-16000:16000),"Stereo/mono gain or multi-channel accumulation changed");
    mix.played(4112);require(mix.diagnostics(0).played_frames==16 && mix.diagnostics(1).played_frames==16,"Partial device position did not count both channels");
    mix.played(4128);require(mix.diagnostics(0).played_frames==32 && mix.diagnostics(1).played_frames==32,"Repeated device accounting double-counted samples");
    mix.mix(out,4128,300);require(mix.channels[0].completed==1 && mix.channels[1].completed==1 && mix.diagnostics(0).completed_frames==64 && mix.diagnostics(0).played_frames==32,"Copy ownership and audible playback were conflated");
    mix.mix(out,4160,400);mix.mix(out,4192,500);require(mix.channels[0].completed==2 && !mix.remaining(0),"Second packet did not finish copying in order");
    require(mix.pending(),"Unplayed device audio was discarded from pending state");mix.played(4224);require(!mix.pending() && mix.diagnostics(0).played_frames==128 && mix.diagnostics(1).played_frames==64,"Final device playback did not consume all original frames");
    mix.reserve(2,64,0);mix.channels[2].left=mix.channels[2].right=0x10000;std::fill(stereo.begin(),stereo.end(),30000);mix.submit(2,stereo,600);mix.mix(out,4224,600);
    for(auto sample:out)require(sample==32767,"Final mix did not saturate");mix.mix(out,4256,600);
    mix.reserve(2,64,0);mix.played(4288);require(mix.diagnostics(2).played_frames==0,"Old device segments leaked into a new channel reservation");
    mix.mix(out,4288,700);for(auto sample:out)require(sample==0,"Idle channels did not render silence");
    // Independent quiet-signal oracle: two half-gain positive samples add
    // to one sample. Negative low-volume input keeps signed shift rounding.
    kon::NativeAudioMixer quiet;quiet.reserve(0,64,0);quiet.reserve(1,64,0);
    quiet.channels[0].left=quiet.channels[1].left=0x4000;
    quiet.channels[0].right=quiet.channels[1].right=1;
    for(unsigned n=0;n<64;++n){stereo[n*2]=1;stereo[n*2+1]=-1;}
    quiet.submit(0,stereo,100);quiet.submit(1,stereo,100);quiet.mix(out,0,200);
    for(unsigned n=0;n<32;++n)require(out[n*2]==1 && out[n*2+1]==-1,"Quiet mixing discarded gain fractions or changed signed rounding");
    // Device-clock robustness: a HAL error or a reopened stream reports a
    // position behind the last one. It must clamp (no exception) and playback
    // must continue from the clamped position, keeping game time monotonic.
    kon::NativeAudioMixer flaky;flaky.reserve(0,64,0);flaky.channels[0].left=flaky.channels[0].right=0x10000;
    flaky.submit(0,stereo,100);flaky.mix(out,0,100);flaky.played(32);
    require(flaky.diagnostics(0).played_frames==32 && flaky.clock_regressions()==0,"Fresh device accounting changed");
    flaky.played(16);require(flaky.clock_regressions()==1 && flaky.diagnostics(0).played_frames==32,"Backwards device clock was not clamped");
    flaky.played(0);require(flaky.clock_regressions()==2 && flaky.diagnostics(0).played_frames==32,"Restarted stream was not clamped");
    flaky.mix(out,32,200);flaky.played(64);require(flaky.diagnostics(0).played_frames==64,"Playback did not resume after the clamped clock");
    // Owned PCM storage is recycled per channel instead of allocating on each submit.
    kon::NativeAudioMixer pooled;pooled.reserve(0,64,0);pooled.channels[0].left=pooled.channels[0].right=0x10000;
    std::vector<std::int16_t> pcm(128,0);
    pooled.submit(0,pcm,10);pooled.mix(out,0,20);
    require(pooled.frames_to_next_completion()==32 && pooled.channels[0].pool.empty(),"Pool was reused before the buffer completed");
    pooled.mix(out,32,30);
    require(pooled.channels[0].queue.empty() && pooled.channels[0].pool.size()==1,"Completed buffer was not returned to the channel pool");
    auto* storage=pooled.channels[0].pool[0].data();
    pooled.submit(0,pcm,40);
    require(pooled.channels[0].pool.empty() && pooled.channels[0].queue.back().samples.data()==storage,"Submit did not reuse pooled sample storage");
    // Next-completion offset follows the earliest front buffer across channels.
    kon::NativeAudioMixer cadence;cadence.reserve(0,64,0);cadence.reserve(1,64,0);
    require(cadence.frames_to_next_completion()==0,"Idle mixer predicted a completion");
    cadence.submit(0,pcm,10);require(cadence.frames_to_next_completion()==64,"Single buffer completion offset");
    cadence.mix(out,0,20);require(cadence.frames_to_next_completion()==32,"Partial copy completion offset");
    cadence.submit(1,pcm,20);require(cadence.frames_to_next_completion()==32,"Second channel obscured the earliest completion");
    cadence.mix(out,32,30);require(cadence.channels[0].completed==1 && cadence.frames_to_next_completion()==32,"Completed front buffer was not skipped");
    cadence.mix(out,64,40);require(cadence.channels[1].completed==1 && cadence.frames_to_next_completion()==0,"Final buffer completion offset");
    // AAudio warm-up: INVALID_STATE before the first valid mark is expected and
    // must not be counted; every other timestamp error still is.
    kon::platform::TimestampGate gate;
    using kon::platform::timestamp_base;
    require(timestamp_base(0,2048,512)==1536,"Initial stream anchor");
    require(timestamp_base(1536,4096,2560)==1536,"Resume counted the old offset twice");
    require(timestamp_base(4096,4608,128)==4480,"Reopened stream anchor");
    require(timestamp_base(4096,4608,4800)==4096,"Position ahead of submission underflowed");
    require(!gate.accept(kon::platform::kTimestampInvalidState,-1) && !gate.seen && gate.failures==0 && gate.invalid_state_ignored,"Expected INVALID_STATE warm-up was counted as a clock failure");
    require(!gate.accept(-895,-1) && gate.failures==1,"A real timestamp error was not counted");
    require(gate.accept(0,0) && gate.seen,"The first valid timestamp was rejected");
    require(!gate.accept(kon::platform::kTimestampInvalidState,-1) && gate.failures==2,"INVALID_STATE after a valid mark must be a failure");
    std::cout<<"PASS: owned PCM mixer, pooled storage, next-completion offset, mono/stereo volume, ordered tokens, partial copies, saturation, independent device accounting, channel generations and clamped device clock\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

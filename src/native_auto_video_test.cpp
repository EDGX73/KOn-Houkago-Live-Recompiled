// Automatic video quality: screen refresh first, highest resolution that holds.
#include "native_auto_video.hpp"
#include <functional>
#include <iostream>
namespace {
int failures=0;
void check(bool ok,const char* what){if(!ok){++failures;std::cout<<"FAIL "<<what<<'\n';}}
using kon::AutoVideo;using kon::AutoVideoChoice;
// Device model: cost in us of one frame at a scale. Runs `seconds` of play.
struct Device {
    std::function<double(unsigned)> cost;std::uint64_t now=1000;
    unsigned play(AutoVideo& video,double seconds,bool heavy=true){
        const auto end=now+std::uint64_t(seconds*1e6);unsigned changes=0;
        while(now<end){
            const double work=cost(video.choice().scale),period=1e6/video.choice().fps;
            now+=std::uint64_t(std::max(work,period));
            changes+=video.frame(now,std::uint64_t(work),heavy);
        }
        return changes;
    }
};
}
int main(){
    check(AutoVideo::covering_scale(1080)==4 && AutoVideo::covering_scale(720)==3 && AutoVideo::covering_scale(1440)==4 && AutoVideo::covering_scale(272)==1 && AutoVideo::covering_scale(540)==2,"covering scale");
    {AutoVideo v;v.start(120,1080);Device d{[](unsigned s){return 2000.0+s*1200.0;}};
        check(v.choice()==AutoVideoChoice{120,4},"first run starts at the screen's best");
        check(d.play(v,600)==0 && v.choice()==AutoVideoChoice{120,4} && !v.take_learned(),"a capable device keeps 120 at 4x");}
    {AutoVideo v;v.start(120,1080);Device d{[](unsigned s){return s*3500.0;}};
        check(d.play(v,120)==2 && v.choice()==AutoVideoChoice{120,2},"a GPU-bound device lowers only the resolution");
        check(v.take_learned() && !v.take_learned() && v.learned().scale==2 && v.learned().fps==120,"learned once");
        auto memory=v.learned();v.start(120,1080,memory);
        check(v.choice()==AutoVideoChoice{120,3},"the next start checks the previous step again");
        check(d.play(v,60)==1 && v.choice()==AutoVideoChoice{120,2} && v.learned().tries==1,"the check fails and is counted");
        memory=v.learned();memory.tries=AutoVideo::kTries;v.start(120,1080,memory);
        check(v.choice()==AutoVideoChoice{120,2} && d.play(v,600)==0,"a proven choice starts at once and stays");
        v.start(60,1080,memory);check(v.choice()==AutoVideoChoice{60,4},"another screen rate learns again");
        memory=v.learned();memory={120,2,120,0};v.start(120,1080,memory);Device fast{[](unsigned){return 3000.0;}};
        fast.play(v,60,false);check(!v.take_learned(),"menus do not confirm a retry");
        fast.play(v,120);check(v.take_learned() && v.learned().scale==3 && v.learned().tries==0,"a retry that holds is learned");}
    {AutoVideo v;v.start(120,1080);Device d{[](unsigned){return 12000.0;}};
        d.play(v,60);check(v.choice()==AutoVideoChoice{60,4},"a CPU-bound device halves the rate and keeps the quality");
        check(d.play(v,300)==0,"and stays there");}
    {AutoVideo v;v.start(60,1080);Device d{[](unsigned){return 90000.0;}};
        d.play(v,200);check(v.choice()==AutoVideoChoice{30,1},"the floor is 30 at 1x");check(d.play(v,60)==0,"the floor does not move");}
    {AutoVideo v;v.start(120,1080);Device d{[](unsigned){return 4000.0;}};
        for(int n=0;n<60;++n){d.play(v,2);d.now+=600000;v.frame(d.now,600000);} // loading stalls
        check(v.choice()==AutoVideoChoice{120,4},"stalls are not slowness");
        Device hiccup{[](unsigned){return 20000.0;},d.now};hiccup.play(v,4);d.now=hiccup.now;d.play(v,20);
        check(v.choice()==AutoVideoChoice{120,4},"a short hiccup changes nothing");}
    {AutoVideo v;v.start(120,1080);std::uint64_t now=1;bool changed=false;
        for(;now<2000000;now+=100000)changed|=v.panel(16667.0,now);check(!changed,"the panel gets time to switch");
        for(;now<6000000;now+=100000)changed|=v.panel(16667.0,now);
        check(changed && v.choice()==AutoVideoChoice{60,4} && !v.take_learned(),"a limited panel is followed, not learned");
        v.start(120,1080);check(!v.panel(8333.0,1) && !v.panel(8333.0,9000000),"a 120 Hz panel is fine");}
    std::cout<<(failures?"native_auto_video_test failed\n":"native_auto_video_test ok\n");return failures?1:0;
}

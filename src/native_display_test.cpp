#include "native_display.hpp"
#include "psprecomp/runtime.hpp"
#include <iostream>
#include <stdexcept>
void check(bool c,const char* message){if(!c)throw std::runtime_error(message);}
static void check_composition(psprecomp::GuestMemory& memory){
    constexpr unsigned width=480,height=272,stride=512,base=0x04000000;
    constexpr std::uint32_t padding=0x12345678u;
    kon::NativeDisplay display(memory);
    display.set_mode(0,width,height);
    std::atomic<int> readers{0};
    for(unsigned format=0;format<4;++format)for(unsigned scale:{2u,3u,4u}){
        const unsigned bytes=format==3?4u:2u,pitch=width*scale+11u;
        const kon::NativeDisplay::Buffer buffer{base,stride,format};
        std::vector<std::uint32_t> snap(stride*height,0),samples(stride*height*scale*scale);
        for(unsigned i=0;i<samples.size();++i)samples[i]=0xff000000u|((i*0x2135u)&0xffffffu);
        const kon::NativeHiresView view{samples.data(),snap,scale,stride,width,height,&readers};
        auto* raw=memory.raw_pointer(base,stride*height*bytes);
        std::memset(raw,0,stride*height*bytes);
        raw[width*bytes]=1; // pitch padding never affects visible tiles
        const auto initial=display.hires_fallback_tiles();
        auto clean=display.hires_compose(buffer,view);
        check(clean && readers==1 && display.hires_fallback_tiles()==initial,"Clean image or reservation lost");
        std::vector<std::uint32_t> out(pitch*height*scale,padding);
        clean({out.data(),pitch,true});
        for(unsigned y=0;y<height*scale;++y)for(unsigned x=0;x<pitch;++x){
            const auto v=x<width*scale?samples[y*stride*scale+x]:0;
            const auto expected=x<width*scale?((v&0xff00ff00u)|((v&255u)<<16u)|((v>>16u)&255u)):padding;
            check(out[y*pitch+x]==expected,"Clean RGBA scanout corrupted a pixel or row padding");
        }
        clean={};check(!readers,"Dropped frame retained its reader");
        const auto put=[&](unsigned x,unsigned y,std::uint32_t value){
            std::memcpy(raw+(y*stride+x)*bytes,&value,bytes);
        };
        put(0,0,0x44332211u);put(15,15,0x33554433u);put(16,0,0x00221177u);
        put(width-1,height-1,0xaabbccddu);
        const auto original=display.pixels(buffer);
        auto mixed=display.hires_compose(buffer,view);
        check(mixed && readers==1 && display.hires_fallback_tiles()==initial+3,"Dirty tile count wrong");
        std::memset(raw,0,stride*height*bytes); // guest can write again before deferred painting
        for(bool rgba:{false,true}){
            mixed({out.data(),pitch,rgba});
            for(unsigned y=0;y<height*scale;++y)for(unsigned x=0;x<pitch;++x){
                if(x>=width*scale){check(out[y*pitch+x]==padding,"Touched row padding");continue;}
                const unsigned sx=x/scale,sy=y/scale;
                const bool changed=(sx<32 && sy<16) || (sx>=width-16 && sy>=height-16);
                const auto color=changed?original[sy*width+sx]:samples[y*stride*scale+x];
                const auto expected=rgba?((color&0xff00ff00u)|((color&255u)<<16u)|((color>>16u)&255u)):color;
                check(out[y*pitch+x]==expected,"Mixed scanout lost a frozen tile or an enlarged sample");
            }
        }
        mixed={};check(!readers,"Composed frame retained its reader");
    }
}
static void check_rgba_view_composition(psprecomp::GuestMemory& memory){
    constexpr unsigned width=480,height=272,stride=512,base=0x04100000,scale=2;
    constexpr std::uint32_t padding=0x12345678u;
    kon::NativeDisplay display(memory);
    display.set_mode(0,width,height);
    std::atomic<int> readers{0};
    const kon::NativeDisplay::Buffer buffer{base,stride,0};
    std::vector<std::uint32_t> snap(stride*height,0),samples(stride*height*scale*scale);
    for(unsigned i=0;i<samples.size();++i)samples[i]=0xff000000u|((i*0x12345u)&0xffffffu);
    // Samples arrive already in RGBA order (Android fast path).
    const kon::NativeHiresView view{samples.data(),snap,scale,stride,width,height,&readers,true};
    auto* raw=memory.raw_pointer(base,stride*height*2u);
    std::memset(raw,0,stride*height*2u);
    auto clean=display.hires_compose(buffer,view);
    check(clean && readers==1,"Clean RGBA view reservation lost");
    std::vector<std::uint32_t> out(width*scale*height*scale,padding);
    for(bool target_rgba:{false,true}){
        clean({out.data(),width*scale,target_rgba});
        for(unsigned y=0;y<height*scale;++y)for(unsigned x=0;x<width*scale;++x){
            const auto v=samples[y*stride*scale+x];
            const auto expected=target_rgba==view.rgba?v:kon::ScanoutTarget::swap_rb(v);
            check(out[y*width*scale+x]==expected,"RGBA view scanout did not XOR-convert channels");
        }
    }
    clean={};check(!readers,"Clean RGBA view retained its reader");
    // Dirty tile arrives as BGRA from the CPU fallback table.
    const unsigned xx=8,yy=8;
    const std::uint16_t guest=0x2211u;std::memcpy(raw+std::size_t(yy)*stride+xx,&guest,2);
    const auto original=display.pixels(buffer);
    auto mixed=display.hires_compose(buffer,view);
    check(mixed && readers==1,"Dirty RGBA view compose missing");
    for(bool target_rgba:{false,true}){
        mixed({out.data(),width*scale,target_rgba});
        for(unsigned y=0;y<height*scale;++y)for(unsigned x=0;x<width*scale;++x){
            const unsigned sx=x/scale,sy=y/scale;
            const bool changed=sx<16&&sy<16;
            const auto v=samples[y*stride*scale+x];
            const auto c=original[sy*width+sx];
            const auto expected=changed?(target_rgba?kon::ScanoutTarget::swap_rb(c):c):(target_rgba==view.rgba?v:kon::ScanoutTarget::swap_rb(v));
            check(out[y*width*scale+x]==expected,"Mixed RGBA view scanout corrupted channels");
        }
    }
    mixed={};check(!readers,"Mixed RGBA view retained its reader");
}
int main(){try {
    check(kon::psp_pixel_bgra(0x001Fu,0)==0xFFFF0000u,"565 red conversion incorrect");
    check(kon::psp_pixel_bgra(0x07E0u,0)==0xFF00FF00u,"565 green conversion incorrect");
    check(kon::psp_pixel_bgra(0xFC00u,1)==0xFF0000FFu,"5551 blue conversion incorrect");
    check(kon::psp_pixel_bgra(0xFA32u,2)==0xFF2233AAu,"4444 conversion incorrect");
    check(kon::psp_pixel_bgra(0xAA332211u,3)==0xAA112233u,"RGBA/BGRA byte order incorrect");
    psprecomp::Runtime rt;kon::NativeDisplay display(rt.memory());
    check(display.set_mode(0,480,272)==0,"Screen mode failed");
    const auto first=0x04000000u,second=0x04088000u;
    rt.memory().store32(first,0xFF0000FFu);rt.memory().store32(second,0xFF00FF00u);
    check(display.set_buffer(first,512,3,0)==0 && display.pixels()[0]==0xFFFF0000u,"Current framebuffer not displayed");
    check(display.submitted_frames()==1,"An immediate presentation must count one submitted frame");
    check(display.set_buffer(second,512,3,1)==0 && display.buffer(0).address==first && display.buffer(1).address==second,"Pending swap was not deferred");
    display.update(16682);check(display.buffer(0).address==first,"Swap occurred before vblank");
    display.update(16684);check(display.buffer(0).address==second && display.pixels()[0]==0xFF00FF00u,"Swap failed at vblank");
    check(display.submitted_frames()==2,"A latched swap must count exactly one submitted frame");
    display.update(16684);display.update(16685);check(display.submitted_frames()==2,"Repeated scanout must not count as a new frame");
    display.update(1000000);check(display.fps_available() && display.measured_fps()==2.0,"Measured FPS counts repaints or misses original frames");
    check(display.until_next_vblank(16684)==16683,"Frame timing wrong");
    for(const auto now:{0ull,16682ull,16683ull,16684ull,1001000ull,1001001ull})for(unsigned count:{1u,2u,3u,60u,0x7FFFFFFFu}){
        const auto delay=display.until_vblank(now,count),due=now+delay;
        check(display.frame_count(due)>=display.frame_count(now)+count && display.frame_count(due-1)==display.frame_count(now)+count-1,"Multi-vblank deadline is not the requested exact boundary");
        if(count==1)check(delay==display.until_next_vblank(now),"Single/multiple vblank disagree");
    }
    for(const auto address:{0x04100000u,0x041FFFF0u})for(unsigned format=0;format<4;++format){
        const unsigned bytes=format==3?4u:2u;
        const auto last=address+(271u*512u+479u)*bytes;
        if(bytes==4){rt.memory().store32(address,0xAA332211u);rt.memory().store32(last,0x446655CCu);}
        else{rt.memory().store16(address,0xA321u);rt.memory().store16(last,0x4C56u);}
        check(display.set_buffer(address,512,format,0)==0,"Mirrored/padded scanout rejected");
        const auto pixels=display.pixels();
        check(pixels.front()==(kon::psp_pixel_bgra(bytes==4?0xAA332211u:0xA321u,format)|0xFF000000u) && pixels.back()==(kon::psp_pixel_bgra(bytes==4?0x446655CCu:0x4C56u,format)|0xFF000000u),"Scanout lost format, last-row pitch or VRAM mirror crossing");
    }
    check(display.set_buffer(first+1,512,3,0)!=0 && display.set_buffer(first,500,3,0)!=0,"Invalid buffers permitted");
    const auto frames=display.submitted_frames();
    check(display.set_buffer(0,512,3,0)==0 && display.pixels()[0]==0xFF000000u,"Display disable failed");
    display.update(50000);check(display.submitted_frames()==frames,"Disabled display or repeated refresh must not fabricate frames");
    check_composition(rt.memory());
    check_rgba_view_composition(rt.memory());
    std::cout<<"PASS: native pixel conversion, padded scanout, frozen tiles and vblank-latched swaps\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}

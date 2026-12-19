#include "native_vulkan_clear.hpp"
#include "native_vulkan_storage.hpp"
#include <iostream>
#include <stdexcept>

namespace {
constexpr unsigned side=16;
constexpr unsigned address=0x04000000;
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}

// A constant opaque tile exercises the actual shade, derive and BGRA kernels.
void record_tile(kon::NativeVulkanClear& gpu,unsigned addr,unsigned gray,unsigned stride=side){
    std::vector<std::uint32_t> pixels(std::size_t(side-1)*stride+side);
    std::array<std::uint32_t,32> p{};
    p[7]=p[8]=stride;p[9]=3;p[11]=2;p[23]=p[24]=side;p[28]=addr;p[29]=0x04100000;
    kon::NativeGpuRasterTriangle tile;
    tile.xy={0,0,512,0,0,512};
    tile.state={0,0,side,side,8|32|2|4,0xff000000u|gray*0x010101u,1,0};
    gpu.begin_batch();
    require(gpu.raster(pixels,{},{},{&tile,1},p).deferred,"Expected deferred tile");
}
kon::NativeHiresView draw(kon::NativeVulkanClear& gpu,unsigned addr,unsigned gray,unsigned stride=side){
    record_tile(gpu,addr,gray,stride);
    const auto batch=gpu.end_batch();
    const auto expected=0xff000000u|gray*0x010101u;
    require(!batch.color_span().empty() && (batch.color_span()[0]&0xffffffu)==(expected&0xffffffu),
            "Guest tile differs from the submitted color");
    auto view=gpu.hires_view(addr,stride);
    require(view && view.readers && view.scale==gpu.internal_scale() && view.stride==stride
            && view.width==side && view.rows==side,"Missing presentation image");
    const unsigned pitch=view.stride*view.scale;
    for(unsigned y=0;y<side*view.scale;++y)
        for(unsigned x=0;x<side*view.scale;++x)
            require(view.pixels[std::size_t(y)*pitch+x]==expected,"Presentation tile differs from the submitted color");
    return view;
}
void check_presentations(kon::NativeVulkanClear& gpu){
    gpu.note_display_address(address);
    gpu.note_display_address(address+0x10000);
    for(unsigned scale:{2u,3u,4u,2u}){
        require(gpu.set_internal_scale(scale) && !gpu.hires_view(address,side),"Scale change kept stale pixels");
        auto first=draw(gpu,address,17);
        ++*first.readers;
        auto second=draw(gpu,address,34);
        ++*second.readers;
        for(unsigned n=3;n<11;++n){
            draw(gpu,address,17*n);
            require(first.pixels[0]==0xff111111u && second.pixels[0]==0xff222222u,
                    "Presentation overwrote an image still being read");
        }
        --*first.readers;--*second.readers;
        draw(gpu,address+0x10000,221);
        const auto previous=gpu.hires_view(address,side);
        require(previous && previous.pixels[0]==0xffaaaaaau,"Other framebuffer took the latest image");
    }
    // Prepare a second framebuffer while a GPU submission owns a new image.
    record_tile(gpu,address,58);gpu.submit_batch();
    record_tile(gpu,address+0x10000,91);gpu.prepare_batch();
    gpu.collect_batch();gpu.end_batch();
    const auto a=gpu.hires_view(address,side),b=gpu.hires_view(address+0x10000,side);
    require(a && b && a.pixels[0]==0xff3a3a3au && b.pixels[0]==0xff5b5b5bu,
            "Early planning reused an image in flight");

    // Artificially hold every slot, even across a scale change. The original
    // must keep advancing, without exposing old or partially written samples.
    gpu.set_internal_scale(3);
    std::array<kon::NativeHiresView,kon::vulkan_storage::Layout::images> held;
    for(unsigned i=0;i<held.size();++i){
        held[i]=draw(gpu,address,10+i);
        ++*held[i].readers;
    }
    gpu.set_internal_scale(4);
    record_tile(gpu,address,77);
    const auto fallback=gpu.end_batch();
    require(!gpu.hires_view(address,side) && !fallback.color_span().empty() &&
            (fallback.color_span()[0]&0xffffffu)==0x4d4d4du,"Exhaustion did not fall back to original pixels");
    for(unsigned i=0;i<held.size();++i){
        require(held[i].pixels[0]==(0xff000000u|(10+i)*0x010101u),"Retained image changed during fallback");
        --*held[i].readers;
    }
    draw(gpu,address,81);
    require(gpu.set_internal_scale(1) && !gpu.hires_view(address,side),"1x exposed an enlarged image");

    // The same framebuffer address with another stride must not hide the
    // enlarged plane matching the presented buffer.
    gpu.set_internal_scale(2);
    draw(gpu,address,0x31,32);
    draw(gpu,address,0x62,side);
    const auto wide=gpu.hires_view(address,32),narrow=gpu.hires_view(address,side);
    require(wide && wide.stride==32 && wide.pixels[0]==0xff313131u,"Wide-stride enlarged plane was not returned");
    require(narrow && narrow.stride==side && narrow.pixels[0]==0xff626262u,"Narrow-stride enlarged plane was hidden by another stride");
    require(!gpu.hires_view(address,64),"Unknown stride returned an enlarged plane");
    require(gpu.set_internal_scale(1) && !gpu.hires_view(address,side),"1x exposed an enlarged image after stride check");
}
}
// Exercise real allocation of both descriptor sets. The ordinary CPU tests do
// not instantiate the device-local raster set and cannot detect pool exhaustion.
int main(int argc,char** argv){
    try{
        kon::NativeVulkanClear backend(false,true,argc>1?argv[1]:"");
        if(!backend.raster_supported())throw std::runtime_error("Raster backend unavailable");
        backend.set_fast_raster(true);
        check_presentations(backend);
        if(backend.exact_raster_supported()){
            backend.set_fast_raster(false);
            check_presentations(backend);
        }
        std::cout<<"PASS Vulkan storage, descriptor sets and retained scanouts at 2x/3x/4x: "<<backend.adapter()<<'\n';
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}

#include "native_vulkan_clear.hpp"
#include "native_vulkan_storage.hpp"
#include <iostream>
#include <stdexcept>

namespace {
constexpr unsigned side=16;
constexpr unsigned address=0x04000000;
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}

// A constant opaque tile exercises the actual shade, derive and BGRA kernels.
void record_tile(kon::NativeVulkanClear& gpu,unsigned addr,unsigned gray){
    std::array<std::uint32_t,side*side> pixels{};
    std::array<std::uint32_t,32> p{};
    p[7]=p[8]=side;p[9]=3;p[11]=2;p[23]=p[24]=side;p[28]=addr;p[29]=0x04100000;
    kon::NativeGpuRasterTriangle tile;
    tile.xy={0,0,512,0,0,512};
    tile.state={0,0,side,side,8|32|2|4,0xff000000u|gray*0x010101u,1,0};
    gpu.begin_batch();
    require(gpu.raster(pixels,{},{},{&tile,1},p).deferred,"Expected deferred tile");
}
kon::NativeHiresView draw(kon::NativeVulkanClear& gpu,unsigned addr,unsigned gray){
    record_tile(gpu,addr,gray);
    const auto batch=gpu.end_batch();
    const auto expected=0xff000000u|gray*0x010101u;
    require(batch.color_span().size()==side*side && (batch.color_span()[0]&0xffffffu)==(expected&0xffffffu),
            "Guest tile differs from the submitted color");
    auto view=gpu.hires_view(addr);
    require(view && view.readers && view.scale==gpu.internal_scale() && view.stride==side && view.rows==side,
            "Missing presentation image");
    for(unsigned i=0;i<side*side*view.scale*view.scale;++i)
        require(view.pixels[i]==expected,"Presentation tile differs from the submitted color");
    return view;
}
void check_presentations(kon::NativeVulkanClear& gpu){
    gpu.note_display_address(address);
    gpu.note_display_address(address+0x10000);
    for(unsigned scale:{2u,3u,4u,2u}){
        require(gpu.set_internal_scale(scale) && !gpu.hires_view(address),"Scale change kept stale pixels");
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
        const auto previous=gpu.hires_view(address);
        require(previous && previous.pixels[0]==0xffaaaaaau,"Other framebuffer took the latest image");
    }
    // Prepare a second framebuffer while a GPU submission owns a new image.
    record_tile(gpu,address,58);gpu.submit_batch();
    record_tile(gpu,address+0x10000,91);gpu.prepare_batch();
    gpu.collect_batch();gpu.end_batch();
    const auto a=gpu.hires_view(address),b=gpu.hires_view(address+0x10000);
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
    require(!gpu.hires_view(address) && !fallback.color_span().empty() &&
            (fallback.color_span()[0]&0xffffffu)==0x4d4d4du,"Exhaustion did not fall back to original pixels");
    for(unsigned i=0;i<held.size();++i){
        require(held[i].pixels[0]==(0xff000000u|(10+i)*0x010101u),"Retained image changed during fallback");
        --*held[i].readers;
    }
    draw(gpu,address,81);
    require(gpu.set_internal_scale(1) && !gpu.hires_view(address),"1x exposed an enlarged image");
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

// Compares the fast (32-bit) batch kernels at 1x with the CPU renderer. The
// fast path may round a texel differently, so the check is about coverage:
// every pixel the CPU paints must be painted, apart from a few on the edges.
// Some mobile drivers have miscompiled whole 8x8 groups of this kernel.
#include "native_renderer.hpp"
#include "native_vulkan_clear.hpp"
#include "native_draw_capture.hpp"
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

int main(int argc,char** argv){try{
    if(argc!=2)throw std::runtime_error("Usage: native_vulkan_fast_test directory-with-kondraw-files");
    kon::NativeVulkanClear backend;backend.set_fast_raster(true);
    unsigned captures=0,failures=0;
    for(const auto& file:std::filesystem::directory_iterator(argv[1])){
        if(file.path().extension()!=".kondraw")continue;
        for(const unsigned blended:{0u,1u}){
            psprecomp::GuestMemory cm,gm;
            const auto capture=kon::NativeDrawCapture::read(file.path(),cm);kon::NativeDrawCapture::read(file.path(),gm);
            const auto before=cm.vram_bytes();
            const std::vector<std::uint8_t> initial(before.begin(),before.end());
            kon::NativeRenderer cpu(cm,1),gpu(gm);gpu.set_gpu_raster(&backend);gpu.begin_gpu_batch();
            for(unsigned n=0;n<3;++n){
                auto a=capture.state;if(blended){a.registers[0x21]=1;a.registers[0xDF]=0x32;}
                auto b=a;
                if(!cpu.draw(a,capture.kind,capture.count) || !gpu.draw(b,capture.kind,capture.count))throw std::runtime_error("Draw rejected");
            }
            gpu.end_gpu_batch();
            std::size_t painted=0,missing=0,far_off=0;
            for(std::size_t n=0;n<initial.size();++n){
                const auto c=cm.vram_bytes()[n],g=gm.vram_bytes()[n];
                if(c==initial[n])continue;
                ++painted;missing+=g==initial[n];far_off+=std::abs(int(c)-int(g))>16;
                if(std::getenv("KON_FAST_DUMP") && std::abs(int(c)-int(g))>16 && far_off%997==1)std::cout<<std::hex<<n<<" init="<<unsigned(initial[n])<<" cpu="<<unsigned(c)<<" gpu="<<unsigned(g)<<std::dec<<'\n';
            }
            if(!painted)continue; // a capture whose state rejects every pixel
            const bool ok=missing*100<=painted && cpu.draw_covered_pixels && 
                std::llabs(static_cast<long long>(cpu.draw_covered_pixels)-static_cast<long long>(gpu.draw_covered_pixels))*100<=static_cast<long long>(cpu.draw_covered_pixels);
            std::cout<<(ok?"PASS ":"FAIL ")<<file.path().stem().string()<<(blended?" blended":"")<<" painted="<<painted<<" missing="<<missing<<" far="<<far_off
                     <<" covered_cpu="<<cpu.draw_covered_pixels<<" covered_gpu="<<gpu.draw_covered_pixels<<'\n';
            ++captures;failures+=!ok;
        }
    }
    if(!captures)throw std::runtime_error("No .kondraw captures found");
    return failures?1:0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 2;}}

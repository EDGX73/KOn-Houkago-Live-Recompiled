#include "native_renderer.hpp"
#include "native_renderer_state.hpp"
#include "native_video_settings.hpp"
#include "native_vulkan_storage.hpp"
#include <iostream>
#include <string>
#include <stdexcept>
void check(bool c,const char* message){if(!c)throw std::runtime_error(message);}
namespace {
struct DrawVerifier final:kon::NativeGpuRaster {
    std::size_t draws=0,triangles=0,encoded_words=0;
    void set_encoded_jobs(std::span<const std::uint32_t> words)override{encoded_words=words.size();}
    kon::NativeGpuRasterStats raster(std::span<std::uint32_t>,std::span<std::uint32_t>,
        std::span<const std::uint32_t>,std::span<const kon::NativeGpuRasterTriangle> jobs,
        const std::array<std::uint32_t,32>&)override{
        check(encoded_words==jobs.size()*kon::kFixedJobWords,"Draw lost its encoded geometry");
        check(jobs.front().xy[0]==0 && jobs.front().xy[1]==0,"Draw read overwritten vertex bytes");
        ++draws;triangles+=jobs.size();encoded_words=0;return {};
    }
};
void check_reused_draws(psprecomp::GuestMemory& memory){
    DrawVerifier backend;
    kon::NativeRenderer renderer(memory,1);
    renderer.set_gpu_raster(&backend);renderer.set_draw_queue(true);renderer.set_async(true);
    constexpr unsigned at=0x08840000;
    kon::GeState state;
    auto& r=state.registers;
    r[0x12]=0x800100;r[0x9d]=512;r[0xd2]=3;r[0x16]=r[0xd5]=(1u<<10u)|255u;
    for(unsigned i=0;i<256;++i){
        memory.store16(at+i*6,i/2);memory.store16(at+i*6+2,(i&1)*2);memory.store16(at+i*6+4,0);
    }
    // Run more than a full turn of the ring. At most 16 draws are live,
    // even though each slot will eventually see a large mesh.
    unsigned long long expected=0;
    for(unsigned i=0;i<4096;++i){
        const unsigned n=i<2048?256u:(i%3==0?4u:32u);
        state.vertex_address=at;
        check(renderer.draw(state,4,n) && state.vertex_address==at+n*6,"Failed to submit strip");
        memory.store16(at,200); // the worker must see the submitted snapshot
        if(i%16==15)renderer.drain();
        memory.store16(at,0);
        expected+=n-2;
    }
    const auto held=renderer.retained_draw_bytes();
    std::cout<<"retained_draw_bytes="<<held<<" draws="<<backend.draws<<" triangles="<<backend.triangles<<'\n';
    check(backend.draws==4096 && backend.triangles==expected,"Reusing buffers lost a draw or triangle");
    check(held<=16u*1024u*1024u,"Idle draw slots retained the largest mesh seen by every slot");
}
void check_pool_budget(psprecomp::GuestMemory& memory){
    DrawVerifier backend;
    kon::NativeRenderer renderer(memory,1);
    renderer.set_gpu_raster(&backend);renderer.set_draw_queue(true);renderer.set_async(true);
    constexpr unsigned at=0x08840000,max_n=1100;
    // Non-degenerate strip inside the viewport regardless of vertex count.
    for(unsigned i=0;i<max_n;++i){
        memory.store16(at+i*6,(i&1)*4);memory.store16(at+i*6+2,((i>>1)&1)*4);memory.store16(at+i*6+4,0);
    }
    kon::GeState state;
    auto& r=state.registers;
    r[0x12]=0x800100;r[0x9d]=512;r[0xd2]=3;r[0x16]=r[0xd5]=(1u<<10u)|255u;
    // Every storage class (9..16 up to 1025+) with many queued draws before
    // draining: the pool must stay within its shared per-class budgets and
    // still deliver every triangle unchanged.
    const unsigned counts[]{12,24,48,96,192,384,768,1100};
    unsigned long long expected=0;
    for(unsigned n:counts)for(unsigned j=0;j<96;++j){
        state.vertex_address=at;
        check(renderer.draw(state,4,n) && state.vertex_address==at+n*6,"Failed to submit pool budget strip");
        expected+=n-2;
    }
    renderer.drain();
    const auto held=renderer.retained_draw_bytes();
    std::cout<<"pool_budget_retained_bytes="<<held<<" draws="<<backend.draws<<" triangles="<<backend.triangles<<" expected="<<expected<<'\n';
    check(backend.draws==8*96 && backend.triangles==expected,"Pool budget test lost a draw or triangle");
    check(held<=16u*1024u*1024u,"Draw pool exceeded its 16 MiB budget");
}
void check_video_requests(){
    using kon::VideoRequest;
    VideoRequest out;
    check(!kon::take_video_request(out),"Empty video request queue reported a request");
    kon::request_video({0,0,-1,-1});
    check(!kon::take_video_request(out),"All-default video request was not ignored");
    kon::request_video({60,0,-1,-1});kon::request_video({0,2,-1,-1});
    check(kon::take_video_request(out) && out.fps==60 && out.scale==2 && out.fullscreen==-1 && out.show_fps==-1,"Partial video requests did not merge");
    check(!kon::take_video_request(out),"Taken video request was not cleared");
    kon::request_video({0,0,0,0});
    check(kon::take_video_request(out) && out.fullscreen==0 && out.show_fps==0 && out.fps==0 && out.scale==0,"Explicit disable flags were lost");
    kon::request_video({300,20,1,1});
    check(kon::take_video_request(out) && out.fps==255 && out.scale==15 && out.fullscreen==1 && out.show_fps==1,"Video request values were not clamped");
    kon::request_video({120,3,-1,-1});kon::request_video({0,0,1,-1});kon::request_video({0,0,-1,0});
    check(kon::take_video_request(out) && out.fps==120 && out.scale==3 && out.fullscreen==1 && out.show_fps==0,"Multiple pending video requests did not merge");
}
void check_clear_only_batch_merge(psprecomp::GuestMemory& memory){
    struct ClearMergeBackend final:kon::NativeGpuRaster {
        bool batch_open=false,batch_recording=false;
        unsigned batch_depths=0,submits=0,calls_in_open_batch=0;
        std::array<std::uint32_t,32> batch_parameters{};
        std::vector<unsigned> calls_per_submit;
        unsigned internal_scale()const override{return 4u;}
        void begin_batch()override{
            check(!batch_open,"Nested batch open");
            batch_open=true;batch_recording=false;batch_depths=0;calls_in_open_batch=0;
        }
        void submit_batch()override{
            if(calls_in_open_batch){++submits;calls_per_submit.push_back(calls_in_open_batch);}
            batch_open=false;batch_recording=false;batch_depths=0;calls_in_open_batch=0;
        }
        kon::NativeGpuRasterBatch end_batch()override{submit_batch();return collect_batch();}
        kon::NativeGpuRasterStats raster(std::span<std::uint32_t>,std::span<std::uint32_t> depths,
            std::span<const std::uint32_t>,std::span<const kon::NativeGpuRasterTriangle>,
            const std::array<std::uint32_t,32>& input)override{
            (void)take_clear_hint();
            check(batch_open,"Raster recorded without open batch");
            if(batch_recording){
                if(batch_depths==0 && !depths.empty()){batch_parameters[8]=input[8];batch_parameters[29]=input[29];}
                for(unsigned tag:{7u,8u,9u,28u,29u}){
                    if((tag==8u || tag==29u) && batch_depths==0 && depths.empty())continue;
                    check(batch_parameters[tag]==input[tag],"Merged batch changed framebuffer identity");
                }
            }else{
                batch_recording=true;batch_parameters=input;
            }
            batch_depths=std::max(batch_depths,unsigned(depths.size()));
            ++calls_in_open_batch;
            return {0,0,0,0,true};
        }
    } backend;
    kon::NativeRenderer renderer(memory,1);
    renderer.set_gpu_raster(&backend);
    constexpr std::uint32_t vertices=0x08860000u,frame=0x04000000u,depth=0x04100000u;
    const auto make_clear=[&](unsigned clear_reg,unsigned zstride,std::uint32_t zbuf){
        kon::GeState st;st.vertex_address=vertices;
        st.registers[0x12]=0x80011Cu;st.registers[0xD3]=clear_reg;
        st.registers[0x9C]=frame&0x1FFFF0u;st.registers[0x9D]=512u;
        st.registers[0x9E]=zbuf&0x1FFFF0u;st.registers[0x9F]=zstride;
        st.registers[0xD2]=0u;st.registers[0xD4]=0u;st.registers[0xD5]=(271u<<10u)|479u;
        memory.store32(vertices,0u);memory.store16(vertices+4u,0u);memory.store16(vertices+6u,0u);memory.store16(vertices+8u,0u);
        memory.store32(vertices+12u,0xFF000000u);memory.store16(vertices+16u,480u);memory.store16(vertices+18u,272u);memory.store16(vertices+20u,0xFFFFu);
        return st;
    };
    const auto make_draw=[&](bool depth_test,unsigned zstride,std::uint32_t zbuf){
        kon::GeState st;st.vertex_address=vertices;
        st.registers[0x12]=0x80011Cu;st.registers[0xD3]=0u;
        st.registers[0x9C]=frame&0x1FFFF0u;st.registers[0x9D]=512u;
        st.registers[0x9E]=zbuf&0x1FFFF0u;st.registers[0x9F]=zstride;
        st.registers[0xD2]=0u;st.registers[0x15]=st.registers[0xD4]=0u;st.registers[0x16]=st.registers[0xD5]=(271u<<10u)|479u;
        if(depth_test){st.registers[0x23]=1u;st.registers[0xDE]=4u;}
        const unsigned xy[3][2]={{0,0},{16,0},{0,16}};
        for(unsigned n=0;n<3;++n){
            const auto at=vertices+n*12u;
            memory.store32(at,0xFFFFFFFFu);memory.store16(at+4u,xy[n][0]);memory.store16(at+6u,xy[n][1]);memory.store16(at+8u,100u);
        }
        return st;
    };
    // (a1) Full color+depth clear stays open across submit_gpu_batch(false) and
    // merges with the next draw on the same framebuffer into a single submit.
    renderer.begin_gpu_batch();
    {auto clear=make_clear(0x701u,512u,depth);check(renderer.draw(clear,6,2),"Clear+depth batch start failed");}
    check(renderer.batch_clear_primitives==1u,"Full clear did not enter the open GPU batch");
    renderer.submit_gpu_batch(false);
    check(backend.submits==0u && backend.batch_open && backend.calls_in_open_batch==1u,"Clear-only batch was submitted early without force");
    {auto tri=make_draw(true,512u,depth);check(renderer.draw(tri,3,3),"Draw after clear failed");}
    renderer.submit_gpu_batch(false);
    check(backend.submits==1u && backend.calls_per_submit.size()==1u && backend.calls_per_submit[0]==2u,"Clear and scene draw did not merge into one submit");
    renderer.end_gpu_batch();
    check(backend.submits==1u,"end_gpu_batch emitted an unexpected extra submit");
    // (a2) Color-only clear adopts (zstride, depth) from the first depth draw.
    renderer.begin_gpu_batch();
    {auto clear=make_clear(0x301u,0u,frame);check(renderer.draw(clear,6,2),"Color-only clear batch start failed");}
    renderer.submit_gpu_batch(false);
    check(backend.submits==1u && backend.batch_open && backend.calls_in_open_batch==1u,"Color-only clear batch was submitted early");
    {auto tri=make_draw(true,512u,depth);check(renderer.draw(tri,3,3),"Depth draw after color-only clear failed");}
    renderer.submit_gpu_batch(false);
    check(backend.submits==2u && backend.calls_per_submit[1]==2u,"Color-only clear did not merge with depth draw");
    renderer.end_gpu_batch();
    check(backend.submits==2u,"end_gpu_batch emitted an unexpected extra submit after color-only merge");
    // (a3) Color-only clear followed by a non-depth draw and then a depth draw
    // with a different (zstride, depth) stays in one submit.
    renderer.begin_gpu_batch();
    {auto clear=make_clear(0x301u,0u,frame);check(renderer.draw(clear,6,2),"Color-only clear (2D+3D) failed");}
    renderer.submit_gpu_batch(false);
    {auto tri2d=make_draw(false,512u,depth);check(renderer.draw(tri2d,3,3),"2D draw after color-only clear failed");}
    {auto tri3d=make_draw(true,512u,depth);check(renderer.draw(tri3d,3,3),"3D draw after 2D draw failed");}
    renderer.submit_gpu_batch(false);
    check(backend.submits==3u && backend.calls_per_submit[2]==3u,"Color-only clear + 2D + 3D did not merge into one submit");
    renderer.end_gpu_batch();
    check(backend.submits==3u,"end_gpu_batch emitted an unexpected extra submit after 2D+3D merge");
    // (b1) Forced submit_gpu_batch(true) submits a clear-only batch.
    renderer.begin_gpu_batch();
    {auto clear=make_clear(0x701u,512u,depth);check(renderer.draw(clear,6,2),"Clear-only forced submit failed");}
    renderer.submit_gpu_batch(true);
    check(backend.submits==4u && backend.calls_per_submit[3]==1u,"submit_gpu_batch(true) did not submit clear-only batch");
    renderer.end_gpu_batch();
    check(backend.submits==4u,"end_gpu_batch duplicated forced clear submit");
    // (b2) end_gpu_batch() submits a clear-only batch.
    renderer.begin_gpu_batch();
    {auto clear=make_clear(0x701u,512u,depth);check(renderer.draw(clear,6,2),"Clear-only end_gpu_batch failed");}
    renderer.end_gpu_batch();
    check(backend.submits==5u && backend.calls_per_submit[4]==1u,"end_gpu_batch() did not submit clear-only batch");
}
}
int main(){try{
    // Independent endpoint/channel expectations for the captured song blend.
    check(kon::NativeBlend::supported(0xA2) && kon::NativeBlend::supported(0x32),"Observed blend rejected");
    check(!kon::NativeBlend::supported(0xA6) && !kon::NativeBlend::supported(0x600),"Unsupported blend accepted");
    check(kon::NativeBlend::apply(0xA2,0x000000FFu,0x00204060u,0,0xFFFFFFu)==0x00204060u,"Zero-alpha additive contribution changed destination");
    check(kon::NativeBlend::apply(0xA2,0xFF0000FFu,0x00204060u,0,0xFFFFFFu)==0x002040FFu,"Additive saturation or untouched channels failed");
    check(kon::NativeBlend::apply(0xA2,0x80402010u,0x00204060u,0,0xFFFFFFu)==0x00405068u,"Half-alpha additive colors failed");
    check(kon::NativeBlend::apply(0xAA,0xFFFFFFFFu,0x00FFFFFFu,0x102040u,0x403020u)==0x00505060u,"Fixed factors lost separate RGB channels");
    check(kon::NativeBlend::apply(0x1AA,0x00FFFFFFu,0x00FFFFFFu,0x102040u,0x403020u)==0x00000020u,"Subtract failed to clamp negative channels");
    check(kon::NativeBlend::apply(0x2AA,0x00FFFFFFu,0x00FFFFFFu,0x102040u,0x403020u)==0x00301000u,"Reverse subtract failed");
    check(kon::NativeBlend::apply(0x300,0x001060A0u,0x00403090u,0,0)==0x00103090u,"Minimum incorrectly applied factors");
    check(kon::NativeBlend::apply(0x400,0x001060A0u,0x00403090u,0,0)==0x004060A0u,"Maximum failed");
    check(kon::NativeBlend::apply(0x500,0x001060A0u,0x00403090u,0,0)==0x00303010u,"Absolute difference failed");
    // Every source alpha/channel, adversarial destination values and unrelated
    // RGB lanes verify packed products, truncation and additive saturation.
    for(unsigned alpha=0;alpha<256;++alpha)for(unsigned c=0;c<256;++c)for(unsigned d:{0u,1u,2u,15u,16u,31u,63u,127u,128u,191u,223u,253u,254u,255u}){
        const unsigned src=(alpha<<24u)|(c<<16u)|(((c*71u)&255u)<<8u)|((c*37u)&255u);
        const unsigned dst=((d*13u)&255u)<<16u|d<<8u|((d*19u)&255u);
        for(unsigned mode:{0x32u,0xA2u})check(kon::NativeBlend::apply(mode,src,dst,0,0xFFFFFFu)==kon::NativeBlend::apply_generic(mode,src,dst,0,0xFFFFFFu),"Packed common blend changed GE rounding or crossed channel lanes");
    }
    psprecomp::Runtime rt;auto& mem=rt.memory();kon::NativeRenderer draw(mem);kon::GeState s;
    // Fast and checked views must agree for unaligned little-endian access;
    // a view spanning the VRAM mirror boundary must retain wrapped accesses.
    for(unsigned base:{0x08880000u,0x041FFFF8u}){
        kon::NativeMemoryView view(mem,base,16,true),checked(mem,base,16,true,true);
        for(auto* region : {&view,&checked}){
            bool rejected=false;
            try{region->store32(13,0xdeadbeef);}catch(const std::out_of_range&){rejected=true;}
            check(rejected,"Drawing view wrote past its last byte");
            rejected=false;
            try{(void)region->load16(SIZE_MAX);}catch(const std::out_of_range&){rejected=true;}
            check(rejected,"Drawing view accepted a wrapped byte offset");
        }
        view.store32(1,0xA1B2C3D4u);view.store16(8,0x1234u);
        check(checked.load32(1)==0xA1B2C3D4u && checked.load16(8)==0x1234u,"Native view lost unaligned/mirrored bytes");
        checked.store32(10,0x31415926u);check(view.load32(10)==0x31415926u && mem.load32(base+10)==0x31415926u,"Native view bypassed memory aliases");
    }
    for(unsigned bytes:{2u,4u})for(bool checked:{false,true}){
        const auto at=0x08900100u;mem.store32(at-4,0xA5A5A5A5u);mem.store32(at+68,0x5A5A5A5Au);
        std::vector<std::uint32_t> source(17);for(unsigned n=0;n<source.size();++n)source[n]=0xFEDC1234u+n*0x10005u;
        kon::NativeMemoryView packed(mem,at,source.size()*bytes,true,checked);packed.write_words(source,bytes);
        std::vector<std::uint32_t> copy;packed.read_words(copy,bytes);
        for(unsigned n=0;n<copy.size();++n)check(copy[n]==(source[n]&(bytes==2?0xFFFFu:0xFFFFFFFFu)),"Packed GPU transfer changed words");
        check(mem.load32(at-4)==0xA5A5A5A5u && mem.load32(at+68)==0x5A5A5A5Au,"Packed transfer touched guards");
        bool invalid=false;try{packed.write_words(std::vector<std::uint32_t>(18),bytes);}catch(const std::invalid_argument&){invalid=true;}check(invalid,"Packed transfer accepted an oversized source");
    }
    bool invalid_view=false;try{kon::NativeMemoryView invalid(mem,0x09FFFFFEu,4,true);}catch(const std::exception&){invalid_view=true;}
    check(invalid_view,"Native view accepted an unmapped range");
    constexpr std::uint32_t vertices=0x08810000u,frame=0x04000000u,depth=0x04100000u;
    {
        kon::GeState effect;
        effect.vertex_address=vertices;effect.registers[0x12]=0x1280011Au;
        effect.registers[0x1E]=1;effect.registers[0xC3]=5;effect.registers[0xB8]=0x607;
        for(unsigned n=0;n<4;++n){
            mem.store16(vertices+n*12,n<2?202:254);
            mem.store16(vertices+n*12+2,n%2?202:150);
        }
        check(draw.stale_judgement_quad(effect,4,4),"Stale note UVs on the judgement atlas");
        effect.registers[0xB8]=0x909;
        check(!draw.stale_judgement_quad(effect,4,4),"Note texture must retain its UVs");
        effect.registers[0xB8]=0x607;
        mem.store16(vertices,127);
        check(!draw.stale_judgement_quad(effect,4,4),"Partial overlap or single-axis wrapping must be preserved");
        mem.store16(vertices,202);
        check(draw.draw(effect,4,4) && effect.vertex_address==vertices+48,"Rejected quad must consume its vertices");
        effect.vertex_address=vertices;
        for(unsigned n=0;n<4;++n){
            mem.store16(vertices+n*12,n<2?0:128);
            mem.store16(vertices+n*12+2,n%2?128:0);
        }
        check(draw.stale_judgement_quad(effect,4,4),"Repeated full judgement atlas");
        for(unsigned n=0;n<4;++n)mem.store16(vertices+n*12+2,n%2?64:0);
        check(!draw.stale_judgement_quad(effect,4,4),"A whole page must remain valid");
    }
    s.vertex_address=vertices;s.registers[0x12]=0x1280011Cu;s.registers[0xD3]=0xD3000701u;
    s.registers[0x9D]=0x9D000200u;s.registers[0x9E]=0x9E100000u;s.registers[0x9F]=0x9F000200u;
    s.registers[0xD2]=0xD2000003u;s.registers[0xD4]=0xD4000000u;s.registers[0xD5]=0xD5043DDFu;
    mem.store32(vertices,0);mem.store16(vertices+4,10);mem.store16(vertices+6,20);
    mem.store32(vertices+12,0xAB563412u);mem.store16(vertices+16,14);mem.store16(vertices+18,23);mem.store16(vertices+20,0x1357u);
    check(draw.draw(s,6,2) && s.vertex_address==vertices+24,"Clear did not consume actual vertices");
    check(mem.load32(frame+(20*512+10)*4)==0xAB563412u && mem.load16(depth+(22*512+13)*2)==0x1357u,"Clear color/depth incorrect");
    check(mem.load32(frame+(20*512+9)*4)==0 && mem.load32(frame+(23*512+10)*4)==0 && draw.clear_pixels==12,"Clear rectangle leaked outside edges");
    // Color-only clear must retain destination alpha, with the scissor applied.
    mem.store32(frame+(20*512+10)*4,0xEE000000u);s.vertex_address=vertices;s.registers[0xD3]=0xD3000101u;s.registers[0xD5]=(20u<<10u)|10u;
    check(draw.draw(s,6,2) && mem.load32(frame+(20*512+10)*4)==0xEE563412u,"Clear masks/scissor lost destination alpha");
    check(mem.load32(frame+(20*512+11)*4)==0xAB563412u,"Scissor leaked");
    for(unsigned format=0;format<3;format++){
        s.vertex_address=vertices;s.registers[0xD2]=format;s.registers[0xD3]=0x701;
        check(draw.draw(s,6,2),"16-bit clear rejected");
        const std::uint16_t expected[]={0x51A2u,0xA8C2u,0xA531u};
        check(mem.load16(frame+(20*512+10)*2)==expected[format],"16-bit channel packing incorrect");
    }
    s.vertex_address=vertices;s.registers[0xD3]=0;check(!draw.draw(s,6,2),"Unsupported ordinary sprite fabricated success");
    s.registers[0xD3]=0x701;check(!draw.draw(s,3,3),"Unsupported triangle fabricated success");
    s={};s.vertex_address=vertices;s.registers[0x12]=0x80011C;s.registers[0x9D]=512;s.registers[0x9E]=0x100000;s.registers[0x9F]=512;
    s.registers[0xD2]=3;s.registers[0x16]=s.registers[0xD5]=(3u<<10u)|3u;
    s.registers[0x21]=1;s.registers[0xDF]=0x32;s.registers[0x22]=1;s.registers[0xDB]=0xFF0006;
    s.registers[0x23]=1;s.registers[0xDE]=4;s.registers[0x1D]=1;s.registers[0x9B]=0;
    for(unsigned n=0;n<4;++n){const auto address=vertices+n*12u;mem.store32(address,0xA9000000u);mem.store16(address+4,(n/2)*4);mem.store16(address+6,(n%2)*4);mem.store16(address+8,100);}
    for(unsigned y=0;y<4;++y)for(unsigned x=0;x<4;++x){mem.store32(frame+(y*512+x)*4,0xEEFFFFFFu);mem.store16(depth+(y*512+x)*2,200);}
    check(draw.draw(s,4,4) && draw.draw_pixels==16 && s.vertex_address==vertices+48,"Triangle strip coverage, culling or vertex consumption failed");
    for(unsigned y=0;y<4;++y)for(unsigned x=0;x<4;++x){check(mem.load32(frame+(y*512+x)*4)==0xEE565656u,"Shared edge was blended twice, RGB blend or preserved stencil failed");check(mem.load16(depth+(y*512+x)*2)==100,"Triangle depth write lost");}
    s.vertex_address=vertices;s.registers[0x9B]=1;check(draw.draw(s,4,4) && draw.draw_pixels==16,"Opposite winding was not culled");
    s.vertex_address=vertices;s.registers[0x9B]=0;check(draw.draw(s,4,4) && draw.draw_pixels==16,"Failed depth comparison drew pixels");
    s.vertex_address=vertices;s.registers[0xDE]=1;s.registers[0xE7]=1;s.registers[0xD4]=(1u<<10u)|1u;s.registers[0xD5]=(2u<<10u)|2u;
    check(draw.draw(s,4,4) && draw.draw_pixels==20,"Triangle scissor leaked");
    s.vertex_address=vertices;s.registers[0xDB]=0xFFAA06;check(draw.draw(s,4,4) && draw.draw_pixels==20,"Rejected alpha wrote pixels");
    s.vertex_address=vertices;s.registers[0x1E]=1;check(!draw.draw(s,4,4) && s.vertex_address==vertices,"Unsupported texture silently drew an untextured primitive");
    // Independent winding contract: a right/down triangle has positive cross
    // product in screen coordinates and must survive GE CULL=1 (GU_CW).
    s.registers[0x1E]=s.registers[0x21]=s.registers[0x22]=s.registers[0x23]=0;
    s.registers[0xD4]=0;s.registers[0xD5]=(3u<<10u)|3u;s.registers[0x9B]=1;
    const unsigned xy[3][2]={{0,0},{4,0},{0,4}};
    for(unsigned n=0;n<3;++n){mem.store32(vertices+n*12u,0xFFFFFFFFu);mem.store16(vertices+n*12u+4,xy[n][0]);mem.store16(vertices+n*12u+6,xy[n][1]);}
    auto before=draw.draw_pixels;s.vertex_address=vertices;
    check(draw.draw(s,3,3) && draw.draw_pixels>before,"GE CULL=1 rejected positive screen winding");
    before=draw.draw_pixels;s.vertex_address=vertices;s.registers[0x9B]=0;
    check(draw.draw(s,3,3) && draw.draw_pixels==before,"GE CULL=0 retained positive screen winding");
    s.vertex_address=vertices;s.registers[0x1D]=0;
    check(draw.draw(s,3,3) && draw.draw_pixels>before,"Disabled culling still discarded winding");
    // Captured additive mode must flow through real packing/masking/depth writes.
    s.registers[0x21]=1;s.registers[0xDF]=0xA2;s.registers[0xE1]=0xFFFFFF;
    s.registers[0x23]=1;s.registers[0xDE]=1;s.registers[0xE7]=0;
    s.registers[0xD2]=3;s.registers[0xE8]=0xFF;
    for(unsigned n=0;n<3;++n)mem.store32(vertices+n*12u,0x80402010u);
    mem.store32(frame,0xEE204060u);mem.store16(depth,200);s.vertex_address=vertices;
    check(draw.draw(s,3,3) && mem.load32(frame)==0xEE405060u && mem.load16(depth)==100,"Additive blend lost RGB mask, stencil or depth output");
    s.registers[0xE8]=0;
    for(unsigned n=0;n<3;++n)mem.store32(vertices+n*12u,0xFF0000FFu);
    for(unsigned format:{0u,2u}){
        s.registers[0xD2]=format;mem.store16(frame,format==0?0x220Cu:0xA246u);s.vertex_address=vertices;
        check(draw.draw(s,3,3) && mem.load16(frame)==(format==0?0x221Fu:0xA24Fu),"Additive RGB565/4444 packing or preserved stencil failed");
    }
    // Renderer name published to Android (kon_renderer_name): "unknown" before
    // the backend is chosen, then the same strings as native_renderer=….
    check(std::string(kon::renderer_name())=="unknown","Renderer name must start as unknown");
    kon::set_renderer_kind(kon::RendererKind::Cpu);check(std::string(kon::renderer_name())=="cpu","CPU renderer name");
    kon::set_renderer_kind(kon::RendererKind::Vulkan);check(std::string(kon::renderer_name())=="vulkan","Vulkan renderer name");
    kon::set_renderer_kind(kon::RendererKind::VulkanResident);check(std::string(kon::renderer_name())=="vulkan_resident","Resident Vulkan renderer name");
    check(kon::renderer_name()==kon::renderer_name(),"Renderer name pointer must be static");
    // Vulkan storage chunking: a descriptor maps at most 128 MiB, so the state
    // splits at kChunkWords. The boundary word belongs to the next chunk, and a
    // word never straddles two chunks (each is 32-bit, the unit of access).
    using namespace kon::vulkan_storage;
    check(chunk_of(kChunkWords-1)==0 && offset_in_chunk(kChunkWords-1)==kChunkWords-1,"Last word of a chunk belongs to it");
    check(chunk_of(kChunkWords)==1 && offset_in_chunk(kChunkWords)==0 && chunk_of(2u*kChunkWords)==2,"Chunk boundary is off by one");
    check(chunk_of(0)==0 && offset_in_chunk(0)==0,"First word is not chunk 0 offset 0");
    for(bool mobile:{false,true}){
        const Layout layout(mobile);
        check(layout.fits_shaders() && chunk_count(layout.raster_words)==2,"Raster storage must fit in two ranges");
        check(chunk_words(layout.raster_words,0)==kChunkWords &&
              chunk_words(layout.raster_words,1)==layout.raster_words-kChunkWords &&
              chunk_words(layout.raster_words,2)==0,"Raster descriptors do not cover exactly the working set");
        check(layout.host_words-layout.raster_words==Layout::scanout_words &&
              chunk_count(Layout::scanout_words)==1,"Scanouts need a separate bounded host range");
        constexpr unsigned mib=1024u*1024u;
        check(layout.host_words*4u==(mobile?230u:294u)*mib &&
              layout.raster_words*4u==(mobile?162u:226u)*mib,"Unexpected storage budget");
    }
    check(chunk_offset_aligned(1,256) && chunk_offset_aligned(2,4096) && !chunk_offset_aligned(1,268435456),"Chunk offsets do not respect minStorageBufferOffsetAlignment");
    check_clear_only_batch_merge(mem);
    check_video_requests();
    check_reused_draws(mem);
    check_pool_budget(mem);
    std::cout<<"PASS: clear formats/masks, flat triangle strips, shared-edge coverage, blend/stencil, culling, alpha/depth and scissor, renderer name, storage chunks, queued draw reuse\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}

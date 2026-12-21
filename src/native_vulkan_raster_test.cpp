#include "native_renderer.hpp"
#include "native_vulkan_clear.hpp"
#include "native_draw_capture.hpp"
#include <iostream>
#include <fstream>
#include <cstring>
#include <chrono>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstdint>
#include <vector>
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
struct FailingRaster:kon::NativeGpuRaster {
 kon::NativeGpuRasterStats raster(std::span<std::uint32_t> color,std::span<std::uint32_t>,std::span<const std::uint32_t>,std::span<const kon::NativeGpuRasterTriangle>,const std::array<std::uint32_t,32>&)override{color[0]^=~0u;throw std::runtime_error("Injected GPU failure before commit");}
};
namespace {
// Synthetic 4x segmented-batch regression fixture. All rectangles use integer
// pixel edges and constant attributes, so an independent per-pixel CPU model
// defines the exact 565 colors, depths and counters for the enlarged plane.
constexpr unsigned kSegStride=512u,kSegRows=272u;
constexpr std::uint32_t kSegFrame=0x04000000u,kSegDepth=0x04100000u;

std::uint32_t seg_decode565(std::uint32_t c){
 const unsigned r=c&31u,g=(c>>5)&63u,b=(c>>11)&31u;
 return ((r<<3u)|(r>>2u))|((((g<<2u)|(g>>4u))<<8u))|((((b<<3u)|(b>>2u))<<16u))|0xFF000000u;
}
std::uint32_t seg_pack565(std::uint32_t c){
 return ((c&255u)>>3u)|((((c>>8u)&255u)>>2u)<<5u)|((((c>>16u)&255u)>>3u)<<11u);
}
std::uint32_t seg_blend32(std::uint32_t source,std::uint32_t destination565){
 return seg_pack565(kon::NativeBlend::apply(0x32u,source,seg_decode565(destination565),0u,0u));
}
std::uint32_t seg_blend_a2(std::uint32_t source,std::uint32_t destination565,std::uint32_t fix_b=0xFFFFFFu){
 return seg_pack565(kon::NativeBlend::apply(0xA2u,source,seg_decode565(destination565),0u,fix_b));
}
std::uint32_t seg_blend_aa(std::uint32_t source,std::uint32_t destination565,std::uint32_t fix_a,std::uint32_t fix_b){
 return seg_pack565(kon::NativeBlend::apply(0xAAu,source,seg_decode565(destination565),fix_a,fix_b));
}
bool seg_compare(unsigned function,unsigned value,unsigned reference){
 switch(function&7u){case 0:return false;case 1:return true;case 2:return value==reference;case 3:return value!=reference;case 4:return value<reference;case 5:return value<=reference;case 6:return value>reference;default:return value>=reference;}
}
std::array<kon::NativeGpuRasterTriangle,2> seg_rect_jobs(unsigned left,unsigned top,unsigned right,unsigned bottom,std::uint32_t flat_color,double z){
 const int gx0=int(left*16u),gy0=int(top*16u),gx1=int(right*16u),gy1=int(bottom*16u);
 const auto make=[&](int x0,int y0,int x1,int y1,int x2,int y2){
  kon::NativeGpuRasterTriangle job;
  job.xy={x0,y0,x1,y1,x2,y2};
  for(unsigned v=0;v<3;++v){auto* a=&job.attributes[v*8];a[0]=double(flat_color&255u);a[1]=double((flat_color>>8u)&255u);a[2]=double((flat_color>>16u)&255u);a[3]=double(flat_color>>24u);a[4]=0.5;a[5]=0.5;a[6]=1.0;a[7]=z;}
  unsigned edges=0;
  for(unsigned e=0;e<3;++e){
   const unsigned a=e*2u,c=((e+1u)%3u)*2u;
   if(job.xy[c+1u]<job.xy[a+1u] || (job.xy[c+1u]==job.xy[a+1u] && job.xy[c]>job.xy[a]))edges|=8u<<e;
  }
  // Constant color, constant depth, nearest sampling and inclusive edges.
  job.state={left,top,right,bottom,2u|4u|edges,flat_color,1u,0u};
  return job;
 };
 return {make(gx0,gy0,gx1,gy0,gx1,gy1),make(gx0,gy0,gx1,gy1,gx0,gy1)};
}
struct SegDraw {
 unsigned cls,left,top,right,bottom,rflags;
 std::uint32_t texel,alpha_reg,depth_reg,blend_reg,fix_a,fix_b;
 double z;
};
void seg_record_draw(kon::NativeVulkanClear& backend,std::vector<std::uint32_t>& colors,std::vector<std::uint32_t>& depths,const SegDraw& d){
 std::array<std::uint32_t,32> p{};
 p[7]=kSegStride;p[8]=kSegStride;p[9]=0u;p[10]=0u;p[11]=d.rflags;
 p[12]=d.alpha_reg;p[13]=d.depth_reg;p[14]=d.blend_reg;p[15]=d.fix_a;p[16]=d.fix_b;
 p[17]=0x100u;p[18]=1u;p[19]=1u;p[20]=0u;
 p[21]=d.left;p[22]=d.top;p[23]=d.right;p[24]=d.bottom;
 p[28]=kSegFrame;p[29]=kSegDepth;p[30]=0u;
 const std::array<std::uint32_t,1> texture{d.texel};
 const std::span<const std::uint32_t> texels=(d.rflags&1u)?std::span<const std::uint32_t>(texture):std::span<const std::uint32_t>{};
 const auto jobs=seg_rect_jobs(d.left,d.top,d.right,d.bottom,0xFFFFFFFFu,d.z);
 const auto stats=backend.raster(colors,depths,texels,jobs,p);
 require(stats.deferred,"4x segmented regression draw was not deferred");
}
std::uint32_t seg_view_word(std::uint32_t color565,bool rgba){
 const std::uint32_t decoded=seg_decode565(color565);
 if(rgba)return decoded|0xFF000000u;
 // Windows presentation stores BGRA bytes: red in bits 16..23, blue in 0..7.
 return 0xFF000000u|((decoded>>16u)&255u)|(decoded&0xFF00u)|((decoded&255u)<<16u);
}
// The same segmented jobs with a linear UV span across the rectangle. With
// u_max=width/2, v_max=height/2, every 4x sample lands on an odd sixteenth of
// a texel: the fixed-point bilinear weights are unambiguous and exactly match
// the PSP 1/16 truncation model below. The positive 1/64-texel bias keeps the
// continuous 1x position a quarter of a 1/16-texel step above an integer floor,
// so float interpolation cannot round down to the previous texel while every
// truncated 1x and 4x sample weight stays identical to the unbiased model.
constexpr double kSegUvBias=1.0/64.0;
std::array<kon::NativeGpuRasterTriangle,2> seg_uv_rect_jobs(unsigned left,unsigned top,unsigned right,unsigned bottom,double u_max,double v_max,double z,bool linear){
 const int gx0=int(left*16u),gy0=int(top*16u),gx1=int(right*16u),gy1=int(bottom*16u);
 const auto make=[&](int x0,int y0,int x1,int y1,int x2,int y2,double ua,double va,double ub,double vb,double uc,double vc){
  kon::NativeGpuRasterTriangle job;
  job.xy={x0,y0,x1,y1,x2,y2};
  const double uv[3][2]={{ua,va},{ub,vb},{uc,vc}};
  for(unsigned v=0;v<3;++v){
   auto* a=&job.attributes[v*8];
   a[0]=255.0;a[1]=255.0;a[2]=255.0;a[3]=255.0;
   a[4]=uv[v][0]+kSegUvBias;a[5]=uv[v][1]+kSegUvBias;a[6]=1.0;a[7]=z;
  }
  unsigned edges=0;
  for(unsigned e=0;e<3;++e){
   const unsigned a=e*2u,c=((e+1u)%3u)*2u;
   if(job.xy[c+1u]<job.xy[a+1u] || (job.xy[c+1u]==job.xy[a+1u] && job.xy[c]>job.xy[a]))edges|=8u<<e;
  }
  // Constant white color, flat depth and unbiased scene edges; bit0 selects
  // linear texture filtering.
  job.state={left,top,right,bottom,(linear?1u:0u)|2u|4u|edges,0xFFFFFFFFu,1u,0u};
  return job;
 };
 return {make(gx0,gy0,gx1,gy0,gx1,gy1,0.0,0.0,u_max,0.0,u_max,v_max),
         make(gx0,gy0,gx1,gy1,gx0,gy1,0.0,0.0,u_max,v_max,0.0,v_max)};
}
int seg_floor_div16(int value){int q=value/16;if(value%16<0)--q;return q;}
unsigned seg_floor_mod16(int value){int r=value%16;if(r<0)r+=16;return unsigned(r);}
int seg_wrap_tex(int value,unsigned size){return int(unsigned(value)&(size-1u));}
std::uint32_t seg_tex_lerp(std::uint32_t a,std::uint32_t b,unsigned f){
 std::uint32_t result=0;
 for(unsigned shift=0;shift<32u;shift+=8u){
  const unsigned ca=(a>>shift)&255u,cb=(b>>shift)&255u;
  result|=(((ca*(16u-f)+cb*f)>>4u)&255u)<<shift;
 }
 return result;
}
// Independent PSP texture sampler for the supplied original texture: nearest
// lookup or bilinear with 1/16 weights truncated after each axis.
std::uint32_t seg_sample_tex(const std::vector<std::uint32_t>& texture,unsigned tw,unsigned th,int u16,int v16,bool linear){
 if(!linear){
  const int ix=seg_wrap_tex(seg_floor_div16(u16),tw),iy=seg_wrap_tex(seg_floor_div16(v16),th);
  return texture[std::size_t(iy)*tw+ix];
 }
 const int x=seg_floor_div16(u16-8),y=seg_floor_div16(v16-8);
 const unsigned fu=seg_floor_mod16(u16-8),fv=seg_floor_mod16(v16-8);
 const int x0=seg_wrap_tex(x,tw),x1=seg_wrap_tex(x+1,tw),y0=seg_wrap_tex(y,th),y1=seg_wrap_tex(y+1,th);
 const std::uint32_t t0=texture[std::size_t(y0)*tw+x0],t1=texture[std::size_t(y0)*tw+x1];
 const std::uint32_t t2=texture[std::size_t(y1)*tw+x0],t3=texture[std::size_t(y1)*tw+x1];
 return seg_tex_lerp(seg_tex_lerp(t0,t1,fu),seg_tex_lerp(t2,t3,fu),fv);
}
struct SegHdDraw {
 unsigned cls,left,top,right,bottom,rflags;
 bool linear;
 unsigned alpha_reg,depth_reg,blend_reg,fix_a,fix_b;
 double z;
 unsigned tw,th;
 std::vector<std::uint32_t> texture;
 std::uint32_t frame=0x04200000u,depth=0x04300000u;
 std::uint32_t flat_color=0xFFFFFFFFu;
};
void seg_record_hd_draw(kon::NativeVulkanClear& backend,std::vector<std::uint32_t>& colors,std::vector<std::uint32_t>& depths,const SegHdDraw& d){
 const bool textured=(d.rflags&1u)!=0u;
 std::array<std::uint32_t,32> p{};
 p[7]=kSegStride;p[8]=kSegStride;p[9]=0u;p[10]=0u;p[11]=d.rflags;
 p[12]=d.alpha_reg;p[13]=d.depth_reg;p[14]=d.blend_reg;p[15]=d.fix_a;p[16]=d.fix_b;
 p[17]=0x100u;p[18]=textured?d.tw:0u;p[19]=textured?d.th:0u;p[20]=0u;
 p[21]=d.left;p[22]=d.top;p[23]=d.right;p[24]=d.bottom;
 p[28]=d.frame;p[29]=d.depth;p[30]=0u;
 const double u_max=0.5*double(d.right-d.left),v_max=0.5*double(d.bottom-d.top);
 const auto jobs=textured?seg_uv_rect_jobs(d.left,d.top,d.right,d.bottom,u_max,v_max,d.z,d.linear)
                         :seg_rect_jobs(d.left,d.top,d.right,d.bottom,d.flat_color,d.z);
 const std::span<const std::uint32_t> texels=textured?std::span<const std::uint32_t>(d.texture):std::span<const std::uint32_t>{};
 const auto stats=backend.raster(colors,depths,texels,jobs,p);
 require(stats.deferred,"4x segmented HD regression draw was not deferred");
}
}
int main(int argc,char** argv){try{
 if(argc!=3)throw std::runtime_error("Usage: native_vulkan_raster_test project-root verification.json");
 const std::filesystem::path root=argv[1];kon::NativeVulkanClear backend;require(backend.raster_supported(),"Exact GPU raster unavailable");
 const bool exact_displayed=std::getenv("KON_EXACT_DISPLAYED")!=nullptr;
 unsigned comparisons=0;std::uint64_t covered=0,drawn=0;
 unsigned segmented_cases=0,segmented_dispatches=0,segmented_barriers=0;
 for(const char* name:{"native_actual_small_quad_en","native_song_stage_main_textured_en","native_first_song_blend_pending_en","native_pending_draw_en","native_song_eye_plane_pending_en"}){
  const auto path=root/"analysis"/(std::string(name)+".kondraw");if(!std::filesystem::exists(path))continue;
  for(unsigned variation=0;variation<30;++variation){
   psprecomp::GuestMemory cm,gm;const auto capture=kon::NativeDrawCapture::read(path,cm);kon::NativeDrawCapture::read(path,gm);
   auto state=capture.state;auto& r=state.registers;
   if(variation>=1 && variation<=4)r[0xD2]=variation-1;
   if(variation==5)r[0xC6]=0;
   if(variation==6)r[0xC6]=0x101;
   if(variation==7)r[0xC7]=0x101;
   if(variation==8)r[0xC7]=0;
   if(variation==9)r[0xC9]=0x100;
   if(variation==10)r[0xC9]=0x103;
   if(variation==11)r[0xC9]|=0x10000;
   if(variation==12){r[0x21]=1;r[0xDF]=0x32;}
   if(variation==13){r[0x21]=1;r[0xDF]=0xA2;r[0xE1]=0xFFFFFF;}
   if(variation>=14 && variation<=21){r[0x22]=1;r[0xDB]=0xFF8000|(variation-14);}
   if(variation>=22){r[0x23]=1;r[0xDE]=variation-22;}
   kon::NativeRenderer cpu(cm,1),gpu(gm,4);gpu.set_gpu_raster(&backend);auto other=state;
   const auto before=backend.raster_submissions();
   require(cpu.draw(other,capture.kind,capture.count),"CPU reference rejected captured draw");
   require(gpu.draw(state,capture.kind,capture.count),"GPU rejected captured draw");
   if(std::memcmp(cm.vram_bytes().data(),gm.vram_bytes().data(),cm.vram_bytes().size())){
    const auto a=cm.vram_bytes(),b=gm.vram_bytes();unsigned count=0;for(std::size_t n=0;n<a.size();++n)if(a[n]!=b[n]){if(count++<8)std::cerr<<"different byte="<<n<<" cpu="<<unsigned(a[n])<<" gpu="<<unsigned(b[n])<<'\n';}
    std::cerr<<"capture="<<name<<" variation="<<variation<<" differing_bytes="<<count<<'\n';throw std::runtime_error("GPU raster changed full VRAM");
   }
   require(cpu.draw_pixels==gpu.draw_pixels && cpu.draw_covered_pixels==gpu.draw_covered_pixels && cpu.alpha_rejected_pixels==gpu.alpha_rejected_pixels && cpu.depth_rejected_pixels==gpu.depth_rejected_pixels,"GPU diagnostic counters differ");
   require(state.vertex_address==other.vertex_address,"GPU vertex consumption differs");
   if(backend.raster_submissions()==before && cpu.draw_covered_pixels){std::cerr<<"CPU coherency fallback: capture="<<name<<" variation="<<variation<<'\n';require(variation!=0,"Original captured draw remained on CPU");}
   if(variation==0){const auto out=root/"analysis"/(std::string("native_gpu_raster_exact_")+name+".vram.bin");std::ofstream stream(out,std::ios::binary);stream.write(reinterpret_cast<const char*>(gm.vram_bytes().data()),gm.vram_bytes().size());}
   ++comparisons;covered+=gpu.draw_covered_pixels;drawn+=gpu.draw_pixels;
  }
  std::cout<<"Exact GPU captured draw: "<<name<<" (30 variations)\n";
 }
 // Batched blending must observe every previous draw while guest VRAM stays
 // unpublished until the complete batch succeeds.
 {
  psprecomp::GuestMemory cm,gm;const auto capture=kon::NativeDrawCapture::read(root/"analysis/native_actual_small_quad_en.kondraw",cm);kon::NativeDrawCapture::read(root/"analysis/native_actual_small_quad_en.kondraw",gm);
  const std::vector<std::uint8_t> initial(gm.vram_bytes().begin(),gm.vram_bytes().end());kon::NativeFrameStream stream(gm);kon::NativeRenderer cpu(cm,1),gpu(gm);gpu.set_frame_stream(&stream);gpu.set_gpu_raster(&backend);gpu.begin_gpu_batch();const auto before=backend.raster_submissions();
  for(unsigned n=0;n<24;++n){
   // A persistent decoded texture must notice changes to source and loaded CLUT.
   if(n==8){const auto& r=capture.state.registers;const auto at=(r[0xA0]&0xFFFFF0u)|((r[0xA8]<<8u)&0x0F000000u);cm.store8(at,cm.load8(at)^0x11u);gm.store8(at,gm.load8(at)^0x11u);}
   auto state=capture.state;if(n>=16)state.clut[0]^=0x55u;state.registers[0x21]=1;state.registers[0xDF]=0x32;state.registers[0xC9]=n&1?0x103:0x100;auto other=state;require(cpu.draw(other,capture.kind,capture.count) && gpu.draw(state,capture.kind,capture.count),"Batch draw rejected");}
  require(std::equal(initial.begin(),initial.end(),gm.vram_bytes().begin()),"Batch published unfinished pixels");gpu.end_gpu_batch();
  require(backend.raster_submissions()==before+1,"Batch still submitted once per draw");
  require(std::memcmp(cm.vram_bytes().data(),gm.vram_bytes().data(),cm.vram_bytes().size())==0,"Batch changed overlapping blend order");
  require(cpu.draw_pixels==gpu.draw_pixels && cpu.draw_covered_pixels==gpu.draw_covered_pixels,"Batch lost actual GPU counters");
  const auto frame=stream.finish(0x04000000u|(capture.state.registers[0x9C]&0x1FFFF0u),capture.state.registers[0x9D]&0x7FCu,capture.state.registers[0xD2]&3u,100000);
  require(frame && frame->complete && frame->commands.size()==24,"Whole frame stream lost ordered packets");
  require(frame->commands[0].texture && frame->commands[0].texture==frame->commands[1].texture,"Immutable frame duplicated an unchanged texture");
  const auto output=kon::replay_native_frame(*frame,backend);
  require(std::equal(output.begin(),output.end(),gm.vram_bytes().begin()),"Private frame replay changed original output");++comparisons;
 }
 // Real GPU output must be published before original compiled reads or writes.
 unsigned ownership_cases=0;
 for(unsigned operation=0;operation<9;++operation){
  psprecomp::GuestMemory cm,gm;const auto capture=kon::NativeDrawCapture::read(root/"analysis/native_actual_small_quad_en.kondraw",cm);kon::NativeDrawCapture::read(root/"analysis/native_actual_small_quad_en.kondraw",gm);
  const auto initial=gm.vram_bytes();kon::NativeRenderer cpu(cm,1),gpu(gm);gpu.set_gpu_raster(&backend);gpu.begin_gpu_batch();auto reference=capture.state,state=capture.state;
  require(cpu.draw(reference,capture.kind,capture.count),"Ownership CPU reference rejected");
  std::size_t changed=0;while(changed<initial.size() && cm.vram_bytes()[changed]==initial[changed])++changed;
  require(changed<initial.size(),"Ownership fixture did not modify pixels");
  struct Pending {kon::NativeRenderer* renderer;unsigned flushes=0;} pending{&gpu};
  psprecomp::set_native_vram_access_hook(&gm,[](void* argument,std::uint32_t at,std::size_t size)noexcept{
   auto& p=*static_cast<Pending*>(argument);if(!p.renderer->pending_vram_access(at,size))return true;
   try{p.renderer->flush_gpu_batch();++p.flushes;return true;}catch(...){return false;}
  },&pending);
  const auto before=backend.raster_submissions();
  require(gpu.draw(state,capture.kind,capture.count),"Ownership GPU draw rejected");
  require(backend.raster_submissions()==before && pending.flushes==0,"Renderer-internal access submitted pending draw");
  std::uint32_t unrelated=0;while(unrelated<initial.size() && gpu.pending_vram_access(0x04000000u+unrelated,1))unrelated+=4096;
  require(unrelated<initial.size(),"No disjoint VRAM region for ownership test");(void)gm.aot_load8(0x44000000u+unrelated);
  require(pending.flushes==0,"Disjoint front-buffer read submitted back-buffer GPU work");
  const auto address=0x44000000u+static_cast<std::uint32_t>(changed);
  switch(operation){
   case 0:require(gm.aot_load8(address)==cm.aot_load8(address),"AOT read stale GPU pixel");break;
   case 1:require(gm.aot_load16(address)==cm.aot_load16(address),"AOT halfword read stale GPU pixel");break;
   case 2:require(gm.aot_load32(address)==cm.aot_load32(address),"AOT word read stale GPU pixel");break;
   case 3:gm.aot_store32(address,0x13579BDF);cm.aot_store32(address,0x13579BDF);break;
   case 4:{const auto* p=gm.raw_pointer(address,4);require(p && *p==cm.load8(address),"Direct pointer stale GPU pixel");break;}
   case 5:{std::array<std::uint8_t,32>a{},b{};gm.copy_out(address,a);cm.copy_out(address,b);require(a==b,"Bulk read stale GPU pixels");break;}
   case 6:{std::array<std::uint8_t,32>a{};a.fill(0x73);gm.copy_in(address,a);cm.copy_in(address,a);break;}
   case 7:gm.zero(address,32);cm.zero(address,32);break;
   case 8:gm.aot_store16(address,0x1357);cm.aot_store16(address,0x1357);break;
  }
  require(pending.flushes==1 && backend.raster_submissions()==before+1,"Original access failed to submit exactly one complete batch");
  psprecomp::set_native_vram_access_hook(nullptr,nullptr,nullptr);gpu.end_gpu_batch();
  require(gm.vram_bytes()==cm.vram_bytes(),"CPU ownership changed full VRAM or lost original store");++comparisons;++ownership_cases;
 }
 // A real song draw fills the fixed packet arena. The renderer must publish
 // ordered groups and retry without losing a draw or reusing stale pixels.
 {
  psprecomp::GuestMemory cm,gm;const auto capture=kon::NativeDrawCapture::read(root/"analysis/native_song_stage_main_textured_en.kondraw",cm);kon::NativeDrawCapture::read(root/"analysis/native_song_stage_main_textured_en.kondraw",gm);
  kon::NativeRenderer cpu(cm,16),gpu(gm);gpu.set_gpu_raster(&backend);gpu.begin_gpu_batch();const auto before=backend.raster_submissions();
  for(unsigned n=0;n<1100;++n){auto reference=capture.state,state=capture.state;require(cpu.draw(reference,capture.kind,capture.count) && gpu.draw(state,capture.kind,capture.count),"Capacity pressure rejected original draw");}
  gpu.end_gpu_batch();require(backend.raster_submissions()>before+1,"Capacity pressure failed to cross a batch boundary");
  require(cm.vram_bytes()==gm.vram_bytes(),"Capacity flush changed ordered full VRAM");
  require(cpu.draw_pixels==gpu.draw_pixels && cpu.draw_covered_pixels==gpu.draw_covered_pixels,"Capacity flush lost drawing counters");++comparisons;
  std::cout<<"Exact bounded GPU capacity flush: 1100 original song draws\n";
 }
 // The same 1100 draws through the game's draw queue: geometry is built on
 // the worker threads, then recorded in order (and across capacity flushes).
 {
  psprecomp::GuestMemory cm,gm;const auto capture=kon::NativeDrawCapture::read(root/"analysis/native_song_stage_main_textured_en.kondraw",cm);kon::NativeDrawCapture::read(root/"analysis/native_song_stage_main_textured_en.kondraw",gm);
  kon::NativeRenderer cpu(cm,16),gpu(gm,16);gpu.set_gpu_raster(&backend);gpu.begin_gpu_batch();gpu.set_draw_queue(true);
  for(unsigned n=0;n<1100;++n){auto reference=capture.state,state=capture.state;require(cpu.draw(reference,capture.kind,capture.count) && gpu.draw(state,capture.kind,capture.count),"Queued draw rejected");
   require(reference.vertex_address==state.vertex_address,"Queued draw did not advance the vertex address");}
  require(gpu.pending_flushes==0,"Queue flushed before the batch end");
  gpu.end_gpu_batch();require(gpu.pending_draws==1100,"Queue lost draws");
  require(cm.vram_bytes()==gm.vram_bytes(),"Queued draws changed ordered full VRAM");
  require(cpu.draw_pixels==gpu.draw_pixels && cpu.draw_covered_pixels==gpu.draw_covered_pixels,"Queued draws lost drawing counters");++comparisons;
  std::cout<<"Exact queued parallel geometry: 1100 original song draws\n";
 }
 // An open batch reads only destination words it does not already own. A
 // guest write beyond the first draw's extent must reach the extended draw.
 {
  psprecomp::GuestMemory cm,gm;const auto capture=kon::NativeDrawCapture::read(root/"analysis/native_song_stage_main_textured_en.kondraw",cm);kon::NativeDrawCapture::read(root/"analysis/native_song_stage_main_textured_en.kondraw",gm);
  kon::NativeRenderer cpu(cm,16),gpu(gm);gpu.set_gpu_raster(&backend);gpu.begin_gpu_batch();const auto before=backend.raster_submissions();
  const auto& r=capture.state.registers;const auto bytes=(r[0xD2]&3u)==3?4u:2u,stride=r[0x9D]&0x7FCu;const auto frame=0x04000000u|(r[0x9C]&0x1FFFF0u);
  const auto clip=[](kon::GeState s,unsigned bottom){s.registers[0xD5]=(s.registers[0xD5]&~(1023u<<10))|((bottom-1)<<10);s.registers[0x16]=(s.registers[0x16]&~(1023u<<10))|((bottom-1)<<10);return s;};
  {auto a=clip(capture.state,133),b=a;require(cpu.draw(a,capture.kind,capture.count) && gpu.draw(b,capture.kind,capture.count),"Partial scissor draw rejected");}
  const auto tail=frame+(150u*stride+16u)*bytes;for(unsigned n=0;n<64;++n){cm.store32(tail+n*4u,0x5A3C0F00u+n);gm.store32(tail+n*4u,0x5A3C0F00u+n);}
  const auto reused=gpu.gpu_resident_words_reused;
  {auto a=capture.state,b=a;require(cpu.draw(a,capture.kind,capture.count) && gpu.draw(b,capture.kind,capture.count),"Extended draw rejected");}
  require(gpu.gpu_resident_words_reused>reused,"Open batch reread its resident destination prefix");
  gpu.end_gpu_batch();require(backend.raster_submissions()==before+1,"Extended destination split the batch");
  require(cm.vram_bytes()==gm.vram_bytes(),"Resident prefix reuse lost a guest write or ordered pixel");++comparisons;
  std::cout<<"Exact resident prefix reuse with extended destination\n";
 }
 // A submitted (in-flight) batch keeps VRAM ownership: an original read must
 // collect it, and a later draw must collect before reusing GPU staging.
 {
  psprecomp::GuestMemory cm,gm;const auto capture=kon::NativeDrawCapture::read(root/"analysis/native_actual_small_quad_en.kondraw",cm);kon::NativeDrawCapture::read(root/"analysis/native_actual_small_quad_en.kondraw",gm);
  const auto initial=gm.vram_bytes();kon::NativeRenderer cpu(cm,1),gpu(gm);gpu.set_gpu_raster(&backend);gpu.begin_gpu_batch();
  {auto a=capture.state,b=a;require(cpu.draw(a,capture.kind,capture.count) && gpu.draw(b,capture.kind,capture.count),"Async draw rejected");}
  std::size_t changed=0;while(changed<initial.size() && cm.vram_bytes()[changed]==initial[changed])++changed;require(changed<initial.size(),"Async fixture did not modify pixels");
  struct Pending {kon::NativeRenderer* renderer;unsigned flushes=0;} pending{&gpu};
  psprecomp::set_native_vram_access_hook(&gm,[](void* argument,std::uint32_t at,std::size_t size)noexcept{
   auto& p=*static_cast<Pending*>(argument);if(!p.renderer->pending_vram_access(at,size))return true;
   try{p.renderer->flush_gpu_batch();++p.flushes;return true;}catch(...){return false;}
  },&pending);
  gpu.submit_gpu_batch();gpu.begin_gpu_batch();
  require(gpu.pending_vram_access(0x04000000u+static_cast<std::uint32_t>(changed),1),"In-flight batch released VRAM ownership early");
  require(gm.aot_load32(0x44000000u+static_cast<std::uint32_t>(changed&~3u))==cm.aot_load32(0x44000000u+static_cast<std::uint32_t>(changed&~3u)) && pending.flushes==1,"Original read missed in-flight GPU pixels");
  gpu.submit_gpu_batch();gpu.begin_gpu_batch();
  {auto a=capture.state,b=a;a.registers[0xDF]=b.registers[0xDF]=0x32;a.registers[0x21]=b.registers[0x21]=1;require(cpu.draw(a,capture.kind,capture.count) && gpu.draw(b,capture.kind,capture.count),"Draw after async submit rejected");}
  gpu.submit_gpu_batch();require(gpu.pending_vram_access(0x04000000u+static_cast<std::uint32_t>(changed),1),"Second in-flight batch lost ownership");
  {auto a=capture.state,b=a;require(cpu.draw(a,capture.kind,capture.count) && gpu.draw(b,capture.kind,capture.count),"Draw while batch in flight rejected");}
  psprecomp::set_native_vram_access_hook(nullptr,nullptr,nullptr);gpu.end_gpu_batch();
  require(cm.vram_bytes()==gm.vram_bytes(),"Asynchronous submission changed ordered VRAM");++comparisons;
  std::cout<<"Exact asynchronous batch submission and lazy collection\n";
 }
 // 4x segmentation regression: consecutive draw classes must preserve the
 // previous segment's blended color, honor non-aligned top/right bounds and
 // apply late depth/alpha tests while color and depth dirty tiles are active.
 {
  // Deterministic presentation comparison without staircase edge filter.
#ifdef _WIN32
  _putenv_s("KON_NO_EDGE_AA","1");
#else
  setenv("KON_NO_EDGE_AA","1",1);
#endif
  backend.set_fast_raster(true);
  require(backend.fast_raster(),"Fast 4x raster unavailable");
  require(backend.set_internal_scale(4),"4x internal scale rejected");
  backend.note_display_address(kSegFrame);
  std::vector<std::uint32_t> colors(std::size_t(kSegStride)*kSegRows,0x8410u);
  std::vector<std::uint32_t> depths(std::size_t(kSegStride)*kSegRows,0x0200u);
  // Seed a displayed plane at 4x outside the region cleared below.
  {
   std::array<std::uint32_t,32> p{};
   p[7]=kSegStride;p[8]=kSegStride;p[9]=0u;p[10]=0u;p[11]=0u;p[21]=400u;p[22]=240u;p[23]=440u;p[24]=268u;p[28]=kSegFrame;p[29]=kSegDepth;
   const auto jobs=seg_rect_jobs(400,240,440,268,0xFF00FF00u,0.0);
   backend.begin_batch();
   const auto stats=backend.raster(colors,depths,{},jobs,p);
   require(stats.deferred,"4x seed draw was not deferred");
   const auto seed=backend.end_batch();
   const auto seed_colors=seed.color_span(),seed_depths=seed.depth_span();
   require(seed_colors.size()==colors.size() && seed_depths.size()==depths.size(),"4x seed did not publish its frames");
   std::copy(seed_colors.begin(),seed_colors.end(),colors.begin());
   std::copy(seed_depths.begin(),seed_depths.end(),depths.begin());
  }
  // Native GPU clears change an aligned rectangle inside the next batch,
  // activating both color and depth dirty tiles.
  const std::array<kon::NativeGpuClearRectangle,1> color_clear{{{16,16,256,240,0x001Fu,~0u}}};
  const std::array<kon::NativeGpuClearRectangle,1> depth_clear{{{16,16,256,240,0x0000FFFFu,~0u}}};
  backend.clear(colors,kSegStride,color_clear);
  backend.clear(depths,kSegStride,depth_clear);
  require(colors[16u*kSegStride+16u]==0x001Fu && depths[16u*kSegStride+16u]==0xFFFFu,"Native clear fixture did not change the framebuffer");
  std::vector<std::uint32_t> expected_color=colors,expected_depth=depths;
  const std::uint32_t alpha_ge64=(255u<<16u)|(64u<<8u)|7u; // alpha mask 255, ref 64, compare >=
  const std::vector<SegDraw> draws{
   // Segment 0: through 2D texture, RGB565, blend 0x32, depth ALWAYS + write.
   {0,1,1,259,200,0x1Fu,0x80C04020u,0u,1u,0x32u,0u,0u,120.0},
   // Segment 1: projected 3D, blend 0x32, depth LESS + write over segment 0.
   {1,12,163,474,240,0x1Du,0x6040E010u,0u,4u,0x32u,0u,0u,150.0},
   // Segment 2: projected late depth+alpha+write, blend 0x32.
   {2,20,170,300,232,0x5Du,0x9040FF20u,alpha_ge64,4u,0x32u,0u,0u,80.0},
   // Same class extends the segment rectangle right to 310; alpha test rejects all.
   {2,40,180,310,221,0x5Du,0x2020FF20u,alpha_ge64,4u,0x32u,0u,0u,10.0},
   // Segment 3: projected late depth+alpha+write with additive blend 0xA2.
   {4,12,181,474,225,0x5Du,0x8030C0E0u,alpha_ge64,4u,0xA2u,0u,0xFFFFFFu,60.0},
  };
  const auto before_profile=backend.profile();
  backend.begin_batch();
  for(const auto& draw:draws)seg_record_draw(backend,colors,depths,draw);
  const auto batch=backend.end_batch();
  const auto after_profile=backend.profile();
  const auto dispatch_delta=after_profile[3]-before_profile[3];
  const auto barrier_delta=after_profile[4]-before_profile[4];
  segmented_dispatches=dispatch_delta;segmented_barriers=barrier_delta;
  // Four class segments each dispatch once, plus derive and present; every
  // pair of consecutive segments is separated by an ordering barrier.
  require(dispatch_delta>=6u && barrier_delta>=3u,"4x segment classes were not dispatched in order with barriers");
  require(batch.draws==draws.size(),"4x segmented batch lost draws");
  // Independent CPU reference over original pixels in draw order.
  std::uint64_t expected_covered=0,expected_alpha=0,expected_depth_rejected=0,expected_drawn=0;
  for(const auto& d:draws){
   const unsigned mask=(d.alpha_reg>>16u)&255u,ref=(d.alpha_reg>>8u)&255u;
   for(unsigned y=d.top;y<d.bottom;++y)for(unsigned x=d.left;x<d.right;++x){
    const std::size_t offset=std::size_t(y)*kSegStride+x;
    auto& color=expected_color[offset];auto& depth=expected_depth[offset];
    ++expected_covered;
    const auto alpha_test=[&](){return seg_compare(d.alpha_reg,(d.texel>>24u)&mask,ref);};
    if(d.cls==0u){
     color=seg_blend32(d.texel,color);depth=std::uint32_t(d.z);++expected_drawn;
    }else if(d.cls==1u){
     if(!seg_compare(d.depth_reg,std::uint32_t(d.z),depth)){++expected_depth_rejected;continue;}
     color=seg_blend32(d.texel,color);depth=std::uint32_t(d.z);++expected_drawn;
    }else if(d.cls==2u){
     if(!alpha_test()){++expected_alpha;continue;}
     if(!seg_compare(d.depth_reg,std::uint32_t(d.z),depth)){++expected_depth_rejected;continue;}
     color=seg_blend32(d.texel,color);depth=std::uint32_t(d.z);++expected_drawn;
    }else{
     if(!alpha_test()){++expected_alpha;continue;}
     if(!seg_compare(d.depth_reg,std::uint32_t(d.z),depth)){++expected_depth_rejected;continue;}
     color=seg_blend_a2(d.texel,color);depth=std::uint32_t(d.z);++expected_drawn;
    }
   }
  }
  require(batch.stats.covered==expected_covered && batch.stats.alpha==expected_alpha &&
          batch.stats.depth==expected_depth_rejected && batch.stats.drawn==expected_drawn,
          "4x segmented 4-class counters differ from CPU reference");
  require(expected_alpha>0 && expected_depth_rejected>0 && expected_drawn>0,"4x segmented fixture did not exercise alpha/depth/blends");
  const auto out_colors=batch.color_span(),out_depths=batch.depth_span();
  require(out_colors.size()==expected_color.size() && out_depths.size()==expected_depth.size(),"4x segmented batch published wrong VRAM ranges");
  unsigned color_mismatches=0,depth_mismatches=0;
  for(std::size_t n=0;n<expected_color.size();++n){
   if(out_colors[n]!=expected_color[n]){if(color_mismatches++<16)std::cerr<<"4x segmented color mismatch x="<<(n%kSegStride)<<" y="<<(n/kSegStride)<<" expected=0x"<<std::hex<<expected_color[n]<<" actual=0x"<<out_colors[n]<<std::dec<<'\n';}
   if(out_depths[n]!=expected_depth[n]){if(depth_mismatches++<16)std::cerr<<"4x segmented depth mismatch x="<<(n%kSegStride)<<" y="<<(n/kSegStride)<<" expected="<<expected_depth[n]<<" actual="<<out_depths[n]<<'\n';}
  }
  require(color_mismatches==0 && depth_mismatches==0,"4x segmented words differ from CPU reference");
  const auto view=backend.hires_view(kSegFrame,kSegStride);
  require(view && view.readers && view.scale==4u && view.stride==kSegStride && view.width==kSegStride && view.rows==kSegRows,"Missing 4x segmented presentation plane");
  const unsigned pitch=view.stride*view.scale;
  for(unsigned y=0;y<kSegRows;++y)for(unsigned x=0;x<kSegStride;++x){
   const std::uint32_t expected_word=seg_view_word(expected_color[std::size_t(y)*kSegStride+x],view.rgba);
   for(unsigned sy=0;sy<4u;++sy)for(unsigned sx=0;sx<4u;++sx){
    const std::uint32_t actual=view.pixels[std::size_t(y*4u+sy)*pitch+x*4u+sx];
    if(actual!=expected_word){
     std::cerr<<"4x segment pixel mismatch x="<<x<<" y="<<y<<" sample="<<sx<<","<<sy<<" expected=0x"<<std::hex<<expected_word<<" actual=0x"<<actual<<std::dec<<'\n';
     throw std::runtime_error("4x segmented presentation differs from CPU reference");
    }
   }
  }
  ++comparisons;++segmented_cases;
  std::cout<<"Exact 4x segmented batch: 4 classes, non-aligned bounds, dirty color/depth, depth/alpha, blend32/A2\n";
 }
 // Second 4x segmented regression: a 4x4 texture with distinct color and
 // alpha per texel exercises genuine per-sample bilinear sampling (odd
 // sixteenths) and both linear and nearest paths across class 5 / mode 10
 // additive through draws overlapped with classes 0, 2 and 4. Later segments
 // also traverse dirty tiles with bit31 of pc.a.x set and non-aligned bounds.
 {
  constexpr std::uint32_t kHdFrame=0x04200000u,kHdDepth=0x04300000u;
  backend.note_display_address(kHdFrame);
  std::vector<std::uint32_t> colors(std::size_t(kSegStride)*kSegRows,0x8410u);
  std::vector<std::uint32_t> depths(std::size_t(kSegStride)*kSegRows,0x0200u);
  // Establish a valid displayed plane, then mutate an aligned region outside
  // the backend so the next batch marks those tiles dirty.
  {
   std::array<std::uint32_t,32> p{};
   p[7]=kSegStride;p[8]=kSegStride;p[9]=0u;p[10]=0u;p[11]=0u;p[21]=400u;p[22]=240u;p[23]=440u;p[24]=268u;p[28]=kHdFrame;p[29]=kHdDepth;
   const auto jobs=seg_rect_jobs(400,240,440,268,0xFF00FF00u,0.0);
   backend.begin_batch();
   const auto stats=backend.raster(colors,depths,{},jobs,p);
   require(stats.deferred,"4x HD seed draw was not deferred");
   const auto seed=backend.end_batch();
   const auto seed_colors=seed.color_span(),seed_depths=seed.depth_span();
   require(seed_colors.size()==colors.size() && seed_depths.size()==depths.size(),"4x HD seed did not publish its frames");
   std::copy(seed_colors.begin(),seed_colors.end(),colors.begin());
   std::copy(seed_depths.begin(),seed_depths.end(),depths.begin());
  }
  const std::array<kon::NativeGpuClearRectangle,1> color_clear{{{16,16,176,176,0x001Fu,~0u}}};
  const std::array<kon::NativeGpuClearRectangle,1> depth_clear{{{16,16,176,176,0x0000FFFFu,~0u}}};
  backend.clear(colors,kSegStride,color_clear);
  backend.clear(depths,kSegStride,depth_clear);
  require(colors[16u*kSegStride+16u]==0x001Fu && depths[16u*kSegStride+16u]==0xFFFFu,"4x HD clear fixture did not change the framebuffer");
  const std::vector<std::uint32_t> initial_color=colors,initial_depth=depths;
  std::vector<std::uint32_t> expected1x_color=initial_color,expected1x_depth=initial_depth;

  const auto rgba=[](unsigned r,unsigned g,unsigned b,unsigned a){return r|(g<<8u)|(b<<16u)|(a<<24u);};
  // Four 2x2 quadrants with alpha 255, 0, 128 and 64, distinct RGB everywhere.
  const std::vector<std::uint32_t> hd_tex{
   rgba(255,0,0,255),rgba(0,255,0,255),rgba(0,0,255,0),rgba(255,255,255,0),
   rgba(255,255,0,255),rgba(0,255,255,255),rgba(255,0,255,0),rgba(128,128,128,0),
   rgba(255,128,0,128),rgba(64,255,128,128),rgba(200,50,255,64),rgba(32,200,128,64),
   rgba(128,64,255,128),rgba(255,200,64,128),rgba(96,32,224,64),rgba(16,96,192,64),
  };
  const auto hd_draw=[&](unsigned cls,unsigned left,unsigned top,unsigned right,unsigned bottom,unsigned rflags,bool linear,unsigned alpha_reg,unsigned depth_reg,unsigned blend_reg,unsigned fix_b,double z){
   SegHdDraw d{};
   d.cls=cls;d.left=left;d.top=top;d.right=right;d.bottom=bottom;d.rflags=rflags;
   d.linear=linear;d.alpha_reg=alpha_reg;d.depth_reg=depth_reg;d.blend_reg=blend_reg;
   d.fix_a=0u;d.fix_b=fix_b;d.z=z;d.tw=4u;d.th=4u;d.texture=hd_tex;
   return d;
  };
  const unsigned alpha_gt32=(255u<<16u)|(32u<<8u)|6u;
  const unsigned alpha_ne0=(255u<<16u)|(0u<<8u)|3u;
  const unsigned alpha_lt200=(255u<<16u)|(200u<<8u)|4u;
  const std::vector<SegHdDraw> draws{
   // Segment 0: through 2D blend 0x32, linear 4x4 texture, depth ALWAYS+write.
   hd_draw(0,3,5,147,133,0x1Fu,true,0u,1u,0x32u,0u,100.0),
   // Segment 1: projected late alpha+dynamic test + depth LESS+write, blend 0x32.
   hd_draw(2,33,49,241,161,0x5Du,true,alpha_gt32,4u,0x32u,0u,400.0),
   // Segment 2: projected late dynamic alpha + depth LESS+write, additive fixB.
   hd_draw(4,61,37,317,205,0x5Du,true,alpha_ne0,4u,0xA2u,0x00C08040u,300.0),
   // Segment 3: class 5 / mode 10 through additive with fixB, depth ALWAYS+write.
   hd_draw(5,19,89,275,217,0x1Fu,true,0u,1u,0xA2u,0x00FFFFFFu,250.0),
   // Class 5 with fixB=0 (no destination read), dynamic alpha, depth disabled.
   hd_draw(5,85,21,341,149,0x47u,true,alpha_lt200,1u,0xA2u,0u,20.0),
   // Class 5 nearest-sampled additive draw overlapping the previous ones.
   hd_draw(5,101,101,229,213,0x07u,false,0u,1u,0xA2u,0x00A0B0C0u,10.0),
  };
  // Independent 1x CPU reference: pixel centers advance eight sixteenths per
  // pixel from the quarter-texel center of the half-texel-per-pixel span;
  // KON_EXACT_DISPLAYED keeps this exact pass authoritative for original
  // counters and VRAM.
  std::uint64_t covered_1x=0,alpha_1x=0,depth_1x=0,drawn_1x=0;
  if(exact_displayed){
   for(const auto& d:draws){
    const std::uint32_t z=std::uint32_t(d.z);
    const bool alpha_test=(d.rflags&64u)!=0u;
    const unsigned mask=(d.alpha_reg>>16u)&255u,ref=(d.alpha_reg>>8u)&255u;
    for(unsigned y=d.top;y<d.bottom;++y)for(unsigned x=d.left;x<d.right;++x){
     const int u16=8*(int(x)-int(d.left))+4;
     const int v16=8*(int(y)-int(d.top))+4;
     const std::uint32_t source=seg_sample_tex(d.texture,d.tw,d.th,u16,v16,d.linear);
     const std::size_t at=std::size_t(y)*kSegStride+x;
     ++covered_1x;
     if(alpha_test && !seg_compare(d.alpha_reg,(source>>24u)&mask,ref)){++alpha_1x;continue;}
     if((d.rflags&8u) && !(d.rflags&32u) && !seg_compare(d.depth_reg,z,expected1x_depth[at])){++depth_1x;continue;}
     ++drawn_1x;
     std::uint32_t& color=expected1x_color[at];
     if(d.cls==0u||d.cls==2u){
      const unsigned alpha=source>>24u;
      if(alpha==255u)color=seg_pack565(source);
      else if(alpha!=0u)color=seg_blend32(source,color);
     }else if(d.cls==4u||d.cls==5u){
      color=seg_blend_a2(source,color,d.fix_b);
     }else throw std::runtime_error("Unexpected HD segmented draw class");
     if(d.rflags&16u)expected1x_depth[at]=z;
    }
   }
  }
  const auto before_profile=backend.profile();
  backend.begin_batch();
  for(const auto& draw:draws)seg_record_hd_draw(backend,colors,depths,draw);
  const auto batch=backend.end_batch();
  const auto after_profile=backend.profile();
  const auto dispatch_delta=after_profile[3]-before_profile[3];
  const auto barrier_delta=after_profile[4]-before_profile[4];
  segmented_dispatches+=dispatch_delta;segmented_barriers+=barrier_delta;
  require(dispatch_delta>=6u && barrier_delta>=4u,"4x HD segment classes were not dispatched in order with barriers");
  require(batch.draws==draws.size(),"4x HD segmented batch lost draws");

  constexpr unsigned kHdScale=4u;
  const unsigned hi_stride=kSegStride*kHdScale,hi_rows=kSegRows*kHdScale;
  std::vector<std::uint32_t> hi_color(std::size_t(hi_stride)*hi_rows),hi_depth(std::size_t(hi_stride)*hi_rows);
  for(unsigned y=0;y<kSegRows;++y)for(unsigned x=0;x<kSegStride;++x){
   const std::uint32_t c=initial_color[std::size_t(y)*kSegStride+x],z=initial_depth[std::size_t(y)*kSegStride+x];
   for(unsigned sy=0;sy<kHdScale;++sy){
    auto* crow=&hi_color[std::size_t(y*kHdScale+sy)*hi_stride+x*kHdScale];
    auto* zrow=&hi_depth[std::size_t(y*kHdScale+sy)*hi_stride+x*kHdScale];
    for(unsigned sx=0;sx<kHdScale;++sx){crow[sx]=c;zrow[sx]=z;}
   }
  }
  std::uint64_t covered_samples=0,alpha_samples=0,depth_samples=0,drawn_samples=0;
  unsigned batch_left=draws.front().left,batch_top=draws.front().top,batch_right=draws.front().right,batch_bottom=draws.front().bottom;
  for(const auto& d:draws){
   batch_left=std::min(batch_left,d.left);batch_top=std::min(batch_top,d.top);
   batch_right=std::max(batch_right,d.right);batch_bottom=std::max(batch_bottom,d.bottom);
   const std::uint32_t z=std::uint32_t(d.z);
   const bool alpha_test=(d.rflags&64u)!=0u;
   for(unsigned y=d.top;y<d.bottom;++y)for(unsigned x=d.left;x<d.right;++x){
    for(unsigned sy=0;sy<4u;++sy)for(unsigned sx=0;sx<4u;++sx){
     const int u16=2*(int(x*4u+sx)-int(d.left*4u))+1;
     const int v16=2*(int(y*4u+sy)-int(d.top*4u))+1;
     const std::uint32_t source=seg_sample_tex(d.texture,d.tw,d.th,u16,v16,d.linear);
     ++covered_samples;
     if(alpha_test){
      const unsigned mask=(d.alpha_reg>>16u)&255u,ref=(d.alpha_reg>>8u)&255u;
      if(!seg_compare(d.alpha_reg,(source>>24u)&mask,ref)){++alpha_samples;continue;}
     }
     const std::size_t at=std::size_t(y*4u+sy)*hi_stride+x*4u+sx;
     std::uint32_t& color=hi_color[at];std::uint32_t& depth=hi_depth[at];
     if(d.cls==2u||d.cls==4u){
      if((d.rflags&8u) && !seg_compare(d.depth_reg,z,depth)){++depth_samples;continue;}
     }
     ++drawn_samples;
     if(d.cls==0u||d.cls==2u){
      const unsigned alpha=source>>24u;
      if(alpha==255u)color=seg_pack565(source);
      else if(alpha!=0u)color=seg_blend32(source,color);
     }else if(d.cls==4u||d.cls==5u){
      color=seg_blend_a2(source,color,d.fix_b);
     }else throw std::runtime_error("Unexpected HD segmented draw class");
     if(d.rflags&16u)depth=z;
    }
   }
  }
  const unsigned scale_samples=kHdScale*kHdScale;
  require(covered_samples%scale_samples==0,"4x HD covered samples are not whole pixels");
  require(alpha_samples>0 && depth_samples>0 && drawn_samples>0,"4x HD fixture did not exercise alpha/depth/blend");
  if(exact_displayed){
   require(covered_1x>0 && alpha_1x>0 && depth_1x>0 && drawn_1x>0,"1x HD fixture did not exercise alpha/depth/blend");
   require(batch.stats.covered==covered_1x && batch.stats.alpha==alpha_1x &&
           batch.stats.depth==depth_1x && batch.stats.drawn==drawn_1x,
           "1x HD segmented counters differ from CPU 1x reference");
  }else{
   require(batch.stats.covered==covered_samples/scale_samples && batch.stats.alpha==alpha_samples/scale_samples &&
           batch.stats.depth==depth_samples/scale_samples && batch.stats.drawn==drawn_samples/scale_samples,
           "4x HD segmented counters differ from CPU reference");
  }
  const auto out_colors=batch.color_span(),out_depths=batch.depth_span();
  require(out_colors.size()==initial_color.size() && out_depths.size()==initial_depth.size(),"4x HD segmented batch published wrong VRAM ranges");
  unsigned color_mismatches=0,depth_mismatches=0;
  for(unsigned y=0;y<kSegRows;++y)for(unsigned x=0;x<kSegStride;++x){
   const std::size_t at=std::size_t(y)*kSegStride+x;
   std::uint32_t expected_c,expected_d;
   if(exact_displayed){
    expected_c=expected1x_color[at];expected_d=expected1x_depth[at];
   }else{
    const bool in_batch=x>=batch_left&&x<batch_right&&y>=batch_top&&y<batch_bottom;
    const std::size_t hi_at=std::size_t(y*4u+2u)*hi_stride+x*4u+2u;
    expected_c=in_batch?hi_color[hi_at]:initial_color[at];
    expected_d=in_batch?hi_depth[hi_at]:initial_depth[at];
   }
   if(out_colors[at]!=expected_c){if(color_mismatches++<16)std::cerr<<(exact_displayed?"1x HD":"4x HD")<<" color mismatch x="<<x<<" y="<<y<<" expected=0x"<<std::hex<<expected_c<<" actual=0x"<<out_colors[at]<<std::dec<<'\n';}
   if(out_depths[at]!=expected_d){if(depth_mismatches++<16)std::cerr<<(exact_displayed?"1x HD":"4x HD")<<" depth mismatch x="<<x<<" y="<<y<<" expected="<<expected_d<<" actual="<<out_depths[at]<<'\n';}
  }
  require(color_mismatches==0 && depth_mismatches==0,exact_displayed?"1x HD segmented words differ from CPU 1x reference":"4x HD segmented words differ from CPU reference");
  const auto view=backend.hires_view(kHdFrame,kSegStride);
  require(view && view.readers && view.scale==4u && view.stride==kSegStride && view.width==kSegStride && view.rows==kSegRows,"Missing 4x HD segmented presentation plane");
  const unsigned pitch=view.stride*view.scale;
  unsigned view_mismatches=0;
  for(unsigned y=0;y<hi_rows;++y)for(unsigned x=0;x<hi_stride;++x){
   const std::uint32_t expected_word=seg_view_word(hi_color[std::size_t(y)*hi_stride+x],view.rgba);
   const std::uint32_t actual=view.pixels[std::size_t(y)*pitch+x];
   if(actual!=expected_word){
    if(view_mismatches++<16){
     const std::uint32_t block_first=seg_view_word(hi_color[std::size_t(y&~1u)*hi_stride+(x&~1u)],view.rgba);
     std::cerr<<"4x HD sample mismatch x="<<(x/4u)<<" y="<<(y/4u)<<" sample="<<(x%4u)<<","<<(y%4u)<<" expected=0x"<<std::hex<<expected_word<<" actual=0x"<<actual<<" block_s0=0x"<<block_first<<std::dec<<(actual==block_first?" [reuses block s0]":"")<<'\n';
    }
   }
  }
  require(view_mismatches==0,"4x HD per-sample presentation differs from CPU reference");
  // Make sure the fixture actually has 2x2 sample blocks with four distinct
  // results, the case that exposed the old mode 8/9 destination color cache.
  unsigned varied_blocks=0;
  for(unsigned y=0;y<hi_rows;y+=2u)for(unsigned x=0;x<hi_stride;x+=2u){
   const std::uint32_t a=hi_color[std::size_t(y)*hi_stride+x],b=hi_color[std::size_t(y)*hi_stride+x+1u];
   const std::uint32_t c=hi_color[std::size_t(y+1u)*hi_stride+x],d=hi_color[std::size_t(y+1u)*hi_stride+x+1u];
   if(a!=b && a!=c && a!=d && b!=c && b!=d && c!=d)++varied_blocks;
  }
  require(varied_blocks>0,"4x HD fixture lacks distinct per-sample 2x2 blocks");
  ++comparisons;++segmented_cases;
  std::cout<<"Exact 4x segmented HD texture batch: class 0/2/4/5, mode 10 fixB, per-sample bilinear/nearest, dynamic alpha 0/255, dirty later segments\n";
 }
 // Third 4x segmented regression: fixed-factor blend 0xAA (class 6 / mode 11)
 // with non-trivial fixA and fixB, both destination-reading and fixB=0 paths,
 // late alpha/depth tests and dirty tiles, plus projected additive 0xA2
 // (class 8 / mode 12) and untextured 2D through draw (class 9 / mode 13),
 // compared against the generic PSP blend reference (NativeBlend::apply uses
 // apply_generic for 0xAA).
 {
  constexpr std::uint32_t kAaFrame=0x04400000u,kAaDepth=0x04500000u;
  backend.note_display_address(kAaFrame);
  std::vector<std::uint32_t> colors(std::size_t(kSegStride)*kSegRows,0x8410u);
  std::vector<std::uint32_t> depths(std::size_t(kSegStride)*kSegRows,0x0200u);
  {
   std::array<std::uint32_t,32> p{};
   p[7]=kSegStride;p[8]=kSegStride;p[9]=0u;p[10]=0u;p[11]=0u;p[21]=400u;p[22]=240u;p[23]=440u;p[24]=268u;p[28]=kAaFrame;p[29]=kAaDepth;
   const auto jobs=seg_rect_jobs(400,240,440,268,0xFF00FF00u,0.0);
   backend.begin_batch();
   const auto stats=backend.raster(colors,depths,{},jobs,p);
   require(stats.deferred,"4x AA seed draw was not deferred");
   const auto seed=backend.end_batch();
   const auto seed_colors=seed.color_span(),seed_depths=seed.depth_span();
   require(seed_colors.size()==colors.size() && seed_depths.size()==depths.size(),"4x AA seed did not publish its frames");
   std::copy(seed_colors.begin(),seed_colors.end(),colors.begin());
   std::copy(seed_depths.begin(),seed_depths.end(),depths.begin());
  }
  const std::array<kon::NativeGpuClearRectangle,1> color_clear{{{16,16,176,176,0x001Fu,~0u}}};
  const std::array<kon::NativeGpuClearRectangle,1> depth_clear{{{16,16,176,176,0x0000FFFFu,~0u}}};
  backend.clear(colors,kSegStride,color_clear);
  backend.clear(depths,kSegStride,depth_clear);
  require(colors[16u*kSegStride+16u]==0x001Fu && depths[16u*kSegStride+16u]==0xFFFFu,"4x AA clear fixture did not change the framebuffer");
  const std::vector<std::uint32_t> initial_color=colors,initial_depth=depths;
  std::vector<std::uint32_t> expected1x_color=initial_color,expected1x_depth=initial_depth;
  const auto rgba=[](unsigned r,unsigned g,unsigned b,unsigned a){return r|(g<<8u)|(b<<16u)|(a<<24u);};
  const std::vector<std::uint32_t> aa_tex{
   rgba(255,0,0,255),rgba(64,128,255,128),
   rgba(0,255,0,0),rgba(200,40,160,255),
  };
  const auto aa_draw=[&](unsigned left,unsigned top,unsigned right,unsigned bottom,bool linear,unsigned alpha_reg,unsigned depth_reg,unsigned fix_a,unsigned fix_b,double z){
   SegHdDraw d{};
   d.cls=6u;d.left=left;d.top=top;d.right=right;d.bottom=bottom;d.rflags=0x5Du;
   d.linear=linear;d.alpha_reg=alpha_reg;d.depth_reg=depth_reg;d.blend_reg=0xAAu;
   d.fix_a=fix_a;d.fix_b=fix_b;d.z=z;d.tw=2u;d.th=2u;d.texture=aa_tex;
   d.frame=kAaFrame;d.depth=kAaDepth;
   return d;
  };
  const unsigned alpha_gt32=(255u<<16u)|(32u<<8u)|6u;
  const unsigned alpha_ne0=(255u<<16u)|(0u<<8u)|3u;
  const unsigned alpha_always=(255u<<16u)|(0u<<8u)|1u;
  std::vector<SegHdDraw> draws{
   // Class 6: projected late alpha+dynamic test + depth LESS+write, both fixed factors.
   aa_draw(5,7,257,211,true,alpha_gt32,4u,0x00A0C0E0u,0x00604020u,100.0),
   // Overlapping class 6, nearest sampling, fixB=0 (no destination read).
   aa_draw(21,31,333,223,false,alpha_ne0,4u,0x00FFFFFFu,0u,250.0),
   // Class 6 with depth ALWAYS, dynamic alpha always true, other fixed factors.
   aa_draw(37,53,221,181,true,alpha_always,1u,0x00102030u,0x00D0B0F0u,50.0),
  };
  // Class 8: projected additive 0xA2, no depth/alpha, destination factor fixB.
  {
   SegHdDraw d{};
   d.cls=8u;d.left=61;d.top=67;d.right=257;d.bottom=203;d.rflags=0x05u;
   d.linear=true;d.alpha_reg=0u;d.depth_reg=6u;d.blend_reg=0xA2u;
   d.fix_a=0u;d.fix_b=0x00C08040u;d.z=35.0;d.tw=2u;d.th=2u;d.texture=aa_tex;
   d.frame=kAaFrame;d.depth=kAaDepth;draws.push_back(d);
  }
  // Class 9: untextured through 2D blend 0x32, depth ALWAYS+write, dynamic alpha.
  {
   SegHdDraw d{};
   d.cls=9u;d.left=13;d.top=19;d.right=333;d.bottom=239;d.rflags=0x5Eu;
   d.linear=false;d.alpha_reg=alpha_gt32;d.depth_reg=1u;d.blend_reg=0x32u;
   d.fix_a=0u;d.fix_b=0u;d.z=30.0;d.tw=0u;d.th=0u;d.flat_color=0xA0C08040u;
   d.frame=kAaFrame;d.depth=kAaDepth;draws.push_back(d);
  }
  // A class 0 segment after the class 6 ones proves ordered blending across
  // specialized kernels and forces more than one segment dispatch.
  {
   SegHdDraw d{};
   d.cls=0u;d.left=53;d.top=23;d.right=301;d.bottom=197;d.rflags=0x1Fu;
   d.linear=true;d.alpha_reg=0u;d.depth_reg=1u;d.blend_reg=0x32u;
   d.fix_a=0u;d.fix_b=0u;d.z=10.0;d.tw=2u;d.th=2u;d.texture=aa_tex;
   d.frame=kAaFrame;d.depth=kAaDepth;draws.push_back(d);
  }
  std::uint64_t covered_1x=0,alpha_1x=0,depth_1x=0,drawn_1x=0;
  if(exact_displayed){
   for(const auto& d:draws){
    const std::uint32_t z=std::uint32_t(d.z);
    const unsigned mask=(d.alpha_reg>>16u)&255u,ref=(d.alpha_reg>>8u)&255u;
    for(unsigned y=d.top;y<d.bottom;++y)for(unsigned x=d.left;x<d.right;++x){
     const int u16=8*(int(x)-int(d.left))+4;
     const int v16=8*(int(y)-int(d.top))+4;
     const std::uint32_t source=(d.rflags&1u)?seg_sample_tex(d.texture,d.tw,d.th,u16,v16,d.linear):d.flat_color;
     const std::size_t at=std::size_t(y)*kSegStride+x;
     ++covered_1x;
     if((d.rflags&64u) && !seg_compare(d.alpha_reg,(source>>24u)&mask,ref)){++alpha_1x;continue;}
     if((d.rflags&8u) && !(d.rflags&32u) && !seg_compare(d.depth_reg,z,expected1x_depth[at])){++depth_1x;continue;}
     ++drawn_1x;
     if(d.cls==6u)expected1x_color[at]=seg_blend_aa(source,expected1x_color[at],d.fix_a,d.fix_b);
     else if(d.cls==8u)expected1x_color[at]=seg_blend_a2(source,expected1x_color[at],d.fix_b);
     else{
      const unsigned alpha=source>>24u;
      if(alpha==255u)expected1x_color[at]=seg_pack565(source);
      else if(alpha!=0u)expected1x_color[at]=seg_blend32(source,expected1x_color[at]);
     }
     if(d.rflags&16u)expected1x_depth[at]=z;
    }
   }
  }
  const auto before_profile=backend.profile();
  backend.begin_batch();
  for(const auto& draw:draws)seg_record_hd_draw(backend,colors,depths,draw);
  const auto batch=backend.end_batch();
  const auto after_profile=backend.profile();
  const auto dispatch_delta=after_profile[3]-before_profile[3];
  const auto barrier_delta=after_profile[4]-before_profile[4];
  segmented_dispatches+=dispatch_delta;segmented_barriers+=barrier_delta;
  require(dispatch_delta>=6u && barrier_delta>=4u,"4x AA class was not dispatched in order with barriers");
  require(batch.draws==draws.size(),"4x AA segmented batch lost draws");
  constexpr unsigned kAaScale=4u,kAaSamples=16u;
  const unsigned hi_stride=kSegStride*kAaScale,hi_rows=kSegRows*kAaScale;
  std::vector<std::uint32_t> hi_color(std::size_t(hi_stride)*hi_rows),hi_depth(std::size_t(hi_stride)*hi_rows);
  for(unsigned y=0;y<kSegRows;++y)for(unsigned x=0;x<kSegStride;++x){
   const std::uint32_t c=initial_color[std::size_t(y)*kSegStride+x],z=initial_depth[std::size_t(y)*kSegStride+x];
   for(unsigned sy=0;sy<kAaScale;++sy){
    auto* crow=&hi_color[std::size_t(y*kAaScale+sy)*hi_stride+x*kAaScale];
    auto* zrow=&hi_depth[std::size_t(y*kAaScale+sy)*hi_stride+x*kAaScale];
    for(unsigned sx=0;sx<kAaScale;++sx){crow[sx]=c;zrow[sx]=z;}
   }
  }
  std::uint64_t covered_samples=0,alpha_samples=0,depth_samples=0,drawn_samples=0;
  unsigned batch_left=draws.front().left,batch_top=draws.front().top,batch_right=draws.front().right,batch_bottom=draws.front().bottom;
  for(const auto& d:draws){
   batch_left=std::min(batch_left,d.left);batch_top=std::min(batch_top,d.top);
   batch_right=std::max(batch_right,d.right);batch_bottom=std::max(batch_bottom,d.bottom);
   const std::uint32_t z=std::uint32_t(d.z);
   const bool alpha_test=(d.rflags&64u)!=0u;
   for(unsigned y=d.top;y<d.bottom;++y)for(unsigned x=d.left;x<d.right;++x){
    for(unsigned sy=0;sy<4u;++sy)for(unsigned sx=0;sx<4u;++sx){
     const int u16=2*(int(x*4u+sx)-int(d.left*4u))+1;
     const int v16=2*(int(y*4u+sy)-int(d.top*4u))+1;
     const std::uint32_t source=(d.rflags&1u)?seg_sample_tex(d.texture,d.tw,d.th,u16,v16,d.linear):d.flat_color;
     ++covered_samples;
     if(alpha_test){
      const unsigned mask=(d.alpha_reg>>16u)&255u,ref=(d.alpha_reg>>8u)&255u;
      if(!seg_compare(d.alpha_reg,(source>>24u)&mask,ref)){++alpha_samples;continue;}
     }
     const std::size_t at=std::size_t(y*4u+sy)*hi_stride+x*4u+sx;
     std::uint32_t& color=hi_color[at];std::uint32_t& depth=hi_depth[at];
     if((d.rflags&8u) && !(d.rflags&32u) && !seg_compare(d.depth_reg,z,depth)){++depth_samples;continue;}
     ++drawn_samples;
     if(d.cls==6u)color=seg_blend_aa(source,color,d.fix_a,d.fix_b);
     else if(d.cls==8u)color=seg_blend_a2(source,color,d.fix_b);
     else{
      const unsigned alpha=source>>24u;
      if(alpha==255u)color=seg_pack565(source);
      else if(alpha!=0u)color=seg_blend32(source,color);
     }
     if(d.rflags&16u)depth=z;
    }
   }
  }
  require(covered_samples%kAaSamples==0,"4x AA covered samples are not whole pixels");
  require(alpha_samples>0 && depth_samples>0 && drawn_samples>0,"4x AA fixture did not exercise alpha/depth/blend");
  if(exact_displayed){
   require(covered_1x>0 && alpha_1x>0 && depth_1x>0 && drawn_1x>0,"1x AA fixture did not exercise alpha/depth/blend");
   require(batch.stats.covered==covered_1x && batch.stats.alpha==alpha_1x &&
           batch.stats.depth==depth_1x && batch.stats.drawn==drawn_1x,
           "1x AA segmented counters differ from CPU 1x reference");
  }else{
   require(batch.stats.covered==covered_samples/kAaSamples && batch.stats.alpha==alpha_samples/kAaSamples &&
           batch.stats.depth==depth_samples/kAaSamples && batch.stats.drawn==drawn_samples/kAaSamples,
           "4x AA segmented counters differ from CPU reference");
  }
  const auto out_colors=batch.color_span(),out_depths=batch.depth_span();
  require(out_colors.size()==initial_color.size() && out_depths.size()==initial_depth.size(),"4x AA segmented batch published wrong VRAM ranges");
  unsigned color_mismatches=0,depth_mismatches=0;
  for(unsigned y=0;y<kSegRows;++y)for(unsigned x=0;x<kSegStride;++x){
   const std::size_t at=std::size_t(y)*kSegStride+x;
   std::uint32_t expected_c,expected_d;
   if(exact_displayed){
    expected_c=expected1x_color[at];expected_d=expected1x_depth[at];
   }else{
    const bool in_batch=x>=batch_left&&x<batch_right&&y>=batch_top&&y<batch_bottom;
    const std::size_t hi_at=std::size_t(y*4u+2u)*hi_stride+x*4u+2u;
    expected_c=in_batch?hi_color[hi_at]:initial_color[at];
    expected_d=in_batch?hi_depth[hi_at]:initial_depth[at];
   }
   if(out_colors[at]!=expected_c){if(color_mismatches++<16)std::cerr<<(exact_displayed?"1x AA":"4x AA")<<" color mismatch x="<<x<<" y="<<y<<" expected=0x"<<std::hex<<expected_c<<" actual=0x"<<out_colors[at]<<std::dec<<'\n';}
   if(out_depths[at]!=expected_d){if(depth_mismatches++<16)std::cerr<<(exact_displayed?"1x AA":"4x AA")<<" depth mismatch x="<<x<<" y="<<y<<" expected="<<expected_d<<" actual="<<out_depths[at]<<'\n';}
  }
  require(color_mismatches==0 && depth_mismatches==0,exact_displayed?"1x AA segmented words differ from CPU 1x reference":"4x AA segmented words differ from CPU reference");
  const auto view=backend.hires_view(kAaFrame,kSegStride);
  require(view && view.readers && view.scale==4u && view.stride==kSegStride && view.width==kSegStride && view.rows==kSegRows,"Missing 4x AA segmented presentation plane");
  const unsigned pitch=view.stride*view.scale;
  unsigned view_mismatches=0;
  for(unsigned y=0;y<hi_rows;++y)for(unsigned x=0;x<hi_stride;++x){
   const std::uint32_t expected_word=seg_view_word(hi_color[std::size_t(y)*hi_stride+x],view.rgba);
   const std::uint32_t actual=view.pixels[std::size_t(y)*pitch+x];
   if(actual!=expected_word && view_mismatches++<16)
    std::cerr<<"4x AA sample mismatch x="<<(x/4u)<<" y="<<(y/4u)<<" sample="<<(x%4u)<<","<<(y%4u)<<" expected=0x"<<std::hex<<expected_word<<" actual=0x"<<actual<<std::dec<<'\n';
  }
  require(view_mismatches==0,"4x AA per-sample presentation differs from CPU reference");
  ++comparisons;++segmented_cases;
  std::cout<<"Exact 4x blend regression: class 6 0xAA fixA/fixB, class 8 projected A2, class 9 untextured 2D, linear/nearest, alpha/depth, dirty tiles, ordered class 0\n";
 }
 psprecomp::GuestMemory failure_memory;const auto capture=kon::NativeDrawCapture::read(root/"analysis/native_actual_small_quad_en.kondraw",failure_memory);
 std::vector<std::uint8_t> initial(failure_memory.vram_bytes().begin(),failure_memory.vram_bytes().end());FailingRaster failing;kon::NativeRenderer renderer(failure_memory);renderer.set_gpu_raster(&failing);auto state=capture.state;bool caught=false;
 try{renderer.draw(state,capture.kind,capture.count);}catch(const std::runtime_error&){caught=true;}
 require(caught && std::equal(initial.begin(),initial.end(),failure_memory.vram_bytes().begin()),"Failed raster published guest VRAM");
 std::ofstream report(argv[2]);report<<"{\"native_textured_raster_verified\":true,\"full_vram_comparisons\":"<<comparisons<<",\"bytes_compared_each_time\":2097152,\"actual_gpu_submissions\":"<<backend.raster_submissions()<<",\"covered\":"<<covered<<",\"drawn\":"<<drawn<<",\"failure_before_vram_commit_verified\":true,\"selected_adapter\":\""<<backend.adapter()<<"\",\"ownership_access_cases\":"<<ownership_cases<<",\"bounded_capacity_draws_verified\":1100,\"segmented_4x_cases\":"<<segmented_cases<<",\"segmented_4x_dispatches\":"<<segmented_dispatches<<",\"segmented_4x_barriers\":"<<segmented_barriers<<",\"full_song_verified\":false,\"complete_gpu_renderer\":false}\n";
 std::cout<<"PASS: own GPU textures, perspective, filtering, blend, alpha, depth, 4x segment regression and exact captured VRAM; adapter="<<backend.adapter()<<'\n';return 0;
}catch(const std::exception& error){psprecomp::set_native_vram_access_hook(nullptr,nullptr,nullptr);std::cerr<<error.what()<<'\n';
 if(argc==3){std::string escaped;for(const char* p=error.what();*p;++p){if(*p=='"'||*p=='\\')escaped.push_back('\\');if(static_cast<unsigned char>(*p)>=0x20u)escaped.push_back(*p);}
  std::ofstream report(argv[2]);report<<"{\"native_textured_raster_verified\":false,\"error\":\""<<escaped<<"\"}\n";}
 return 1;}}

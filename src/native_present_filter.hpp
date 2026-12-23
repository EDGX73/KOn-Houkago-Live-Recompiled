#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#if defined(__ANDROID__) && defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace kon {
// A finished enlarged frame as an R5G6B5 image of the rasterizer's device
// (layout SHADER_READ_ONLY_OPTIMAL). `edges`: the staircase smoothing is still
// to be applied. The image is not reused or freed while any copy of `hold`
// lives: keep one until the GPU has finished reading it.
struct NativePresentImage {
    void* image_view=nullptr; // VkImageView
    unsigned width=0,height=0;bool edges=true;
    std::shared_ptr<void> hold;
    explicit operator bool()const{return image_view!=nullptr;}
};
// Frames already in GPU memory, shown from there without a copy: samples of
// the host buffer in the target's channel order, an image, or both.
struct ScanoutDirect {const std::uint32_t* samples=nullptr;unsigned stride=0;NativePresentImage image{};};
// A tightly packed BGRA target by default. Android can also compose straight
// into a padded RGBA window buffer without an intermediate full-frame copy.
struct ScanoutTarget {
    std::uint32_t* pixels;
    unsigned stride;
    bool rgba;
    // Set by a target that can read such frames. With null `pixels` it only
    // asks whether the frame is one of them.
    ScanoutDirect* direct=nullptr;
    ScanoutTarget(std::uint32_t* data,unsigned pitch=0,bool swap=false):pixels(data),stride(pitch),rgba(swap){}
    static constexpr std::uint32_t swap_rb(std::uint32_t p){
        return (p&0xff00ff00u)|((p&0xffu)<<16u)|((p>>16u)&0xffu);
    }
    void copy_row(std::uint32_t* out,const std::uint32_t* in,unsigned count)const{
        if(!rgba)std::memcpy(out,in,std::size_t(count)*sizeof(*out));
        else for(unsigned x=0;x<count;++x)out[x]=swap_rb(in[x]);
    }
};
using ScanoutCompose=std::function<void(ScanoutTarget)>;

// Lightweight fallback for an original-resolution scanout (CPU or 1x).
// Reconstruct only diagonal corners with two agreeing neighbours. A thin
// horizontal/vertical glyph, a lone dot and a flat fill are left untouched.
inline void enlarge_scanout_2x(const std::uint32_t* src,unsigned w,unsigned h,std::uint32_t* dst,unsigned pitch=0){
    if(!src || !dst || !w || !h)return;
    if(!pitch)pitch=w*2u;
    if(pitch<w*2u)return;
    const auto mean=[](std::uint32_t a,std::uint32_t b){
        return (a&b)+(((a^b)&0xfefefefeu)>>1);
    };
    const auto luma=[](std::uint32_t c){
        return int((c&255u)+2*((c>>8)&255u)+((c>>16)&255u));
    };
    for(unsigned y=0;y<h;++y){
        const auto* row=src+std::size_t(y)*w;
        const auto* above=y?row-w:row;
        const auto* below=y+1<h?row+w:row;
        auto* top=dst+std::size_t(y)*2*pitch;
        auto* bottom=top+pitch;
        unsigned x=0;
#if defined(__ANDROID__) && defined(__aarch64__)
        // Four independent pixels. Keep the two rounded-down byte averages
        // separate so the result matches the scalar filter, including alpha.
        const auto light=[](uint32x4_t p){
            const auto mask=vdupq_n_u32(255);
            return vaddq_u32(vaddq_u32(vandq_u32(p,mask),vandq_u32(vshrq_n_u32(p,16),mask)),
                             vshlq_n_u32(vandq_u32(vshrq_n_u32(p,8),mask),1));
        };
        for(;x+4<w;x+=4){
            const auto m=vld1q_u32(row+x),n=vld1q_u32(above+x),s=vld1q_u32(below+x);
            const auto l=x?vld1q_u32(row+x-1):vextq_u32(vdupq_n_u32(row[0]),m,3);
            const auto r=vld1q_u32(row+x+1);
            const auto ln=light(n),ls=light(s),ll=light(l),lr=light(r);
            const auto edge=vcgeq_u32(vminq_u32(vabdq_u32(ln,ls),vabdq_u32(ll,lr)),vdupq_n_u32(56));
            uint32x4x2_t a={{m,m}},b={{m,m}};
            if(vmaxvq_u32(edge)){
                const auto lm=light(m);
                const auto blend=[&](auto u,auto v,auto lu,auto lv){
                    const auto d=vaddq_u32(vabdq_u32(lu,lm),vabdq_u32(lv,lm));
                    const auto use=vandq_u32(edge,vcgeq_u32(d,vmaxq_u32(vdupq_n_u32(112),vshlq_n_u32(vabdq_u32(lu,lv),2))));
                    const auto avg=vhaddq_u8(vreinterpretq_u8_u32(u),vreinterpretq_u8_u32(v));
                    return vbslq_u32(use,vreinterpretq_u32_u8(vhaddq_u8(vreinterpretq_u8_u32(m),avg)),m);
                };
                a.val[0]=blend(n,l,ln,ll);a.val[1]=blend(n,r,ln,lr);
                b.val[0]=blend(s,l,ls,ll);b.val[1]=blend(s,r,ls,lr);
            }
            vst2q_u32(top+x*2,a);vst2q_u32(bottom+x*2,b);
        }
#endif
        for(;x<w;++x){
            const auto m=row[x],n=above[x],s=below[x],l=row[x?x-1:x],r=row[x+1<w?x+1:x];
            const unsigned k=x*2;
            top[k]=top[k+1]=bottom[k]=bottom[k+1]=m;
            if(n==s || l==r)continue;
            const int lm=luma(m),ln=luma(n),ls=luma(s),ll=luma(l),lr=luma(r);
            if(std::min(std::abs(ln-ls),std::abs(ll-lr))<56)continue;
            const auto corner=[&](auto a,auto b,int la,int lb){
                const int d=std::abs(la-lm)+std::abs(lb-lm);
                if(d<112 || std::abs(la-lb)*4>d)return m;
                return mean(m,mean(a,b));
            };
            top[k]=corner(n,l,ln,ll);top[k+1]=corner(n,r,ln,lr);
            bottom[k]=corner(s,l,ls,ll);bottom[k+1]=corner(s,r,ls,lr);
        }
    }
}
}

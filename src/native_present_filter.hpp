#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace kon {
// Lightweight fallback for an original-resolution scanout (CPU or 1x).
// Reconstruct only diagonal corners with two agreeing neighbours. A thin
// horizontal/vertical glyph, a lone dot and a flat fill are left untouched.
inline void enlarge_scanout_2x(const std::uint32_t* src,unsigned w,unsigned h,std::uint32_t* dst){
    if(!src || !dst || !w || !h)return;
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
        auto* top=dst+std::size_t(y)*4*w;
        auto* bottom=top+2*w;
        for(unsigned x=0;x<w;++x){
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

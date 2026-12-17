#include "native_upscale.hpp"
#include "native_present_filter.hpp"
#include <iostream>
#include <stdexcept>
// Edge-directed enlargement: flat areas and transparent texels are kept, a
// diagonal edge gets intermediate corners (not blocks), straight edges stay
// sharp and the edge steepening never leaves the local range of values.
using namespace kon;
static void check(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
static void check_request_order(){
    constexpr unsigned size=16;
    const auto image=[size](unsigned color){
        return std::make_shared<const std::vector<std::uint32_t>>(size,color);
    };
    upscale_detail::UpscaleCache cache(2*size*sizeof(std::uint32_t));
    for(unsigned key=1;key<=5;++key)cache.queue(key);
    // The workers take the newest jobs first. Their completion order must
    // not evict requested images 4 and 5 in favour of stale jobs 1, 2 and 3.
    for(unsigned key=5;key;--key)cache.complete(key,image(key));
    check(!cache.find(3) && !cache.find(2) && !cache.find(1),"Late completion evicted a newer request");
    const auto* four=cache.find(4);
    check(four && *four && (*four)->front()==4,"Missing recently requested upscale");
    const auto held=*four;
    cache.queue(6);cache.queue(7);
    const auto* pending=cache.find(6);
    check(pending && !*pending,"Duplicate request failed to recognize pending work");
    cache.complete(7,image(7));cache.complete(6,image(6));
    check(!cache.find(4) && !cache.find(5) && held->front()==4,"Held upscale invalidated on eviction");
    cache.queue(8);cache.complete(8,image(8));
    check(!cache.find(7) && cache.find(6) && cache.find(8),"Pending request did not update recency");
    cache.queue(9);cache.complete(9,{});
    check(!cache.find(9),"Cancelled upscale could never be requested again");
    cache.queue(9);cache.complete(9,image(9));
    check(cache.find(9) && !cache.find(6) && cache.find(8),"Ready lookup did not update recency");
}
int main(){try{
    check_request_order();
    constexpr unsigned n=16;constexpr std::uint32_t white=0xFFFFFFFFu,red=0xFF0000FFu;
    std::vector<std::uint32_t> flat(n*n,red);
    const auto f2=upscale_edges(flat,n,n,2);check(f2.size()==n*n*4 && std::all_of(f2.begin(),f2.end(),[](auto p){return p==0xFF0000FFu;}),"Flat texture stays flat");
    std::vector<std::uint32_t> clear(n*n,0x00FF00FFu);
    const auto c2=upscale_edges(clear,n,n,2);check(std::all_of(c2.begin(),c2.end(),[](auto p){return (p>>24)==0;}),"Transparent stays transparent");
    // Lower-left triangle red, the rest white: a 45 degree staircase.
    std::vector<std::uint32_t> diag(n*n);for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x)diag[y*n+x]=x<y?red:white;
    const auto d2=upscale_edges(diag,n,n,2);unsigned mixed=0;
    for(const auto p:d2)if(p!=red && p!=white)++mixed;
    check(mixed>=n,"Diagonal edge corners are blended");
    // Far from the edge nothing changes.
    check(d2[(2*n-1)*0+2*n-1]==white && d2[(2*n-1)*2*n]==red,"Areas away from the edge are kept");
    const auto d4=upscale_edges(diag,n,n,4);check(d4.size()==n*n*16 && d4[0]==white && d4[(4*n-1)*4*n]==red,"4x keeps the areas away from the edge");
    for(const auto p:d4)check(((p&255u)==255u),"Steepened values stay inside the local range");
    // A straight vertical edge stays straight.
    std::vector<std::uint32_t> half(n*n);for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x)half[y*n+x]=x<n/2?red:white;
    const auto h2=upscale_edges(half,n,n,2);for(unsigned y=0;y<2*n;++y)for(unsigned x=0;x<2*n;++x)check(h2[y*2*n+x]==(x<n?red:white),"Straight edges stay sharp");
    std::vector<std::uint32_t> screen(4*n*n);
    enlarge_scanout_2x(half.data(),n,n,screen.data());
    check(screen==h2,"1x presentation preserves straight edges");
    enlarge_scanout_2x(diag.data(),n,n,screen.data());
    check(std::count_if(screen.begin(),screen.end(),[&](auto v){return v!=red && v!=white;})>=n,"1x staircase coverage");
    check(std::all_of(screen.begin(),screen.end(),[](auto p){return (p&0xff0000ffu)==0xff0000ffu;}),"Opaque scanout, no cross-channel bleed");
    std::array<std::uint32_t,4> dot{};
    enlarge_scanout_2x(&red,1,1,dot.data());
    check(std::all_of(dot.begin(),dot.end(),[&](auto p){return p==red;}),"Clamped singleton");
    // Android now converts the source once and expands directly into a padded window.
    constexpr unsigned pitch=2*n+9;
    std::vector<std::uint32_t> padded(pitch*n*2,0x12345678u);
    for(unsigned i=0;i<diag.size();++i)diag[i]=0xff000000u|((i*0x321db9u)&0xffffffu);
    enlarge_scanout_2x(diag.data(),n,n,screen.data());
    for(auto& p:diag)p=ScanoutTarget::swap_rb(p);
    enlarge_scanout_2x(diag.data(),n,n,padded.data(),pitch);
    for(unsigned y=0;y<n*2;++y)for(unsigned x=0;x<pitch;++x)
        check(padded[y*pitch+x]==(x<n*2?ScanoutTarget::swap_rb(screen[y*2*n+x]):0x12345678u),
              "Changing channel order before expansion changed the output or row padding");
    std::cout<<"PASS: edge-directed 2x/4x texture enlargement ("<<mixed<<" blended corners on the diagonal)\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}

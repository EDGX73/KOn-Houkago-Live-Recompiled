#include "native_texture.hpp"
#include "native_renderer.hpp"
#include "test_directory.hpp"
#include <cstdio>
#include <cstring>
#include <iostream>
#include <stdexcept>
void check(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
static void check_partial_palette(psprecomp::GuestMemory& memory){
    // Loading only the first 32 bytes retains the remaining palette bytes.
    // HD packs hash the loaded prefix, so the two draws can use different art.
    const kon::test::TestDirectory fixture;
    const auto& folder=fixture.path();
    std::filesystem::create_directory(folder/"textures");
    std::ofstream(folder/"textures.ini")<<"[options]\nhash=xxh64\nignoreAddress=true\n";
    kon::GeState state;
    auto& r=state.registers;
    r[0xA0]=0x820000;r[0xA8]=0x080008;r[0xB8]=0x303;r[0xC3]=5;r[0xC5]=0xff03;
    std::array<std::uint8_t,64> data{};
    for(unsigned i=0;i<data.size();++i){
        data[i]=i%8;memory.store8(0x08820000u+i,data[i]);state.clut[i]=i+1;
    }
    const auto digest=kon::pack::data_hash(data,8,8,8,8,false);
    for(unsigned size:{32u,64u}){
        const auto top=0x303u^kon::pack::hash32(kon::pack::Bytes(state.clut).first(size))^r[0xC5];
        char name[40];std::snprintf(name,sizeof(name),"00000000%08x%08x.png",top,digest);
        std::ofstream(folder/"textures"/name)<<"fixture";
    }
    auto& mods=kon::TextureMods::instance();
    check(mods.load({{"hd",folder,true}},nullptr)==2,"Synthetic pack was not indexed");
    kon::NativeTexture::Cache cache;
    cache.set_epoch(5);
    state.clut_loaded_bytes=64;
    kon::NativeTexture whole(memory,state);
    check(whole.prepare_cache(cache) && whole.pack_key().id,"Missing full palette replacement");
    cache.pin(whole.decoded_token());
    state.clut_loaded_bytes=32;
    kon::NativeTexture partial(memory,state);
    partial.prepare_cache(cache);
    const auto expected=mods.identify(data,8,8,8,8,0x303,kon::pack::Bytes(state.clut).first(32),r[0xC5]);
    check(expected.id && expected!=whole.pack_key() && partial.pack_key()==expected,
          "Shorter CLUT load reused the previous HD texture");
    check(whole.decoded_token()!=partial.decoded_token(),"Different HD replacements shared one GPU token");
    check(whole.sample(0,0,false)==partial.sample(0,0,false),"A shorter palette write changed retained texels");
    cache.unpin(whole.decoded_token());
    kon::NativeTexture same(memory,state);
    check(!same.prepare_cache(cache) && same.pack_key()==expected,"Repeated palette prefix missed the cache");
    state.clut[0]^=1;
    kon::NativeTexture changed(memory,state);
    check(changed.prepare_cache(cache) && !changed.pack_key().id,"New palette contents kept an obsolete replacement");
    r[0xC3]=3;
    kon::NativeTexture direct(memory,state);direct.prepare_cache(cache);
    state.clut_loaded_bytes=64;
    kon::NativeTexture unchanged(memory,state);
    check(!unchanged.prepare_cache(cache),"Direct color depends on an unrelated CLUT load");
    mods.load({},nullptr);
}
int main(){try{
    psprecomp::GuestMemory memory;kon::GeState s;auto& r=s.registers;constexpr std::uint32_t image=0x08820000u;
    r[0xA0]=0x820000;r[0xA8]=0x080004;r[0xB8]=0x0102;r[0xC3]=3;
    memory.store32(image,0xFF0000FFu);memory.store32(image+4,0xFF00FF00u);memory.store32(image+16,0xFFFF0000u);memory.store32(image+20,0xFFFFFFFFu);memory.store32(image+12,0xFF123456u);
    // SIMD products are unsigned 16-bit (at most 256*255); saturation occurs
    // after the original /128 or /256 truncation, with alpha never doubled.
    for(unsigned flags:{0u,0x100u,0x10000u,0x10100u}){
        r[0xC9]=flags;kon::NativeTexture combine_texture(memory,s);
        for(unsigned c=0;c<256;++c)for(unsigned t=0;t<256;++t){
            const unsigned vertex=(c<<24u)|(((c*71u)&255u)<<16u)|(((c*37u)&255u)<<8u)|c;
            const unsigned texel=(t<<24u)|(((t*53u)&255u)<<16u)|(((t*19u)&255u)<<8u)|t;
            check(combine_texture.combine(vertex,texel)==combine_texture.combine_generic(vertex,texel),"SIMD texture modulation changed rounding, saturation, RGB or alpha");
        }
    }
    r[0xC9]=0;
    const auto check_cache=[&](kon::NativeTexture& texture){
        const std::array<double,12> coordinates{-2.0625,-.063,-.01,0,.5,.9375,1,1.0625,3.5,4.5,9.5,18.5};
        std::vector<std::uint32_t> reference;
        for(bool linear:{false,true})for(auto v:coordinates)for(auto u:coordinates)reference.push_back(texture.sample(u,v,linear));
        std::vector<std::uint32_t> decoded;texture.prepare_cache(decoded);std::size_t index=0;
        for(bool linear:{false,true})for(auto v:coordinates)for(auto u:coordinates)check(texture.sample(u,v,linear)==reference[index++],"Prepared texture cache changed texels, palette, swizzle, wrap, clamp or filtering");
        check(decoded.size()==texture.decoded_texel_count(),"Decoded texture dimensions changed");
        kon::NativeTexture::Cache cache(2);
        kon::NativeTexture first(memory,s),second(memory,s);
        check(first.prepare_cache(cache) && !second.prepare_cache(cache),"Unchanged texture was decoded twice");
        index=0;for(bool linear:{false,true})for(auto v:coordinates)for(auto u:coordinates)check(second.sample(u,v,linear)==reference[index++],"Persistent decoded texture changed filtering");
        const auto previous=memory.load8(image);memory.store8(image,previous^0x11u);
        kon::NativeTexture changed(memory,s),uncached(memory,s);
        check(changed.prepare_cache(cache),"Original program texture write did not invalidate the cache");
        for(bool linear:{false,true})for(auto v:coordinates)for(auto u:coordinates)check(changed.sample(u,v,linear)==uncached.sample(u,v,linear),"Modified texture reused stale pixels");
        memory.store8(image,previous);
        kon::NativeTexture restored(memory,s);check(restored.prepare_cache(cache),"Restored source bytes reused a different decoded image");
        if((s.registers[0xC3]&15u)>=4u && (s.registers[0xC3]&15u)<=7u){
            const auto saved=s.clut;
            for(auto& byte:s.clut)byte^=0x11u;
            kon::NativeTexture palette_changed(memory,s),palette_reference(memory,s);
            check(palette_changed.prepare_cache(cache),"Retained palette change failed to invalidate decoded texels");
            for(bool linear:{false,true})for(auto v:coordinates)for(auto u:coordinates)check(palette_changed.sample(u,v,linear)==palette_reference.sample(u,v,linear),"Palette change reused stale colors");
            s.clut=saved;
        }
        const auto old_address=s.registers[0xA0];
        for(unsigned offset:{0x1000u,0x2000u}){
            memory.store32(0x08820000u+offset,0x12345678u+offset);
            s.registers[0xA0]=old_address+offset;kon::NativeTexture other(memory,s);check(other.prepare_cache(cache),"Different image address reused the old image");
        }
        s.registers[0xA0]=old_address;
        check(cache.entries()==2 && cache.resident_bytes()<=8u*1024u*1024u,"Texture cache exceeded its entry or byte budget");
        kon::NativeTexture evicted(memory,s);check(evicted.prepare_cache(cache),"Evicted texture reused freed storage");
    };
    kon::NativeTexture rgba(memory,s);
    check(rgba.sample(0.5,0.5,false)==0xFF0000FFu && rgba.sample(0.5,0.5,true)==0xFF0000FFu,"Direct texture channel packing or texel center failed");
    check(rgba.sample(1,1,true)==0xFF7F7F7Fu,"Four-sample bilinear filtering failed");
    check(rgba.sample(-0.01,0.5,false)==0xFF0000FFu && rgba.sample(-0.063,0.5,false)==0xFF123456u,"Negative texel coordinates lost truncation-to-sixteenths semantics");
    check(rgba.sample(4.5,0.5,false)==0xFF0000FFu,"Repeated texture coordinates failed");r[0xC7]=0x101;
    check(rgba.sample(4.5,0.5,false)==0xFF123456u,"Clamped texture coordinates failed");r[0xC9]=0x100;
    check(rgba.combine(0xFFFFFFFFu,0xFF123456u)==0xFF123456u,"White texture modulation changed sampled colors");
    for(unsigned value=0;value<256;++value){
        const auto texel=(value<<24u)|((255u-value)<<16u)|(value<<8u)|value;
        for(const auto alpha_mode:{0u,0x100u}){
            r[0xC9]=alpha_mode;
            check(rgba.combine(0xFFFFFFFFu,texel)==((texel&0xFFFFFFu)|(alpha_mode?(texel&0xFF000000u):0xFF000000u)),"White modulation changed alpha or channel extremes");
            r[0xC9]=alpha_mode|3u;
            check(rgba.combine(0x46123456u,texel)==((texel&0xFFFFFFu)|(alpha_mode?(texel&0xFF000000u):0x46000000u)),"Texture replacement did not retain selected alpha source");
        }
    }
    r[0xC9]=0x10100;
    check(rgba.combine(0xFFFFFFFFu,0x40107F80u)==0x4020FEFFu,"Double-color modulation identity ignored saturation or alpha");
    memory.store32(image,0xFF0D0D0Du);memory.store32(image+4,0xFF565656u);
    memory.store32(image+16,0xFF313131u);memory.store32(image+20,0xFFDBDBDBu);
    check(rgba.sample(0.9375,1.0625,true)==0xFF585858u,"Bilinear horizontal truncation was deferred until the final sum");
    // Extreme independent RGBA channels catch carry between packed lanes.
    const std::array<unsigned,4> extremes{0x00FF00FFu,0xFF00FF00u,0xFE01FD02u,0x03FC04FBu};
    memory.store32(image,extremes[0]);memory.store32(image+4,extremes[1]);memory.store32(image+16,extremes[2]);memory.store32(image+20,extremes[3]);
    for(unsigned fy=0;fy<16;++fy)for(unsigned fx=0;fx<16;++fx){
        unsigned expected=0;
        for(unsigned channel=0;channel<4;++channel){
            const auto value=[&](unsigned n){return (extremes[n]>>(channel*8u))&255u;};
            const auto upper=(value(0)*(16-fx)+value(1)*fx)/16,lower=(value(2)*(16-fx)+value(3)*fx)/16;
            expected|=((upper*(16-fy)+lower*fy)/16)<<(channel*8u);
        }
        check(rgba.sample(.5+fx/16.0,.5+fy/16.0,true)==expected,"Packed bilinear channel carry or stage truncation changed pixels");
    }
    {kon::NativeTexture cached_rgba(memory,s);check_cache(cached_rgba);}
    r[0xA8]=0x080020;r[0xB8]=0x0405;r[0xC3]=5;r[0xC2]=1;r[0xC5]=0xFF02;
    s.clut[2]=0x0F;s.clut[3]=0xF0;memory.store8(image+402,1);
    kon::NativeTexture indexed(memory,s);check(indexed.sample(18.5,9.5,false)==0xFF0000FFu,"Swizzled indexed texture read incorrect tile/4444 palette");
    r[0xC5]=0x01FF02;s.clut[34]=0xF0;s.clut[35]=0xF0;
    check(indexed.sample(18.5,9.5,false)==0xFF00FF00u,"Palette bank offset or retained state failed");
    {kon::NativeTexture cached_indexed(memory,s);check_cache(cached_indexed);}
    r[0xC3]=4;r[0xC2]=0;r[0xC5]=0xFF02;r[0xA8]=0x080020;r[0xB8]=0x0305;
    s.clut[4]=0;s.clut[5]=0xFF;memory.store8(image,0x21);kon::NativeTexture nibbles(memory,s);
    check(nibbles.sample(0.5,0.5,false)==0xFF0000FFu && nibbles.sample(1.5,0.5,false)==0xFFFF0000u,"Four-bit low/high texel nibble order failed");
    {kon::NativeTexture cached_nibbles(memory,s);check_cache(cached_nibbles);}
    // PSP compressed blocks use RGB endpoints in the opposite channel order to GU_PSM_5650.
    r[0xC3]=8;r[0xA8]=0x080008;r[0xB8]=0x0203;
    for(unsigned row=0;row<4;++row)memory.store8(image+row,0xE4);
    memory.store16(image+4,0xF800);memory.store16(image+6,0x001F);
    memory.store32(image+8,0xFFFFFFFF);memory.store16(image+12,0);memory.store16(image+14,0xFFFF);
    kon::NativeTexture compressed(memory,s);
    check(compressed.sample(.5,.5,false)==0xFF0000F8 && compressed.sample(1.5,.5,false)==0xFFF80000,"DXT1 endpoint channel order failed");
    check(compressed.sample(2.5,3.5,false)==0xFF5200A5 && compressed.sample(3.5,2.5,false)==0xFFA50052,"DXT1 four-color interpolation or selector order failed");
    check(compressed.sample(4.5,.5,false)==0,"DXT1 transparent selector or block pitch failed");
    memory.store8(image+8,2);check(compressed.sample(4.5,.5,false)==0xFF7C7E7C,"DXT1 three-color average failed");
    {kon::NativeTexture cached_compressed(memory,s);check_cache(cached_compressed);}
    {
        // DXT3 (9) and DXT5 (10): 16-byte blocks, DXT1 colour part first
        // (always four colours), then the alpha part.
        kon::GeState d=s;auto& dr=d.registers;dr[0xA8]=0x080004;dr[0xB8]=0x0202;
        for(unsigned n=0;n<16;++n)memory.store8(image+n,0);
        memory.store16(image+4,0xF800);memory.store16(image+6,0x001F);
        dr[0xC3]=9;memory.store16(image+8,0xF210);
        kon::NativeTexture dxt3(memory,d);
        check(dxt3.sample(.5,.5,false)==0x000000F8u && dxt3.sample(1.5,.5,false)==0x110000F8u && dxt3.sample(2.5,.5,false)==0x220000F8u && dxt3.sample(3.5,.5,false)==0xFF0000F8u,"DXT3 4-bit alpha rows failed");
        dr[0xC3]=10;memory.store32(image+8,3720u);memory.store16(image+12,0);memory.store8(image+14,200);memory.store8(image+15,100);
        kon::NativeTexture dxt5(memory,d);
        check(dxt5.sample(.5,.5,false)==0xC80000F8u && dxt5.sample(1.5,.5,false)==0x640000F8u && dxt5.sample(2.5,.5,false)==0xB90000F8u && dxt5.sample(3.5,.5,false)==0x720000F8u,"DXT5 interpolated alpha failed");
    }
    {
        // Buffer width 0 (the tutorial screens use it): rows are 16 bytes
        // apart, so a 32-bit texture's texel (5,0) is the one at byte 20.
        kon::GeState zero;auto& zr=zero.registers;zr[0xA0]=0x820000;zr[0xA8]=0x080000;zr[0xB8]=0x0103;zr[0xC3]=3;
        memory.store32(image+20,0xFF445566u);memory.store32(image+16,0xFF778899u);
        kon::NativeTexture narrow(memory,zero);
        check(narrow.sample(5.5,.5,false)==0xFF445566u && narrow.sample(.5,1.5,false)==0xFF778899u,"Zero texture buffer width did not use 16-byte rows");
    }
    {
        // Decoding a whole image gives the pixels of the per-texel path for
        // every format, size, buffer width, swizzle and palette setting.
        std::uint32_t seed=0x2468ACE1u;const auto next=[&]{seed^=seed<<13u;seed^=seed>>17u;seed^=seed<<5u;return seed;};
        for(unsigned n=0;n<0x40000u;n+=4)memory.store32(image+n,next());
        unsigned images=0;
        for(unsigned round=0;round<1200;++round){
            kon::GeState any;auto& ar=any.registers;const unsigned format=round%11u;static constexpr unsigned bits[]={16,16,16,32,4,8,16,32,4,8,8};
            unsigned stride=format>=8?(next()%64u)*4u:next()%256u;const bool swizzled=format<8 && (next()&1u);
            if(swizzled)stride=std::max(1u,stride*bits[format]/128u)*128u/bits[format];
            ar[0xA0]=0x820000u;ar[0xA8]=0x080000u|stride;ar[0xB8]=(next()%9u)|(next()%9u)<<8u;ar[0xC3]=format;ar[0xC2]=swizzled;
            ar[0xC5]=(next()&0x1F0003u)|(next()%32u)<<2u|(next()&0xFF00u);for(auto& byte:any.clut)byte=std::uint8_t(next());
            kon::NativeTexture texture(memory,any);std::vector<std::uint32_t> expected,decoded;
            for(unsigned y=0;y<texture.height();++y)for(unsigned x=0;x<texture.width();++x)expected.push_back(texture.sample_fixed(int(x*16u),int(y*16u),false));
            texture.prepare_cache(decoded);check(decoded==expected,"Whole-image decode differs from the per-texel path");++images;
        }
        check(images==1200,"Whole-image decode coverage");
        memory.store32(image,0xFF102030u);
    }
    {
        // Full-size textures exercise byte-budget eviction independently of
        // the entry limit. Expected pixels come from real modified source RAM.
        kon::GeState large;auto& lr=large.registers;lr[0xA8]=0x080200;lr[0xB8]=0x0909;lr[0xC3]=3;
        kon::NativeTexture::Cache bounded;
        for(unsigned n=0;n<8;++n){const auto address=image+n*0x100000u;
            lr[0xA0]=address&0xFFFFF0u;memory.store32(address,0xFF102030u+n);
            kon::NativeTexture texture(memory,large);check(texture.prepare_cache(bounded),"Full-size distinct texture was not decoded");
            check(texture.sample(.5,.5,false)==0xFF102030u+n,"Budget eviction corrupted retained decoded pixels");
            check(bounded.resident_bytes()<=8u*1024u*1024u && bounded.entries()<=3,"Full-size textures exceeded the byte budget");
        }
    }
    {
        // The GPU cache must retain a working set larger than the old 8 MiB
        // budget, while detecting exact writes and keeping the CPU budget.
        kon::GeState large;auto& lr=large.registers;lr[0xA8]=0x080200;lr[0xB8]=0x0909;lr[0xC3]=3;
        kon::NativeTexture::Cache gpu_working_set(128,64u*1024u*1024u);
        for(unsigned pass=0;pass<2;++pass)for(unsigned n=0;n<8;++n){const auto at=image+n*0x100000u;lr[0xA0]=at&0xFFFFF0u;
            kon::NativeTexture texture(memory,large);check(texture.prepare_cache(gpu_working_set)==(pass==0),"Unchanged GPU working set was decoded again");
            check(texture.sample(.5,.5,false)==0xFF102030u+n,"Retained GPU texture corrupted pixels");
        }
        check(gpu_working_set.entries()==8 && gpu_working_set.resident_bytes()>8u*1024u*1024u && gpu_working_set.resident_bytes()<=64u*1024u*1024u,"GPU cache escaped its larger bounded budget");
        lr[0xA0]=(image+3u*0x100000u)&0xFFFFF0u;memory.store32(image+3u*0x100000u,0x12345678);
        kon::NativeTexture changed(memory,large);check(changed.prepare_cache(gpu_working_set) && changed.sample(.5,.5,false)==0x12345678,"Larger GPU cache ignored original texture write");
    }
    // Draw a real through-mode, UV16/color4444/XYZ16 strip, matching the original layout.
    s={};auto& a=s.registers;a[0x12]=0x80011A;a[0x1E]=1;a[0x9D]=512;a[0xD2]=3;a[0x16]=a[0xD5]=(1u<<10u)|1u;
    a[0xA0]=0x820000;a[0xA8]=0x080002;a[0xB8]=0x0101;a[0xC3]=3;a[0xC9]=0x100;a[0xC6]=0x101;
    const std::uint32_t colors[]={0xFF0000FFu,0xFF00FF00u,0xFFFF0000u,0xFFFFFFFFu};for(unsigned n=0;n<4;++n)memory.store32(image+n*4,colors[n]);
    const auto vertices=0x08810000u;s.vertex_address=vertices;
    for(unsigned n=0;n<4;++n){const unsigned x=(n/2)*2,y=(n%2)*2;const auto p=vertices+n*12;memory.store16(p,x);memory.store16(p+2,y);memory.store16(p+4,0xFFFF);memory.store16(p+6,x);memory.store16(p+8,y);memory.store16(p+10,0);}
    kon::NativeRenderer renderer(memory);check(renderer.draw(s,4,4) && renderer.draw_pixels==4 && s.vertex_address==vertices+48,"Textured strip did not draw actual layout");
    for(unsigned n=0;n<4;++n)check(memory.load32(0x04000000u+((n/2)*512+n%2)*4)==(colors[n]&0xFFFFFFu),"Texture coordinates, channel packing or shared edge failed in framebuffer");
    check_partial_palette(memory);
    {
        // matches() compares every byte exactly through the direct SIMD path
        // and the checked fallback, including tails around 64-byte steps.
        constexpr std::uint32_t base=0x088D0000u;
        std::vector<std::uint8_t> pattern(2080);
        std::uint32_t state=0x9E3779B9u;
        for(auto& byte:pattern){state^=state<<13u;state^=state>>17u;state^=state<<5u;byte=static_cast<std::uint8_t>(state);}
        for(std::size_t n=0;n<pattern.size();++n)memory.store8(base+static_cast<std::uint32_t>(n),pattern[n]);
        const std::array<std::size_t,27> lengths{0,1,2,3,7,15,16,17,31,32,33,47,63,64,65,95,96,97,127,128,129,191,255,256,257,1024,2048};
        for(std::size_t shift:{0u,1u,3u,7u,15u,31u})for(auto length:lengths){
            const auto address=base+static_cast<std::uint32_t>(shift);
            kon::NativeMemoryView direct(memory,address,length);
            kon::NativeMemoryView checked(memory,address,length,false,true);
            check(direct.direct() && !checked.direct(),"Memory view direct/checked setup changed");
            std::vector<std::uint8_t> expected(pattern.begin()+shift,pattern.begin()+shift+length);
            check(direct.matches(expected) && checked.matches(expected),"Identical bytes did not match");
            std::vector<std::uint8_t> longer=expected;longer.push_back(0);
            check(!direct.matches(longer) && !checked.matches(longer),"Longer byte vector matched a shorter view");
            if(length){
                std::vector<std::uint8_t> shorter=expected;shorter.pop_back();
                check(!direct.matches(shorter) && !checked.matches(shorter),"Shorter byte vector matched a longer view");
            }
            const auto check_position=[&](std::size_t pos){
                memory.store8(address+static_cast<std::uint32_t>(pos),static_cast<std::uint8_t>(pattern[shift+pos]^0x01u));
                check(!direct.matches(expected) && !checked.matches(expected),"Changed source byte was ignored");
                memory.store8(address+static_cast<std::uint32_t>(pos),pattern[shift+pos]);
                expected[pos]^=0x80u;
                check(!direct.matches(expected) && !checked.matches(expected),"Changed expected byte was ignored");
                expected[pos]^=0x80u;
            };
            if(length<=129u){for(std::size_t pos=0;pos<length;++pos)check_position(pos);}
            else for(const auto pos:std::array<std::size_t,8>{0u,31u,32u,63u,64u,127u,length/2,length-1})check_position(pos);
            check(direct.matches(expected) && checked.matches(expected),"Restored bytes did not match");
        }
    }
    {
        // Only the palette entries selectable by the palette register affect
        // an indexed decode; identical source bytes copied to another address
        // reuse the decoded image and its GPU token.
        kon::GeState s;auto& r=s.registers;
        r[0xA0]=0x820000;r[0xA8]=0x080008;r[0xB8]=0x0303;r[0xC3]=4;r[0xC5]=0xc5000f03;
        for(unsigned n=0;n<8;++n)memory.store8(image+n,static_cast<std::uint8_t>((2*n&15)|(((2*n+1)&15)<<4)));
        for(unsigned n=0;n<16;++n){const auto color=0xFF000000u|(n*0x00101010u);std::memcpy(s.clut.data()+n*4,&color,4);}
        kon::NativeTexture::Cache cache(8);
        kon::NativeTexture first(memory,s);check(first.prepare_cache(cache),"Indexed texture was not decoded");
        const auto token=first.decoded_token(),first_pixel=first.sample(.5,.5,false);
        s.clut[80]^=0x55u; // entry 20 is outside mask 0x0f
        kon::NativeTexture unused(memory,s);
        check(!unused.prepare_cache(cache),"Unused palette bytes forced a new decode");
        check(unused.decoded_token()==token && unused.sample(.5,.5,false)==first_pixel,"Unused palette change lost decoded image");
        s.clut[0]^=0xFFu; // entry 0 is used by the source
        kon::NativeTexture used(memory,s),used_reference(memory,s);
        check(used.prepare_cache(cache) && used.decoded_token()!=token,"Used palette change did not invalidate the decode");
        for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x)check(used.sample_fixed(int(x*16+8),int(y*16+8),false)==used_reference.sample_fixed(int(x*16+8),int(y*16+8),false),"Used palette change reused stale colors");
        const auto used_token=used.decoded_token();
        for(unsigned n=0;n<32;++n)memory.store8(0x08830000u+n,memory.load8(0x08820000u+n));
        s.registers[0xA0]=0x830000;
        kon::NativeTexture copied(memory,s);
        check(!copied.prepare_cache(cache) && copied.decoded_token()==used_token,"Identical texture copied to another address was decoded again");
        check(copied.sample(.5,.5,false)==used.sample(.5,.5,false),"Copied texture reused different pixels");
        memory.store8(0x08830000u,memory.load8(0x08830000u)^0xFFu);
        kon::NativeTexture moved_changed(memory,s),moved_reference(memory,s);
        check(moved_changed.prepare_cache(cache) && moved_changed.decoded_token()!=used_token,"Changed bytes at moved address reused the old decode");
        check(moved_changed.sample(.5,.5,false)==moved_reference.sample(.5,.5,false),"Changed bytes at moved address reused stale pixels");
    }
    std::cout<<"PASS: original UV16/4444 layout, swizzled/nibble/palette textures, HD pack identity, wrapping, bilinear centers and native textured pixels\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}

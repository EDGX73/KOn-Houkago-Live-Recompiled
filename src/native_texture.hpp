#pragma once
#include <atomic>
#include "ge_queue.hpp"
#include "native_memory_view.hpp"
#include "native_glyphs.hpp"
#include "native_mods.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <optional>
#include <unordered_map>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif
namespace kon {
class NativeTexture {
public:
    NativeTexture(psprecomp::GuestMemory& memory,const GeState& state):memory_(memory),state_(state){
        const auto& r=state.registers;format_=r[0xC3]&15u;stride_=r[0xA8]&0x7FFu;
        width_=1u<<(r[0xB8]&15u);height_=1u<<((r[0xB8]>>8u)&15u);
        address_=(r[0xA0]&0xFFFFF0u)|((r[0xA8]<<8u)&0x0F000000u);
        if(format_>10 || width_>512 || height_>512)throw std::runtime_error("Unsupported native texture format or dimensions: format="+std::to_string(format_)+" width="+std::to_string(width_)+" height="+std::to_string(height_));
        static constexpr unsigned bits[]={16,16,16,32,4,8,16,32,4,8,8};
        // A buffer width of 0 reads rows 16 bytes apart (as PPSSPP does); a
        // width below the texture's makes wider texels run into later rows.
        if(!stride_)stride_=128u/bits[format_];
        if(format_>=8){
            // DXT1 (8): 8-byte blocks; DXT3 (9) and DXT5 (10): 16-byte blocks.
            if((r[0xC2]&1u) || stride_%4u)throw std::runtime_error("Unsupported compressed texture pitch or swizzle");
            const unsigned block_bytes=format_==8?8u:16u;
            bits_=format_==8?4u:8u;row_bytes_=(stride_/4u)*block_bytes;swizzled_=false;
            const auto size=static_cast<std::size_t>(row_bytes_)*((height_+3u)/4u-1u)+((width_+3u)/4u)*block_bytes;
            if(!memory_.contains(address_,size))throw std::runtime_error("Compressed texture outside mapped memory");
            texels_.emplace(memory_,address_,size);
            return;
        }
        bits_=bits[format_];row_bytes_=(stride_*bits_+7u)/8u;
        swizzled_=r[0xC2]&1u;
        if(swizzled_ && (row_bytes_<16 || row_bytes_%16))throw std::runtime_error("Unsupported narrow swizzled texture pitch");
        // Bytes up to the last texel read (the farthest offset for x,y below width,height).
        const auto size=static_cast<std::size_t>(texel_offset(width_-1u,height_-1u))+(bits_>=8u?bits_/8u:1u);
        if(!memory_.contains(address_,size))throw std::runtime_error("Texture image outside mapped memory");
        texels_.emplace(memory_,address_,size);
    }
    static std::uint32_t decode_color(std::uint32_t raw,unsigned format){
        if(format==3)return raw;
        const auto five=[](unsigned v){return (v<<3u)|(v>>2u);};const auto six=[](unsigned v){return (v<<2u)|(v>>4u);};
        if(format==0)return five(raw&31u)|(six((raw>>5u)&63u)<<8u)|(five((raw>>11u)&31u)<<16u)|0xFF000000u;
        if(format==1)return five(raw&31u)|(five((raw>>5u)&31u)<<8u)|(five((raw>>10u)&31u)<<16u)|((raw&0x8000u)?0xFF000000u:0);
        return (raw&15u)*17u|(((raw>>4u)&15u)*17u<<8u)|(((raw>>8u)&15u)*17u<<16u)|(((raw>>12u)&15u)*17u<<24u);
    }
    template<bool ValidateCoordinates=true> std::uint32_t sample(double u,double v,bool linear) const{
        if constexpr(ValidateCoordinates)if(!std::isfinite(u) || !std::isfinite(v) || std::abs(u)>1000000 || std::abs(v)>1000000)throw std::runtime_error("Invalid native texture coordinates");
        // GE texel positions truncate toward zero to sixteenths before
        // choosing texels, including coordinates slightly below zero.
        return sample_fixed(static_cast<int>(u*16.0),static_cast<int>(v*16.0),linear);
    }
    // Texel position in sixteenths (integer rasterizer path, no validation).
    std::uint32_t sample_fixed(int ux,int vy,bool linear) const{
        if(!linear)return fetch(ux>>4,vy>>4);
        const int x=(ux-8)>>4,y=(vy-8)>>4;
        const unsigned fu=(ux-8)&15,fv=(vy-8)&15;
        const std::array<std::uint32_t,4> samples{fetch(x,y),fetch(x+1,y),fetch(x,y+1),fetch(x+1,y+1)};
        // Two 16-bit lanes each hold an 8-bit channel. Weighted sums stay
        // below 4096, so channels cannot carry into each other. Mask after
        // each stage to retain the GE's horizontal truncation exactly.
        constexpr std::uint32_t lanes=0x00FF00FFu;
        const auto pair=[&](unsigned shift){
            const auto a=(samples[0]>>shift)&lanes,b=(samples[1]>>shift)&lanes;
            const auto c=(samples[2]>>shift)&lanes,d=(samples[3]>>shift)&lanes;
            const auto top=((a*(16u-fu)+b*fu)>>4u)&lanes;
            const auto bottom=((c*(16u-fu)+d*fu)>>4u)&lanes;
            return ((top*(16u-fv)+bottom*fv)>>4u)&lanes;
        };
        return pair(0)|(pair(8)<<8u);
    }
    std::span<const std::uint32_t> decoded_pixels()const{return cached_?std::span<const std::uint32_t>(cached_,decoded_texel_count()):std::span<const std::uint32_t>{};}
    unsigned width()const{return width_;}
    unsigned height()const{return height_;}
    std::size_t decoded_texel_count()const{return static_cast<std::size_t>(width_)*height_;}
    // Content token of the cached decode (0: not from a token-tracking cache).
    // Process-wide so tokens never collide between caches; 0 means unknown.
    static std::uint32_t next_decoded_token(){static std::atomic<std::uint32_t> counter{0};auto token=++counter;if(!token)token=++counter;return token;}
    static std::uint64_t& compared_bytes(){static std::uint64_t bytes=0;return bytes;} // diagnostic
    std::uint32_t decoded_token()const{return cached_?cached_token_:0;}
    TextureMods::PackKey pack_key()const{return pack_key_;}
    void prepare_cache(std::vector<std::uint32_t>& storage){
        // One immutable draw only. The caller excludes framebuffer/depth
        // feedback before decoding; the next draw reconstructs this texture.
        cached_=nullptr;cached_token_=0;storage.resize(decoded_texel_count());
        if(!decode_direct(storage.data()))for(unsigned y=0;y<height_;++y)for(unsigned x=0;x<width_;++x)storage[y*width_+x]=fetch(x,y);
        cached_=storage.data();
    }
    // Cache ownership belongs to one renderer. Each draw finishes before the
    // next lookup/eviction, so workers retain an immutable decoded image.
    class Cache {
        friend class NativeTexture;
        struct Entry {
            std::array<std::uint32_t,8> key;
            decltype(GeState::clut) palette{};
            std::vector<std::uint8_t> source;
            std::vector<std::uint32_t> decoded;
            std::uint64_t last_use=0,validated_epoch=0;
            std::uint32_t token=0; // unique per decode: equal tokens mean equal pixels
            TextureMods::PackKey pack_key{};
            std::uint8_t glyph_style=no_glyphs; // button glyphs redrawn for this style
            // Pinned by draws queued for the render thread: never destroyed
            // while pinned. A pinned entry whose source changed turns stale
            // (lookups skip it) and is destroyed when the last pin is released.
            unsigned pins=0;bool stale=false;
            // Other main-RAM addresses whose bytes equalled `source` in an
            // epoch. The game keeps copies of one texture and alternates
            // between them, which moves key[0] back and forth within a frame.
            struct Alias {std::uint32_t address=0;std::uint64_t epoch=0;};
            std::array<Alias,4> aliases{};unsigned next_alias=0;
            bool validated_at(std::uint32_t address,std::uint64_t epoch)const{
                for(const auto& a:aliases)if(a.epoch==epoch && a.address==address)return true;
                return false;
            }
            void remember_alias(){
                for(auto& a:aliases)if(a.address==key[0]){a.epoch=validated_epoch;return;}
                aliases[next_alias]={key[0],validated_epoch};next_alias=(next_alias+1u)%unsigned(aliases.size());
            }
            std::size_t bytes()const{return source.size()+decoded.size()*sizeof(std::uint32_t)+sizeof(palette);}
        };
        std::vector<Entry> entries_;
        // Address and token of every entry, searched several times per draw.
        std::vector<std::uint32_t> addresses_,tokens_;
        std::unordered_map<std::uint32_t,std::size_t> token_index_;
        void erase(std::size_t n){
            token_index_.erase(tokens_[n]);
            const auto last=entries_.size()-1u;
            if(n!=last){
                entries_[n]=std::move(entries_[last]);
                addresses_[n]=addresses_[last];
                tokens_[n]=tokens_[last];
                token_index_[tokens_[n]]=n;
            }
            entries_.pop_back();
            addresses_.pop_back();
            tokens_.pop_back();
        }
        void add(Entry entry){
            const auto index=entries_.size();
            addresses_.push_back(entry.key[0]);
            tokens_.push_back(entry.token);
            token_index_.emplace(entry.token,index);
            entries_.push_back(std::move(entry));
        }
        std::size_t find(std::uint32_t token)const{
            const auto it=token_index_.find(token);
            return it==token_index_.end()?entries_.size():it->second;
        }
        std::uint64_t clock_=0,epoch_=0;
        unsigned limit_;
        std::size_t byte_limit_;
    public:
        explicit Cache(unsigned entries=16,std::size_t budget=8u*1024u*1024u):limit_(std::clamp(entries,1u,512u)),byte_limit_(std::clamp<std::size_t>(budget,1024u*1024u,128u*1024u*1024u)){token_index_.reserve(limit_);}
        std::size_t entries()const{return entries_.size();}
        // Epoch 0 (default) validates bytes on every lookup. A renderer sets a
        // new epoch whenever original code may have run; within one epoch a
        // main-RAM texture validated once cannot change (only GE work runs).
        void set_epoch(std::uint64_t epoch){epoch_=epoch;}
        void pin(std::uint32_t token){const auto n=find(token);if(n==entries_.size())throw std::logic_error("Pinned texture is not cached");++entries_[n].pins;}
        void unpin(std::uint32_t token){
            const auto n=find(token);if(n==entries_.size())return;
            auto& e=entries_[n];if(e.pins)--e.pins;if(!e.pins && e.stale)erase(n);
        }
        std::size_t resident_bytes()const{std::size_t bytes=0;for(const auto& entry:entries_)bytes+=entry.bytes();return bytes;}
        std::uint64_t evictions=0; // diagnostic
    };
    bool prepare_cache(Cache& cache){
        cached_=nullptr;
        const bool indexed=format_>=4u && format_<=7u;
        const auto fmt=indexed?state_.registers[0xC5]:0u;
        // Partial loads retain the rest of the CLUT. Even if every byte is
        // unchanged, a pack hashes just the loaded prefix, including its base.
        // Distinct replacements also need distinct decoded tokens on the GPU.
        unsigned prefix_size=0;
        const bool packed=TextureMods::instance().packed();
        if(indexed && packed){
            const auto base=((fmt>>16u)&31u)*16u*((fmt&3u)==3u?4u:2u);
            prefix_size=std::min<unsigned>(state_.clut.size(),base+state_.clut_loaded_bytes);
        }
        const std::array<std::uint32_t,8> key{address_&0x1FFFFFFFu,width_,height_,stride_,format_,swizzled_?1u:0u,fmt,prefix_size};
        // Only palette entries the palette register can select affect the decode:
        // the game loads shared CLUT pages whose other entries change often.
        // Packed replacements still hash the loaded prefix, so keep comparing
        // the whole palette for them and retain their distinct GPU tokens.
        const unsigned palette_format=fmt&3u,entry_size=palette_format==3u?4u:2u,index_limit=palette_format==3u?255u:511u;
        const unsigned palette_base=((fmt>>16u)&31u)<<4u,palette_mask=(fmt>>8u)&255u;
        const unsigned palette_first=std::min<unsigned>(state_.clut.size(),(palette_base&index_limit)*entry_size);
        const unsigned palette_last=std::min<unsigned>(state_.clut.size(),(((palette_base|palette_mask)&index_limit)+1u)*entry_size);
        const auto palette_matches=[&](const Cache::Entry& entry){
            if(!indexed)return true;
            if(packed)return bytes_equal(entry.palette.data(),state_.clut.data(),state_.clut.size());
            return bytes_equal(entry.palette.data()+palette_first,state_.clut.data()+palette_first,palette_last-palette_first);
        };
        const bool vram=((address_&0x1F000000u)==0x04000000u); // GE output may rewrite VRAM textures
        for(std::size_t n=0;n<cache.entries_.size();++n)if(cache.addresses_[n]==key[0] && !cache.entries_[n].stale && cache.entries_[n].key==key){ // address first: cheap reject
            auto* it=&cache.entries_[n];
            // Exact byte comparison observes direct original-program writes,
            // DMA/file copies and mods without relying on guessed dirty flags.
            const bool trusted=cache.epoch_ && !vram && it->validated_epoch==cache.epoch_;
            if(!trusted)compared_bytes()+=texels_->size();
            // A texture showing button glyphs drawn for another device decodes again.
            const bool glyphs_current=it->glyph_style==no_glyphs || it->glyph_style==current_glyph_style();
            if(glyphs_current && palette_matches(*it) && (trusted || texels_->matches(it->source))){
                it->last_use=++cache.clock_;it->validated_epoch=cache.epoch_;cached_=it->decoded.data();cached_token_=it->token;pack_key_=it->pack_key;return false;
            }
            if(it->pins)it->stale=true;else cache.erase(n);break;
        }
        // The game copies the same texture to different main-RAM addresses.
        // When shape, source bytes and palette match an existing entry, its
        // decoded pixels and GPU token are reusable without decoding again.
        for(std::size_t n=0;n<cache.entries_.size();++n){
            auto* alt=&cache.entries_[n];
            if(alt->stale || alt->key[0]==key[0])continue;
            if(!std::equal(alt->key.begin()+1,alt->key.end(),key.begin()+1))continue;
            if(alt->glyph_style!=no_glyphs && alt->glyph_style!=current_glyph_style())continue;
            if(!palette_matches(*alt))continue;
            // Already compared at this address in this epoch: main RAM has not
            // changed since, and an entry never changes its source.
            if(!(cache.epoch_ && !vram && alt->validated_at(key[0],cache.epoch_))){
                compared_bytes()+=texels_->size();
                if(!texels_->matches(alt->source))continue;
            }
            if((alt->key[0]&0x1F000000u)!=0x04000000u)alt->remember_alias();
            alt->last_use=++cache.clock_;alt->key[0]=key[0];cache.addresses_[n]=key[0];alt->validated_epoch=cache.epoch_;
            cached_=alt->decoded.data();cached_token_=alt->token;pack_key_=alt->pack_key;return false;
        }
        const auto needed=texels_->size()+decoded_texel_count()*sizeof(std::uint32_t)+sizeof(state_.clut);
        if(needed>cache.byte_limit_)throw std::runtime_error("Decoded texture exceeds bounded cache budget");
        while(!cache.entries_.empty() && (cache.entries_.size()>=cache.limit_ || cache.resident_bytes()+needed>cache.byte_limit_)){
            // Oldest unpinned entry; with every entry pinned the budget is exceeded until draws finish.
            auto oldest=cache.entries_.end();
            for(auto it=cache.entries_.begin();it!=cache.entries_.end();++it)if(!it->pins && (oldest==cache.entries_.end() || it->last_use<oldest->last_use))oldest=it;
            if(oldest==cache.entries_.end())break;
            cache.erase(std::size_t(oldest-cache.entries_.begin()));++cache.evictions;
        }
        typename Cache::Entry entry;entry.key=key;if(indexed)entry.palette=state_.clut;
        texels_->snapshot(entry.source);prepare_cache(entry.decoded);entry.last_use=++cache.clock_;entry.validated_epoch=cache.epoch_;
        if(glyph_candidate(width_,height_) || texture_dump_enabled() || TextureMods::instance().active()){
            const auto hash=texture_hash(entry.decoded,width_,height_);
            dump_decoded_texture(entry.decoded,width_,height_,hash);
            if(const auto replacement=TextureMods::instance().find(hash,width_,height_))entry.decoded=*replacement; // mods/<name>/textures
            else if(format_<8 && !has_button_glyphs(hash,width_,height_)){
                entry.pack_key=TextureMods::instance().identify(entry.source,width_,height_,stride_,bits_,
                    state_.registers[0xB8]&0x0f0fu,pack::Bytes(state_.clut).first(prefix_size),fmt);
            }
            // Glyphs follow the original layout, also on a replaced texture.
            if(has_button_glyphs(hash,width_,height_)){entry.glyph_style=current_glyph_style();apply_button_glyphs(entry.decoded,width_,height_,hash,entry.glyph_style);}
        }
        entry.token=next_decoded_token();
        pack_key_=entry.pack_key;
        cache.add(std::move(entry));cached_=cache.entries_.back().decoded.data();cached_token_=cache.entries_.back().token;return true;
    }
    bool parallel_safe(const NativeMemoryView& color,const NativeMemoryView& depth)const{
        return texels_ && texels_->direct() && !texels_->overlaps(color) && !texels_->overlaps(depth);
    }
    template<bool Fast=true> std::uint32_t combine(std::uint32_t vertex,std::uint32_t texture) const{
#if defined(__SSE2__)
        if constexpr(Fast){
            const auto function=state_.registers[0xC9];
            if((function&7u)==0u){
                const auto zero=_mm_setzero_si128();
                const auto c=_mm_unpacklo_epi8(_mm_cvtsi32_si128(static_cast<int>(vertex)),zero);
                const auto t=_mm_unpacklo_epi8(_mm_cvtsi32_si128(static_cast<int>(texture)),zero);
                const auto product=_mm_mullo_epi16(_mm_add_epi16(c,_mm_set1_epi16(1)),t);
                const bool doubled=function&0x10000u,rgba=function&0x100u;
                const auto scaled=doubled?_mm_srli_epi16(product,7):_mm_srli_epi16(product,8);
                const auto bytes=_mm_packus_epi16(scaled,zero);
                const auto rgb=static_cast<std::uint32_t>(_mm_cvtsi128_si32(bytes))&0xFFFFFFu;
                const auto alpha=rgba?((vertex>>24u)+1u)*(texture>>24u)/256u:vertex>>24u;
                return rgb|(alpha<<24u);
            }
        }
#endif
        return combine_generic(vertex,texture);
    }
    std::uint32_t combine_generic(std::uint32_t vertex,std::uint32_t texture) const{
        const auto mode=state_.registers[0xC9]&7u;const bool rgba=state_.registers[0xC9]&0x100u,doubled=state_.registers[0xC9]&0x10000u;
        // Exact identities avoid repeated channel arithmetic for ordinary
        // white UI modulation and non-doubled replacement draws.
        if(!doubled && mode==3)return (texture&0xFFFFFFu)|(rgba?(texture&0xFF000000u):(vertex&0xFF000000u));
        if(!doubled && mode==0 && vertex==0xFFFFFFFFu)return rgba?texture:(texture|0xFF000000u);
        std::uint32_t color=0;
        for(unsigned shift:{0u,8u,16u}){
            const unsigned c=(vertex>>shift)&255u,t=(texture>>shift)&255u,environment=(state_.registers[0xCA]>>shift)&255u,alpha=texture>>24u;
            unsigned value=0;
            switch(mode){
            case 0:value=(c+1u)*t/(doubled?128u:256u);break;
            case 1:value=rgba?(c*(255u-alpha)+t*alpha)/255u:t;if(doubled)value*=2u;break;
            case 2:value=((255u-t)*c+t*environment+255u)/(doubled?128u:256u);break;
            case 3:value=t*(doubled?2u:1u);break;
            case 4:value=(c+t)*(doubled?2u:1u);break;
            default:throw std::runtime_error("Unsupported native texture function");
            }
            color|=std::min(value,255u)<<shift;
        }
        const unsigned alpha=!rgba || mode==1?vertex>>24u:mode==3?texture>>24u:((vertex>>24u)+1u)*(texture>>24u)/256u;
        return color|(alpha<<24u);
    }
    // Whole image at once, same pixels as fetch(): one by one a 512x512 texture
    // took 20 ms of the game thread on a phone, a visible stutter each time a
    // new one appeared. False when the source is not plainly addressable.
    bool decode_direct(std::uint32_t* out)const{
        if(!texels_->direct())return false;
        const auto* source=texels_->data();
        if(format_>=8){
            for(unsigned by=0;by<height_;by+=4)for(unsigned bx=0;bx<width_;bx+=4){
                std::uint32_t texels[16];decode_block(source+(by/4u)*row_bytes_+(bx/4u)*(format_==8?8u:16u),texels);
                // Textures narrower than a block use its first columns and rows.
                for(unsigned y=by;y<std::min(by+4u,height_);++y)for(unsigned x=bx;x<std::min(bx+4u,width_);++x)out[y*width_+x]=texels[(y-by)*4u+x-bx];
            }
            return true;
        }
        const bool indexed=format_>=4;
        std::array<std::uint32_t,256> palette;
        if(indexed && bits_<=8u)for(unsigned raw=0;raw<(1u<<bits_);++raw)palette[raw]=indexed_color(raw);
        // Swizzled rows are stored in pieces of 16 bytes, 128 bytes apart.
        const unsigned piece=swizzled_?std::min(width_,128u/bits_):width_;
        for(unsigned y=0;y<height_;++y){
            auto* row=out+std::size_t(y)*width_;
            for(unsigned x=0;x<width_;x+=piece){
                const auto* in=source+texel_offset(x,y);auto* to=row+x;
                if(bits_==4)for(unsigned n=0;n<piece;++n)to[n]=palette[(in[n/2u]>>(n&1u)*4u)&15u];
                else if(bits_==8)for(unsigned n=0;n<piece;++n)to[n]=palette[in[n]];
                else if(bits_==16)for(unsigned n=0;n<piece;++n){std::uint16_t raw;std::memcpy(&raw,in+n*2u,2);to[n]=indexed?indexed_color(raw):decode_color(raw,format_);}
                else if(indexed)for(unsigned n=0;n<piece;++n){std::uint32_t raw;std::memcpy(&raw,in+n*4u,4);to[n]=indexed_color(raw);}
                else std::memcpy(to,in,std::size_t(piece)*4u);
            }
        }
        return true;
    }
private:
    psprecomp::GuestMemory& memory_;const GeState& state_;unsigned format_,width_,height_,stride_,bits_,row_bytes_;std::uint32_t address_;bool swizzled_;
    std::optional<NativeMemoryView> texels_;
    const std::uint32_t* cached_=nullptr;std::uint32_t cached_token_=0;
    TextureMods::PackKey pack_key_{};
    unsigned texel_offset(unsigned x,unsigned y) const{
        const unsigned byte_x=x*bits_/8u;
        return swizzled_?(y/8u)*row_bytes_*8u+(byte_x/16u)*128u+(y%8u)*16u+byte_x%16u:y*row_bytes_+byte_x;
    }
    std::uint32_t fetch(int x,int y) const{
        const auto wrap=state_.registers[0xC7];
        x=wrap&1u?std::clamp(x,0,static_cast<int>(width_)-1):x&static_cast<int>(width_-1u);
        y=wrap&0x100u?std::clamp(y,0,static_cast<int>(height_)-1):y&static_cast<int>(height_-1u);
        if(cached_)return cached_[static_cast<unsigned>(y)*width_+static_cast<unsigned>(x)];
        if(format_>=8){
            // PSP DXT: each block starts with the DXT1 colour part (four selector
            // bytes, then two little-endian RGB565 endpoints). DXT3 adds four
            // 16-bit rows of 4-bit alpha; DXT5 a 48-bit index field (32 bits,
            // then 16) and the two alpha endpoints. DXT3/5 colours always use
            // the four-colour mode, as PPSSPP decodes them.
            const unsigned block_bytes=format_==8?8u:16u;
            const auto block=(static_cast<unsigned>(y)/4u)*row_bytes_+(static_cast<unsigned>(x)/4u)*block_bytes;
            const unsigned selector=(texels_->load8(block+(y&3))>>((x&3)*2u))&3u;
            const unsigned first=texels_->load16(block+4u),second=texels_->load16(block+6u);
            const bool three_colour=format_==8 && first<=second;
            if(selector==3u && three_colour)return 0;
            std::uint32_t alpha=255u;
            if(format_==9)alpha=((texels_->load16(block+8u+(y&3)*2u)>>((x&3)*4u))&15u)*17u;
            else if(format_==10){
                const std::uint64_t indices=std::uint64_t(texels_->load32(block+8u))|(std::uint64_t(texels_->load16(block+12u))<<32u);
                const unsigned a0=texels_->load8(block+14u),a1=texels_->load8(block+15u),i=unsigned((indices>>(((y&3)*4u+(x&3))*3u))&7u);
                alpha=i==0?a0:i==1?a1:a0>a1?((8u-i)*a0+(i-1u)*a1)/7u:i==6?0u:i==7?255u:((6u-i)*a0+(i-1u)*a1)/5u;
            }
            const auto unpack=[](unsigned word){return std::array<unsigned,3>{(word>>8u)&248u,(word>>3u)&252u,(word<<3u)&248u};};
            const auto a=unpack(first),b=unpack(second);std::uint32_t result=alpha<<24u;
            for(unsigned channel=0;channel<3;++channel){
                unsigned value=selector==0?a[channel]:selector==1?b[channel]:three_colour?(a[channel]+b[channel])/2u:selector==2?(2u*a[channel]+b[channel])/3u:(a[channel]+2u*b[channel])/3u;
                result|=value<<(channel*8u);
            }
            return result;
        }
        const auto offset=texel_offset(static_cast<unsigned>(x),static_cast<unsigned>(y));
        std::uint32_t raw=bits_==4?(texels_->load8(offset)>>(static_cast<unsigned>(x)&1u)*4u)&15u:bits_==8?texels_->load8(offset):bits_==16?texels_->load16(offset):texels_->load32(offset);
        if(format_<4)return decode_color(raw,format_);
        return indexed_color(raw);
    }
    std::uint32_t indexed_color(std::uint32_t raw)const{
        const auto palette=state_.registers[0xC5];const unsigned palette_format=palette&3u;
        const auto index=(((raw>>((palette>>2u)&31u))&((palette>>8u)&255u))|(((palette>>16u)&31u)<<4u))&(palette_format==3?255u:511u);
        const auto entry=index*(palette_format==3?4u:2u);
        // The CLUT is an immutable per-draw byte array. Validated indices stay
        // inside it; memcpy preserves unaligned little-endian access without
        // rebuilding each palette word one byte at a time for every sample.
        if(palette_format==3){std::memcpy(&raw,state_.clut.data()+entry,4);return raw;}
        std::uint16_t word;std::memcpy(&word,state_.clut.data()+entry,2);
        return decode_color(word,palette_format);
    }
    // One compressed block: the same arithmetic as fetch(), once per block.
    void decode_block(const std::uint8_t* block,std::uint32_t* out)const{
        const auto half=[&](unsigned at){return unsigned(block[at])|unsigned(block[at+1u])<<8u;};
        const unsigned first=half(4),second=half(6);const bool three_colour=format_==8 && first<=second;
        const auto unpack=[](unsigned word){return std::array<unsigned,3>{(word>>8u)&248u,(word>>3u)&252u,(word<<3u)&248u};};
        const auto a=unpack(first),b=unpack(second);std::array<std::uint32_t,4> colors{};std::array<std::uint32_t,8> alphas{};
        for(unsigned channel=0;channel<3;++channel){
            const unsigned shift=channel*8u;colors[0]|=a[channel]<<shift;colors[1]|=b[channel]<<shift;
            colors[2]|=(three_colour?(a[channel]+b[channel])/2u:(2u*a[channel]+b[channel])/3u)<<shift;
            if(!three_colour)colors[3]|=((a[channel]+2u*b[channel])/3u)<<shift;
        }
        std::uint64_t indices=0;
        if(format_==10){
            for(unsigned n=0;n<6;++n)indices|=std::uint64_t(block[8u+n])<<(n*8u);
            const unsigned a0=block[14],a1=block[15];
            for(unsigned i=0;i<8;++i)alphas[i]=i==0?a0:i==1?a1:a0>a1?((8u-i)*a0+(i-1u)*a1)/7u:i==6?0u:i==7?255u:((6u-i)*a0+(i-1u)*a1)/5u;
        }
        for(unsigned n=0;n<16;++n){
            const unsigned selector=(block[n/4u]>>((n&3u)*2u))&3u;
            if(selector==3u && three_colour){out[n]=0;continue;}
            const unsigned alpha=format_==8?255u:format_==9?((block[8u+n/2u]>>((n&1u)*4u))&15u)*17u:alphas[(indices>>(n*3u))&7u];
            out[n]=colors[selector]|alpha<<24u;
        }
    }
};
}

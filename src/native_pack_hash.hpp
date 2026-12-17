#pragma once
#include <bit>
#include <cstdint>
#include <cstring>
#include <span>

// Little-endian XXH32 / XXH64, implemented here from the published algorithm.
// PPSSPP's address-independent key combines texture size, palette and data.
// https://www.ppsspp.org/docs/reference/texture-replacement/
namespace kon::pack {
using u32=std::uint32_t;
using u64=std::uint64_t;
using Bytes=std::span<const std::uint8_t>;
template<class T> inline T word(Bytes& src){
    T n;std::memcpy(&n,src.data(),sizeof n);src=src.subspan(sizeof n);return n;
}
inline u32 hash32(Bytes bytes,u32 seed=0xC0108888u){
    constexpr u32 p=2654435761u,q=2246822519u,r=3266489917u,s=668265263u,t=374761393u;
    const auto size=u32(bytes.size());
    u32 h=seed+t;
    if(size>=16){
        u32 v[4]{seed+p+q,seed+q,seed,seed-p};
        while(bytes.size()>=16)for(auto& x:v)x=std::rotl(x+word<u32>(bytes)*q,13)*p;
        h=std::rotl(v[0],1)+std::rotl(v[1],7)+std::rotl(v[2],12)+std::rotl(v[3],18);
    }
    h+=size;
    while(bytes.size()>=4)h=std::rotl(h+word<u32>(bytes)*r,17)*s;
    for(u32 b:bytes)h=std::rotl(h+b*t,11)*p;
    h=(h^(h>>15))*q;h=(h^(h>>13))*r;return h^(h>>16);
}
inline u64 hash64(Bytes bytes,u64 seed=0xBACD7814u){
    constexpr u64 p=11400714785074694791ull,q=14029467366897019727ull,
        r=1609587929392839161ull,s=9650029242287828579ull,t=2870177450012600261ull;
    const auto round=[](u64 acc,u64 value){return std::rotl(acc+value*q,31)*p;};
    const auto size=bytes.size();
    u64 h=seed+t;
    if(size>=32){
        u64 v[4]{seed+p+q,seed+q,seed,seed-p};
        while(bytes.size()>=32)for(auto& x:v)x=round(x,word<u64>(bytes));
        h=std::rotl(v[0],1)+std::rotl(v[1],7)+std::rotl(v[2],12)+std::rotl(v[3],18);
        for(auto x:v)h=(h^round(0,x))*p+s;
    }
    h+=size;
    while(bytes.size()>=8)h=std::rotl(h^round(0,word<u64>(bytes)),27)*p+s;
    if(bytes.size()>=4)h=std::rotl(h^(u64(word<u32>(bytes))*p),23)*q+r;
    for(u64 b:bytes)h=std::rotl(h^(b*t),11)*p;
    h=(h^(h>>33))*q;h=(h^(h>>29))*r;return h^(h>>32);
}
inline u32 data_hash(Bytes src,unsigned width,unsigned height,unsigned stride,unsigned bits,bool reduced){
    const auto divisor=reduced?16u:8u;
    if(!width || !height || !stride || (bits!=4 && bits!=8 && bits!=16 && bits!=32))return 0;
    if(stride<=width){
        const auto pixels=u64(height-1)*stride+width;
        if(pixels>UINT64_MAX/bits)return 0;
        const auto n=pixels*bits/divisor;
        if(!n || n>src.size())return 0;
        return u32(hash64(src.first(n)));
    }
    const auto row=u64(width)*bits/divisor,pitch=u64(stride)*bits/8;
    if(!row || !pitch || row>src.size() || height-1>(src.size()-row)/pitch)return 0;
    u32 result=0;
    for(unsigned y=0;y<height;++y)result=(11*result)^u32(hash64(src.subspan(y*pitch,row)));
    return result;
}
}

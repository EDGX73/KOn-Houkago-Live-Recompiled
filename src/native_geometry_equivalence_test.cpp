// Bit-exact equivalence and timing test for build_flat_geometry. The old
// implementation is copied into namespace ref so every draw can be compared by
// memcmp, including all admitted vertex formats, clipping and nonfinite drops.
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#if defined(_WIN32) || defined(_MSC_VER)
#include <intrin.h>
#elif defined(__x86_64__)
#include <x86intrin.h>
#endif
#define private public
#include "native_renderer.hpp"
#undef private
// As on the PC: no fused multiply-add in the reference either.
#pragma clang fp contract(off)
namespace ref {
using kon::GeState;using kon::GeometryVertex;using kon::ClippedTriangle;
using FlatGeometry=kon::NativeRenderer::FlatGeometry;
static std::array<double,4> transform(const GeState& state,const std::array<double,3>& p){
    const auto affine=[](const std::array<float,12>& m,const std::array<double,3>& v){
        std::array<double,3> result{};
        for(unsigned row=0;row<3;++row)result[row]=m[row]*v[0]+m[row+3]*v[1]+m[row+6]*v[2]+m[row+9];
        return result;
    };
    const auto world=affine(state.world,p),eye=affine(state.view,world);
    std::array<double,4> clip{};
    for(unsigned row=0;row<4;++row)clip[row]=state.projection[row]*eye[0]+state.projection[row+4]*eye[1]+state.projection[row+8]*eye[2]+state.projection[row+12];
    return clip;
}
class DrawTransform {
public:
    DrawTransform(const GeState& state,unsigned bones):world_(affine_matrix(state.world.data())),view_(affine_matrix(state.view.data())){
        if(bones>bones_.size())throw std::runtime_error("Too many GE bone weights");
        for(unsigned n=0;n<bones;++n)bones_[n]=affine_matrix(state.bones.data()+n*12u);
        for(unsigned column=0;column<4;++column)for(unsigned row=0;row<4;++row)projection_[column][row]=state.projection[column*4+row];
    }
    std::array<double,4> skin(const std::array<double,4>& position,std::span<const double> weights)const{
        std::array<double,4> result{};
        for(unsigned n=0;n<weights.size();++n){
            if(!std::isfinite(weights[n]))throw std::runtime_error("Nonfinite GE skin weight");
            const auto transformed=multiply(bones_[n],position);
            for(unsigned axis=0;axis<4;++axis)result[axis]+=transformed[axis]*weights[n];
        }
        return result;
    }
    std::array<double,4> transform(const std::array<double,4>& position)const{return multiply(projection_,multiply(view_,multiply(world_,position)));}
private:
    using Matrix=std::array<std::array<double,4>,4>;
    static Matrix affine_matrix(const float* m){
        Matrix out{};for(unsigned column=0;column<4;++column)for(unsigned row=0;row<3;++row)out[column][row]=m[column*3+row];return out;
    }
    static std::array<double,4> multiply(const Matrix& m,const std::array<double,4>& p){
        std::array<double,4> result;
        for(unsigned row=0;row<4;++row)result[row]=m[0][row]*p[0]+m[1][row]*p[1]+m[2][row]*p[2]+m[3][row];
        return result;
    }
    std::array<Matrix,8> bones_;Matrix world_,view_,projection_;
};
static GeometryVertex interpolate(const GeometryVertex& a,const GeometryVertex& b,double t){
    GeometryVertex out;
    for(unsigned i=0;i<4;++i){out.clip[i]=a.clip[i]+(b.clip[i]-a.clip[i])*t;out.color[i]=a.color[i]+(b.color[i]-a.color[i])*t;}
    out.u=a.u+(b.u-a.u)*t;out.v=a.v+(b.v-a.v)*t;return out;
}
static ClippedTriangle clip_triangle(const GeState& state,const GeometryVertex& a,const GeometryVertex& b,const GeometryVertex& c){
    const std::array<GeometryVertex,3> input{a,b,c};
    unsigned outside_near=0,outside_far=0,behind=0;
    for(const auto& vertex:input){outside_near+=vertex.clip[2]<-vertex.clip[3];outside_far+=vertex.clip[2]>vertex.clip[3];behind+=vertex.clip[3]<=0;}
    if(behind==3 || outside_near==3 || outside_far==3)return {};
    if(!(state.registers[0x1C]&1u)){
        if(behind)return {};ClippedTriangle unchanged;for(const auto& v:input)unchanged.push_back(v);return unchanged;
    }
    if(!outside_near){ClippedTriangle unchanged;for(const auto& v:input)unchanged.push_back(v);return unchanged;}
    ClippedTriangle output;auto previous=input.back();double previous_distance=previous.clip[2]+previous.clip[3];
    for(const auto& current:input){
        const auto distance=current.clip[2]+current.clip[3];
        if((distance>=0)!=(previous_distance>=0)){
            auto intersection=interpolate(previous,current,previous_distance/(previous_distance-distance));
            intersection.clip[2]=-intersection.clip[3];
            output.push_back(intersection);
        }
        if(distance>=0)output.push_back(current);
        previous=current;previous_distance=distance;
    }
    return output;
}
static bool project(const GeState& state,GeometryVertex& vertex){
    if(vertex.clip[3]<=0)return false;
    vertex.q=1.0/vertex.clip[3];const auto& r=state.registers;
    const auto axis=[&](unsigned n){return vertex.clip[n]*vertex.q*GeState::float24(r[0x42+n])+GeState::float24(r[0x45+n]);};
    const double x=axis(0),y=axis(1),z=axis(2);
    if(!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))throw std::runtime_error("Nonfinite GE viewport");
    if(x<0 || y<0 || x>=4095.96875 || y>=4095.96875)return false;
    if(!(r[0x1C]&1u) && (z<0 || z>=65536))return false;
    vertex.x=static_cast<int>(x*16.0+0.375-static_cast<double>(r[0x4C]&65535u));
    vertex.y=static_cast<int>(y*16.0+0.375-static_cast<double>(r[0x4D]&65535u));
    vertex.z=std::uint16_t(std::clamp(z,0.0,65535.0));return true;
}
static void build_flat_geometry(psprecomp::GuestMemory& memory,bool projection_cache_enabled,bool direct_vertex_reads_enabled,const kon::NativeGpuRaster* gpu_raster,
    const GeState& state,unsigned kind,unsigned count,bool gpu_jobs,kon::NativeRenderer::FlatGeometry& geo,const std::vector<std::uint8_t>* snapshot=nullptr){
    using namespace kon;using Vertex=GeometryVertex;
    geo.reset();
    const auto& r=state.registers;
    const auto type=r[0x12]&0xFFFFFFu;
    const bool through=type&0x800000u;
    const unsigned position_type=(type>>7u)&3u,normal_type=(type>>5u)&3u;
    const unsigned weight_type=(type>>9u)&3u,weight_count=weight_type?((type>>14u)&7u)+1u:0u;
    if((through?position_type!=2:position_type!=3) || (type&~0x81C7FFu) || (through && weight_type) || kind<3 || kind>5 || count<3 || (kind==3 && count%3))return;
    for(unsigned flag:{0x1Fu,0x20u,0x24u,0x25u,0x27u,0x28u})if(r[flag]&1u)return;
    const bool lighting=!through && (r[0x17]&1u);
    if(lighting)for(unsigned flag:{0x18u,0x19u,0x1Au,0x1Bu})if(r[flag]&1u)return;
    const bool textured=r[0x1E]&1u;
    const unsigned uv_type=type&3u,color_type=(type>>2u)&7u;
    if(color_type && color_type<4)return;
    const unsigned min_filter=r[0xC6]&7u;
    if(textured && (!uv_type || (r[0xC3]&15u)>10 || (r[0xC2]&0x70000u) || min_filter==2 || min_filter==3 || ((r[0xC9]&7u)!=0 && (r[0xC9]&7u)!=3) || (!through && (r[0xC0]&3u))))return;
    const bool blend=r[0x21]&1u,depth_test=r[0x23]&1u;
    if(blend && !NativeBlend::supported(r[0xDF]&0xFFFFFFu))return;
    const unsigned uv_bytes=uv_type==1?2u:uv_type==2?4u:uv_type==3?8u:0u,color_bytes=color_type==7?4u:color_type?2u:0u;
    const auto align=[](unsigned value,unsigned boundary){return (value+boundary-1u)&~(boundary-1u);};
    const unsigned weight_component=weight_type==3?4u:weight_type==2?2u:weight_type?1u:0u,uv_component=uv_type==3?4u:uv_type==2?2u:1u;
    const unsigned uv_offset=align(weight_component*weight_count,uv_component);
    const unsigned normal_component=normal_type==3?4u:normal_type==2?2u:normal_type?1u:0u,position_component=position_type==3?4u:2u;
    const unsigned color_offset=align(uv_offset+uv_bytes,color_bytes?color_bytes:1u),normal_offset=align(color_offset+color_bytes,normal_component?normal_component:1u),position_offset=align(normal_offset+normal_component*3u,position_component);
    const unsigned vertex_stride=align(position_offset+3u*position_component,std::max({position_component,normal_component,color_bytes,uv_component,weight_component}));
    if(!memory.contains(state.vertex_address,static_cast<std::size_t>(count)*vertex_stride))throw std::runtime_error("GE triangle vertices outside mapped memory");
    if(snapshot && snapshot->size()<static_cast<std::size_t>(count)*vertex_stride)throw std::logic_error("Queued vertex snapshot is too short");
    std::optional<NativeMemoryView> vertex_data;if(!snapshot)vertex_data.emplace(memory,state.vertex_address,static_cast<std::size_t>(count)*vertex_stride,false,!direct_vertex_reads_enabled);
    const auto* bytes_in=snapshot?snapshot->data():nullptr;
    const auto vertex8=[&](unsigned address)->std::uint8_t{const auto o=address-state.vertex_address;return bytes_in?bytes_in[o]:vertex_data->load8(o);};
    const auto vertex16=[&](unsigned address)->std::uint16_t{const auto o=address-state.vertex_address;if(!bytes_in)return vertex_data->load16(o);std::uint16_t v;std::memcpy(&v,bytes_in+o,2);return v;};
    const auto vertex32=[&](unsigned address)->std::uint32_t{const auto o=address-state.vertex_address;if(!bytes_in)return vertex_data->load32(o);std::uint32_t v;std::memcpy(&v,bytes_in+o,4);return v;};
    bool bounded_through_uv=true;
    auto& vertices=geo.vertices;vertices.clear();vertices.reserve(count);
    std::optional<ref::DrawTransform> matrices;if(!through)matrices.emplace(state,weight_count);
    const double u_scale=GeState::float24(r[0x48]),u_offset=GeState::float24(r[0x4A]),v_scale=GeState::float24(r[0x49]),v_offset=GeState::float24(r[0x4B]);
    for(unsigned n=0;n<count;++n){
        const auto address=state.vertex_address+n*vertex_stride;
        auto color=color_type==7?vertex32(address+color_offset):color_type?NativeTexture::decode_color(vertex16(address+color_offset),color_type-4u):(r[0x55]&0xFFFFFFu)|((r[0x58]&255u)<<24u);
        if(lighting){
            const auto material=color_type && (r[0x53]&1u)?color:(r[0x55]&0xFFFFFFu)|((r[0x58]&255u)<<24u);
            const auto ambient=(r[0x5C]&0xFFFFFFu)|((r[0x5D]&255u)<<24u);color=0;
            for(unsigned shift:{0u,8u,16u,24u}){
                const unsigned product=((((material>>shift)&255u)*2u+1u)*(((ambient>>shift)&255u)*2u+1u))>>10u;
                const unsigned emission=shift==24?0u:(r[0x54]>>shift)&255u;
                color|=std::min(product+emission,255u)<<shift;
            }
        }
        Vertex& vertex=vertices.emplace_back();for(unsigned i=0;i<4;++i)vertex.color[i]=(color>>(i*8u))&255u;
        if(through){vertex.x=static_cast<std::int16_t>(vertex16(address+position_offset))*16;vertex.y=static_cast<std::int16_t>(vertex16(address+position_offset+2u))*16;vertex.z=vertex16(address+position_offset+4u);}
        else{
            std::array<double,4> position{};for(unsigned i=0;i<3;++i)position[i]=std::bit_cast<float>(vertex32(address+position_offset+i*4u));
            if(weight_count){std::array<double,8> weights{};for(unsigned n=0;n<weight_count;++n)weights[n]=weight_type==1?vertex8(address+n)/128.0:weight_type==2?vertex16(address+n*2u)/32768.0:std::bit_cast<float>(vertex32(address+n*4u));position=matrices->skin(position,std::span(weights).first(weight_count));}
            vertex.clip=matrices->transform(position);
        }
        if(uv_type==1){vertex.u=vertex8(address+uv_offset);vertex.v=vertex8(address+uv_offset+1u);}
        if(uv_type==2){vertex.u=vertex16(address+uv_offset);vertex.v=vertex16(address+uv_offset+2u);}
        if(uv_type==3){vertex.u=std::bit_cast<float>(vertex32(address+uv_offset));vertex.v=std::bit_cast<float>(vertex32(address+uv_offset+4u));}
        if(!through){
            if(uv_type==1){vertex.u/=128.0;vertex.v/=128.0;}else if(uv_type==2){vertex.u/=32768.0;vertex.v/=32768.0;}
            vertex.u=(vertex.u*u_scale+u_offset)*(1u<<(r[0xB8]&15u));
            vertex.v=(vertex.v*v_scale+v_offset)*(1u<<((r[0xB8]>>8u)&15u));
        }
        if(!std::isfinite(vertex.u) || !std::isfinite(vertex.v))throw std::runtime_error("Nonfinite GE texture coordinate");
        if(through)bounded_through_uv=bounded_through_uv && std::abs(vertex.u)<100000.0 && std::abs(vertex.v)<100000.0;
    }
    auto& indexed=geo.indexed;const bool flat_shading=!(r[0x50]&1u);
    const unsigned triangles=kind==3?count/3:count-2;
    auto& projected_status=geo.projected;if(!through && projection_cache_enabled)projected_status.assign(count,0);
    const auto project_original=[&](unsigned index){
        auto& status=projected_status[index];
        if(!status){++geo.projections;status=ref::project(state,vertices[index])?1u:2u;}
        return status==1u;
    };
    indexed.reserve(triangles*(through?1u:2u));
    for(unsigned n=0;n<triangles;++n){
        unsigned ia=kind==3?n*3u:kind==5?0u:n,ib=kind==3?n*3u+1u:n+1u,ic=kind==3?n*3u+2u:n+2u;
        const unsigned color=flat_shading?ic:FlatGeometry::kOwnColors;
        if(!through && !(NativeGeometry::finite(vertices[ia].clip) && NativeGeometry::finite(vertices[ib].clip) && NativeGeometry::finite(vertices[ic].clip))){++geo.nonfinite;continue;}
        if(kind==4 && (n&1u))std::swap(ia,ib);
        if(through){indexed.push_back({ia,ib,ic,color});continue;}
        const auto in_front=[](const Vertex& v){return v.clip[3]>0 && v.clip[2]>=-v.clip[3];};
        const auto beyond=[](const Vertex& v){return v.clip[2]>v.clip[3];};
        if(projection_cache_enabled && in_front(vertices[ia]) && in_front(vertices[ib]) && in_front(vertices[ic])){
            if(beyond(vertices[ia]) && beyond(vertices[ib]) && beyond(vertices[ic]))continue;
            bool inside=project_original(ia);inside=project_original(ib) && inside;inside=project_original(ic) && inside;
            if(inside)indexed.push_back({ia,ib,ic,color});continue;
        }
        auto a=vertices[ia],b=vertices[ib],c=vertices[ic];
        if(flat_shading)a.color=b.color=c.color;
        auto polygon=ref::clip_triangle(state,a,b,c);bool inside=true;
        for(auto& vertex:polygon){++geo.projections;inside=ref::project(state,vertex) && inside;}
        if(!inside || polygon.size()<3)continue;
        const auto first=static_cast<unsigned>(vertices.size());vertices.insert(vertices.end(),polygon.begin(),polygon.end());
        for(unsigned i=1;i+1<polygon.size();++i)indexed.push_back({first,first+i,first+i+1,FlatGeometry::kOwnColors});
    }
    geo.vertex_stride=vertex_stride;geo.bounded_through_uv=bounded_through_uv;geo.ok=true;
    if(!gpu_jobs){geo.expand();return;}
    const int left=std::max(r[0xD4]&1023u,r[0x15]&1023u),top=std::max((r[0xD4]>>10u)&1023u,(r[0x15]>>10u)&1023u);
    const int right=std::min(r[0xD5]&1023u,r[0x16]&1023u)+1,bottom=std::min((r[0xD5]>>10u)&1023u,(r[0x16]>>10u)&1023u)+1;
    const auto edge=[](const Vertex& a,const Vertex& b,int x,int y){return static_cast<std::int64_t>(b.x-a.x)*(y-a.y)-static_cast<std::int64_t>(b.y-a.y)*(x-a.x);};
    const auto inclusive=[](const Vertex& a,const Vertex& b){return b.y<a.y || (b.y==a.y && b.x>a.x);};
    auto& jobs=geo.jobs;jobs.reserve(indexed.size());
    int x0=right,y0=bottom,x1=left,y1=top;
    for(const auto& triangle:indexed){
        const Vertex* v[3]={&vertices[triangle.a],&vertices[triangle.b],&vertices[triangle.c]};
        auto area=edge(*v[0],*v[1],v[2]->x,v[2]->y);if(!area)continue;
        if((r[0x1D]&1u) && ((area>0)!=((r[0x9B]&1u)!=0)))continue;
        if(area<0){std::swap(v[1],v[2]);area=-area;}
        const auto& a=*v[0];const auto& b=*v[1];const auto& c=*v[2];
        const int pl=std::max(left,std::min({a.x,b.x,c.x})>>4),pr=std::min(right,(std::max({a.x,b.x,c.x})+15)>>4);
        const int pt=std::max(top,std::min({a.y,b.y,c.y})>>4),pb=std::min(bottom,(std::max({a.y,b.y,c.y})+15)>>4);
        if(pl>=pr || pt>=pb)continue;
        const bool flat=triangle.color!=FlatGeometry::kOwnColors;const auto* flat_source=flat?&vertices[triangle.color].color:nullptr;
        const auto color_of=[&](unsigned n)->const std::array<double,4>&{return flat?*flat_source:v[n]->color;};
        const bool constant_color=flat || (a.color==b.color && b.color==c.color),constant_depth=a.z==b.z && b.z==c.z;
        std::uint32_t flat_color=0;for(unsigned n=0;n<4;++n)flat_color|=static_cast<unsigned>(color_of(0)[n])<<(n*8u);
        bool linear=false;
        if(textured){
            const bool minified=r[0xC6]&1u,magnified=r[0xC6]&0x100u;linear=minified;
            if(minified!=magnified){
                const double determinant=area/16.0;
                const auto dx=[&](double au,double bu,double cu){return ((bu-au)*(c.y-a.y)-(cu-au)*(b.y-a.y))/determinant;};
                const auto dy=[&](double au,double bu,double cu){return ((b.x-a.x)*(cu-au)-(c.x-a.x)*(bu-au))/determinant;};
                const auto scale=std::max({std::abs(dx(a.u,b.u,c.u)),std::abs(dy(a.u,b.u,c.u)),std::abs(dx(a.v,b.v,c.v)),std::abs(dy(a.v,b.v,c.v))});
                linear=scale>1.0?minified:magnified;
            }
        }
        const bool include_a=inclusive(a,b),include_b=inclusive(b,c),include_c=inclusive(c,a);
        auto& job=jobs.emplace_back();job.xy={a.x,a.y,b.x,b.y,c.x,c.y};
        for(unsigned n=0;n<3;++n){const auto& src=*v[n];const auto& color=color_of(n);for(unsigned k=0;k<4;++k)job.attributes[n*8+k]=color[k];job.attributes[n*8+4]=src.u;job.attributes[n*8+5]=src.v;job.attributes[n*8+6]=src.q;job.attributes[n*8+7]=src.z;}
        const unsigned flags=unsigned(linear)|(unsigned(constant_color)<<1)|(unsigned(constant_depth)<<2)|(unsigned(include_a)<<3)|(unsigned(include_b)<<4)|(unsigned(include_c)<<5);
        bool narrow=pr<=512 && pb<=512;for(auto value:job.xy)narrow=narrow && value>=-8192 && value<=8191;
        job.state={unsigned(pl),unsigned(pt),unsigned(pr),unsigned(pb),flags,flat_color,unsigned(narrow),0};
        x0=std::min(x0,pl);y0=std::min(y0,pt);x1=std::max(x1,pr);y1=std::max(y1,pb);
    }
    geo.x0=x0;geo.y0=y0;geo.x1=x1;geo.y1=y1;geo.jobs_ready=true;
    if(gpu_raster && !gpu_raster->wants_encoded_jobs())return;
    geo.encoded.resize(jobs.size()*kFixedJobWords);const bool perspective=textured && !through;
    try{for(std::size_t n=0;n<jobs.size();++n){validate_raster_job(jobs[n],textured,unsigned(x0),unsigned(y0),unsigned(x1),unsigned(y1));write_fixed_job(geo.encoded.data()+n*kFixedJobWords,jobs[n],perspective);}}
    catch(const std::exception&){geo.encoded.clear();}
    return;
}
}
namespace {
using namespace kon;
struct Rng {
    std::uint64_t state;
    std::uint64_t next(){std::uint64_t z=(state+=0x9e3779b97f4a7c15ull);z=(z^(z>>30))*0xbf58476d1ce4e5b9ull;z=(z^(z>>27))*0x94d049bb133111ebull;return z^(z>>31);}
    unsigned range(unsigned n){return static_cast<unsigned>(next()%n);}
    float uniform(float a,float b){return a+(b-a)*(static_cast<float>(range(1u<<24u))/(static_cast<float>(1u<<24u)));}
    float small(){return uniform(-1.0f,1.0f);}
};
void check(bool c,const std::string& m){if(!c)throw std::runtime_error(m);}
bool same_bytes(const void* a,const void* b,std::size_t n){return !n || std::memcmp(a,b,n)==0;}
template<class T> bool vec_equal(const std::vector<T>& a,const std::vector<T>& b){
    return a.size()==b.size() && same_bytes(a.data(),b.data(),a.size()*sizeof(T));
}
std::string compare_geometry(const NativeRenderer::FlatGeometry& a,const NativeRenderer::FlatGeometry& b){
    if(a.ok!=b.ok || a.bounded_through_uv!=b.bounded_through_uv || a.jobs_ready!=b.jobs_ready || a.vertex_stride!=b.vertex_stride)return "header flags/stride";
    if(a.projections!=b.projections)return "projections "+std::to_string(a.projections)+" vs "+std::to_string(b.projections);
    if(a.nonfinite!=b.nonfinite)return "nonfinite "+std::to_string(a.nonfinite)+" vs "+std::to_string(b.nonfinite);
    if(a.x0!=b.x0 || a.y0!=b.y0 || a.x1!=b.x1 || a.y1!=b.y1)return "job bounds";
    if(bool(a.error)!=bool(b.error))return "error presence";
    if(!vec_equal(a.vertices,b.vertices)){
        if(a.vertices.size()!=b.vertices.size())return "vertices size "+std::to_string(a.vertices.size())+" vs "+std::to_string(b.vertices.size());
        std::ostringstream out;out<<"vertices";
        for(std::size_t i=0;i<a.vertices.size();++i){
            const auto* pa=reinterpret_cast<const std::uint8_t*>(&a.vertices[i]);
            const auto* pb=reinterpret_cast<const std::uint8_t*>(&b.vertices[i]);
            for(std::size_t k=0;k<sizeof(GeometryVertex);++k)if(pa[k]!=pb[k]){
                out<<" v="<<i<<" off="<<k<<" old="<<unsigned(pa[k])<<" new="<<unsigned(pb[k]);
                const auto& va=a.vertices[i];const auto& vb=b.vertices[i];
                out<<" clip="<<va.clip[0]<<','<<va.clip[1]<<','<<va.clip[2]<<','<<va.clip[3]
                   <<" / "<<vb.clip[0]<<','<<vb.clip[1]<<','<<vb.clip[2]<<','<<vb.clip[3]
                   <<" u="<<va.u<<'/'<<vb.u<<" k="<<va.q<<'/'<<vb.q<<" xyz="<<va.x<<','<<va.y<<','<<va.z<<" / "<<vb.x<<','<<vb.y<<','<<vb.z;
                return out.str();
            }
        }
        return "vertices";
    }
    if(!vec_equal(a.triangles,b.triangles))return "triangles";
    if(!vec_equal(a.indexed,b.indexed))return "indexed";
    if(!vec_equal(a.jobs,b.jobs))return "jobs";
    if(!vec_equal(a.encoded,b.encoded))return "encoded";
    if(!vec_equal(a.projected,b.projected))return "projected";
    return {};
}
void write24(GeState& s,unsigned reg,float v){s.registers[reg]=std::bit_cast<std::uint32_t>(v)>>8;}
void affine(float* m,Rng& r){
    for(unsigned c=0;c<3;++c)for(unsigned row=0;row<3;++row)m[c*3+row]=(c==row?1.0f:0.0f)+r.small()*0.25f;
    for(unsigned row=0;row<3;++row)m[9+row]=r.small()*1.5f;
}
struct Draw {
    GeState state;unsigned kind=3,count=0,stride=0;
    std::vector<std::uint8_t> bytes;
    std::size_t size()const{return bytes.size();}
};
void generate(Draw& d,Rng& rng,unsigned index,bool allow_nonfinite){
    GeState& s=d.state;s=GeState{};
    auto& r=s.registers;
    const unsigned kind=3u+index%3u;d.kind=kind;
    const bool through=(index%7u)==0;
    const unsigned uv_type=(index/3u)%4u;
    const unsigned color_choices[]{0u,4u,5u,6u,7u};const unsigned color_type=color_choices[(index/5u)%5u];
    const unsigned normal_type=(index/11u)%4u;
    unsigned weight_type=0,weight_count=0;
    if(!through){weight_type=(index/13u)%4u;if(weight_type)weight_count=1u+((index/17u)%8u);}
    const unsigned position_type=through?2u:3u;
    const std::uint32_t type=(through?0x800000u:0u)|(position_type<<7u)|(normal_type<<5u)|(weight_type<<9u)|((weight_count?weight_count-1u:0u)<<14u)|(color_type<<2u)|uv_type;
    r[0x12]=type;
    const bool lighting=!through && ((index/19u)&1u);
    r[0x17]=lighting?1u:0u;
    if(lighting){r[0x18]=r[0x19]=r[0x1A]=r[0x1B]=0;r[0x53]=rng.range(2);r[0x54]=rng.range(1u<<24);r[0x55]=rng.range(1u<<24);r[0x58]=rng.range(256);r[0x5C]=rng.range(1u<<24);r[0x5D]=rng.range(256);}
    const bool textured=uv_type!=0 && ((index/23u)&1u);
    r[0x1E]=textured?1u:0u;
    r[0xC3]=3u;r[0xC2]=0;r[0xC9]=0x103u;
    const unsigned filters[]{0u,1u,0x100u,0x101u};r[0xC6]=filters[(index/29u)%4u];
    r[0xC0]=0;r[0x21]=0;r[0x23]=1;r[0xDE]=1;
    r[0x1C]=(index/31u)&1u; // depth clipping enabled/disabled
    r[0x50]=(index/37u)&1u; // gouraud/flat
    r[0x1D]=(index/41u)&1u;r[0x9B]=(index/43u)&1u;
    r[0x15]=0;r[0x16]=(255u<<10u)|255u;r[0xD4]=0;r[0xD5]=(255u<<10u)|255u;
    s.world={};s.view={};affine(s.world.data(),rng);affine(s.view.data(),rng);
    if(index%3u==0)s.world={1,0,0,0,1,0,0,0,1,0,0,0};
    // Standard GE perspective projection, matching native_geometry_test.
    s.projection={1,0,0,0,0,1,0,0,0,0,-1.5f,-1,0,0,-2.5f,0};
    if(weight_count){
        for(unsigned b=0;b<8;++b)affine(s.bones.data()+b*12u,rng);
    }
    write24(s,0x42,2.0f);write24(s,0x43,-2.0f);write24(s,0x44,-32767.5f);
    write24(s,0x45,2048.0f);write24(s,0x46,2048.0f);write24(s,0x47,32767.5f);
    const float uv_scales[]{0.5f,1.0f,2.0f};
    write24(s,0x48,uv_scales[(index/47u)%3u]);write24(s,0x49,uv_scales[(index/53u)%3u]);
    write24(s,0x4A,0.0f);write24(s,0x4B,0.0f);
    r[0xB8]=(index%16u)|(((index/7u)%16u)<<8u);
    r[0x4C]=r[0x4D]=2046u*16u;
    const unsigned uv_bytes=uv_type==1?2u:uv_type==2?4u:uv_type==3?8u:0u,color_bytes=color_type==7?4u:color_type?2u:0u;
    const auto align=[](unsigned value,unsigned boundary){return (value+boundary-1u)&~(boundary-1u);};
    const unsigned weight_component=weight_type==3?4u:weight_type==2?2u:weight_type?1u:0u,uv_component=uv_type==3?4u:uv_type==2?2u:1u;
    const unsigned uv_offset=align(weight_component*weight_count,uv_component);
    const unsigned normal_component=normal_type==3?4u:normal_type==2?2u:normal_type?1u:0u,position_component=position_type==3?4u:2u;
    const unsigned color_offset=align(uv_offset+uv_bytes,color_bytes?color_bytes:1u),normal_offset=align(color_offset+color_bytes,normal_component?normal_component:1u),position_offset=align(normal_offset+normal_component*3u,position_component);
    const unsigned stride=align(position_offset+3u*position_component,std::max({position_component,normal_component,color_bytes,uv_component,weight_component}));
    const unsigned count=kind==3?3u+3u*rng.range(16):3u+rng.range(45);
    d.count=count;d.stride=stride;d.bytes.resize(static_cast<std::size_t>(count)*stride);
    for(auto& b:d.bytes)b=static_cast<std::uint8_t>(rng.next()>>32);
    auto* v=d.bytes.data();
    const auto put8=[&](std::size_t off,std::uint8_t x){v[off]=x;};
    const auto put16=[&](std::size_t off,std::uint16_t x){std::memcpy(v+off,&x,2);};
    const auto put32=[&](std::size_t off,std::uint32_t x){std::memcpy(v+off,&x,4);};
    const auto putf=[&](std::size_t off,float x){put32(off,std::bit_cast<std::uint32_t>(x));};
    const float position_scale=(rng.range(5u)==0)?rng.uniform(20.0f,400.0f):rng.uniform(1.0f,6.0f);
    for(unsigned n=0;n<count;++n){
        const std::size_t base=static_cast<std::size_t>(n)*stride;
        if(weight_type==1)for(unsigned k=0;k<weight_count;++k)put8(base+k,static_cast<std::uint8_t>(rng.range(256)));
        else if(weight_type==2)for(unsigned k=0;k<weight_count;++k)put16(base+k*2u,static_cast<std::uint16_t>(rng.range(65536)));
        else if(weight_type==3)for(unsigned k=0;k<weight_count;++k)putf(base+k*4u,rng.uniform(-1.5f,2.0f));
        if(color_type==7)put32(base+color_offset,rng.next()>>32);
        else if(color_type)put16(base+color_offset,static_cast<std::uint16_t>(rng.range(65536)));
        if(uv_type==1){put8(base+uv_offset,static_cast<std::uint8_t>(rng.range(256)));put8(base+uv_offset+1u,static_cast<std::uint8_t>(rng.range(256)));}
        else if(uv_type==2){put16(base+uv_offset,static_cast<std::uint16_t>(rng.range(65536)));put16(base+uv_offset+2u,static_cast<std::uint16_t>(rng.range(65536)));}
        else if(uv_type==3){putf(base+uv_offset,rng.uniform(-2.0f,2.0f));putf(base+uv_offset+4u,rng.uniform(-2.0f,2.0f));}
        if(through){
            put16(base+position_offset,static_cast<std::uint16_t>(static_cast<std::int16_t>(static_cast<int>(rng.range(1024))-256)));
            put16(base+position_offset+2u,static_cast<std::uint16_t>(static_cast<std::int16_t>(static_cast<int>(rng.range(1024))-256)));
            put16(base+position_offset+4u,static_cast<std::uint16_t>(rng.range(65536)));
        }else{
            for(unsigned axis=0;axis<3;++axis){
                float value;
                if(axis==2)value=rng.uniform(-8.0f,0.8f);
                else value=rng.uniform(-position_scale,position_scale);
                if(allow_nonfinite && rng.range(200u)==0)
                    value=(rng.range(3u)==0)?std::bit_cast<float>(0x7FC00000u):(rng.range(2u)?std::numeric_limits<float>::infinity():-std::numeric_limits<float>::infinity());
                putf(base+position_offset+axis*4u,value);
            }
        }
    }
    s.vertex_address=0x08810000u;
    s.registers[0xD2]=3;
}
void run_pair(NativeRenderer& renderer,psprecomp::GuestMemory& memory,const Draw& d,unsigned index,unsigned long long& compared,unsigned long long& saw_clip,unsigned long long& saw_nonfinite,unsigned long long& saw_weight,unsigned long long& saw_through,unsigned long long& saw_reject){
    auto* raw=memory.raw_pointer(d.state.vertex_address,d.bytes.size());
    std::memcpy(raw,d.bytes.data(),d.bytes.size());
    std::vector<std::uint8_t> snapshot;
    const bool use_snapshot=(index%2u)==0;
    if(use_snapshot)snapshot=d.bytes;
    const bool gpu_jobs=(index%3u)!=0;
    NativeRenderer::FlatGeometry old_geo,new_geo;
    new_geo.record_projected=true;
    std::exception_ptr old_error,new_error;
    try{ref::build_flat_geometry(memory,renderer.projection_cache_enabled_,renderer.direct_vertex_reads_enabled_,renderer.gpu_raster_,d.state,d.kind,d.count,gpu_jobs,old_geo,use_snapshot?&snapshot:nullptr);}catch(...){old_error=std::current_exception();}
    try{renderer.build_flat_geometry(d.state,d.kind,d.count,gpu_jobs,new_geo,use_snapshot?&snapshot:nullptr);}catch(...){new_error=std::current_exception();}
    if(!!old_error!=!!new_error)throw std::runtime_error("draw "+std::to_string(index)+": exception mismatch");
    if(old_error){
        std::string a,b;try{std::rethrow_exception(old_error);}catch(const std::exception& e){a=e.what();}
        try{std::rethrow_exception(new_error);}catch(const std::exception& e){b=e.what();}
        if(a!=b)throw std::runtime_error("draw "+std::to_string(index)+": error message "+a+" vs "+b);
    }
    const auto diff=compare_geometry(old_geo,new_geo);
    if(!diff.empty())throw std::runtime_error("draw "+std::to_string(index)+" differs in "+diff);
    ++compared;
    if(!old_geo.ok)++saw_reject;
    if(!old_geo.bounded_through_uv)++saw_through;
    if(old_geo.nonfinite)++saw_nonfinite;
    if(old_geo.vertices.size()>d.count)++saw_clip;
    if(d.state.registers[0x12]&0x800000u)++saw_through;
    if(d.state.registers[0x12]&0x600u)++saw_weight;
}
#if defined(__x86_64__) || defined(_M_X64)
std::uint64_t timed_ticks(){return __rdtsc();}
#else
std::uint64_t timed_ticks(){std::uint64_t v;__asm__ volatile("mrs %0,cntvct_el0":"=r"(v));return v;}
#endif
#if defined(__GNUC__) || defined(__clang__)
#define KON_TEST_NOINLINE __attribute__((noinline))
#else
#define KON_TEST_NOINLINE
#endif
KON_TEST_NOINLINE void bench_old(psprecomp::GuestMemory& memory,NativeRenderer& renderer,const GeState& state,unsigned kind,unsigned count,bool gpu,const std::vector<std::uint8_t>* snapshot,NativeRenderer::FlatGeometry& geo){
    ref::build_flat_geometry(memory,renderer.projection_cache_enabled_,renderer.direct_vertex_reads_enabled_,renderer.gpu_raster_,state,kind,count,gpu,geo,snapshot);
}
KON_TEST_NOINLINE void bench_new(NativeRenderer& renderer,const GeState& state,unsigned kind,unsigned count,bool gpu,const std::vector<std::uint8_t>* snapshot,NativeRenderer::FlatGeometry& geo){
    renderer.build_flat_geometry(state,kind,count,gpu,geo,snapshot);
}
struct BenchPair {double old_cycles,new_cycles,old_ns,new_ns;};
template<class Old,class New> BenchPair measure_pair(Old&& old_call,New&& new_call,unsigned iterations){
    for(unsigned n=0;n<64;++n){old_call();new_call();}
    const unsigned chunks=8,per=std::max(1u,iterations/chunks);
    std::uint64_t old_ticks=0,new_ticks=0;double old_ns=0,new_ns=0;
    for(unsigned c=0;c<chunks;++c){
        const auto run_chunk=[&](auto& call,std::uint64_t& ticks,double& ns){
            const auto t0=timed_ticks();const auto n0=std::chrono::steady_clock::now();
            for(unsigned n=0;n<per;++n)call();
            const auto n1=std::chrono::steady_clock::now();const auto t1=timed_ticks();
            ticks+=t1-t0;ns+=std::chrono::duration<double,std::nano>(n1-n0).count();
        };
        if((c&1u)==0){run_chunk(old_call,old_ticks,old_ns);run_chunk(new_call,new_ticks,new_ns);}
        else{run_chunk(new_call,new_ticks,new_ns);run_chunk(old_call,old_ticks,old_ns);}
    }
    const double calls=double(per*chunks);
    return {double(old_ticks)/calls,double(new_ticks)/calls,old_ns/calls,new_ns/calls};
}
struct NoEncodeBackend final:NativeGpuRaster {
    NativeGpuRasterStats raster(std::span<std::uint32_t>,std::span<std::uint32_t>,std::span<const std::uint32_t>,
        std::span<const NativeGpuRasterTriangle>,const std::array<std::uint32_t,32>&)override{return {};}
    bool wants_encoded_jobs()const override{return false;}
};
void fix_bench_draw(Draw& d,Rng& rng,unsigned kind,unsigned count,bool through,unsigned weight_type,unsigned color_type,unsigned uv_type,unsigned seed){
    // Generate one draw, then overwrite the format fields to the requested profile.
    Rng r{seed};
    generate(d,r,seed,false);
    d.state=GeState{};d.kind=kind;d.count=count;
    auto& r0=d.state.registers;
    const bool through_flag=through;
    const unsigned position_type=through_flag?2u:3u,normal_type=2u,uv=uv_type,color=color_type;
    const unsigned weight_count=(!through_flag&&weight_type)?((seed%4u)+1u):0u;
    const std::uint32_t type=(through_flag?0x800000u:0u)|(position_type<<7u)|(normal_type<<5u)|(weight_type<<9u)|((weight_count?weight_count-1u:0u)<<14u)|(color<<2u)|uv;
    r0[0x12]=type;r0[0x17]=0;
    const bool textured=uv!=0;r0[0x1E]=textured?1u:0u;
    r0[0xC3]=3;r0[0xC2]=0;r0[0xC9]=0x103;r0[0xC6]=0x101;r0[0xC0]=0;r0[0x21]=0;r0[0x23]=1;r0[0xDE]=1;
    r0[0x1C]=1;r0[0x50]=1;r0[0x1D]=0;r0[0x9B]=0;
    r0[0x15]=0;r0[0x16]=(255u<<10u)|255u;r0[0xD4]=0;r0[0xD5]=(255u<<10u)|255u;
    d.state.world={1,0,0,0,1,0,0,0,1,0,0,0};d.state.view={1,0,0,0,1,0,0,0,1,0,0,0};
    d.state.projection={1,0,0,0,0,1,0,0,0,0,-1.5f,-1,0,0,-2.5f,0};
    for(unsigned b=0;b<8;++b){float* m=d.state.bones.data()+b*12u;for(unsigned i=0;i<12;++i)m[i]=0;m[0]=m[4]=m[8]=1;m[10]=-0.5f-0.1f*float(b);}
    write24(d.state,0x42,2.0f);write24(d.state,0x43,-2.0f);write24(d.state,0x44,-32767.5f);
    write24(d.state,0x45,2048.0f);write24(d.state,0x46,2048.0f);write24(d.state,0x47,32767.5f);
    write24(d.state,0x48,1.0f);write24(d.state,0x49,1.0f);write24(d.state,0x4A,0.0f);write24(d.state,0x4B,0.0f);
    r0[0xB8]=0;r0[0x4C]=r0[0x4D]=2046u*16u;
    const unsigned uv_bytes=uv==1?2u:uv==2?4u:uv==3?8u:0u,color_bytes=color_type==7?4u:color_type?2u:0u;
    const auto align=[](unsigned value,unsigned boundary){return (value+boundary-1u)&~(boundary-1u);};
    const unsigned weight_component=weight_type==3?4u:weight_type==2?2u:weight_type?1u:0u,uv_component=uv==3?4u:uv==2?2u:1u;
    const unsigned uv_offset=align(weight_component*weight_count,uv_component);
    const unsigned normal_component=2u,position_component=through_flag?2u:4u;
    const unsigned color_offset=align(uv_offset+uv_bytes,color_bytes?color_bytes:1u),normal_offset=align(color_offset+color_bytes,normal_component);
    const unsigned position_offset=align(normal_offset+normal_component*3u,position_component);
    const unsigned stride=align(position_offset+3u*position_component,std::max({position_component,normal_component,color_bytes,uv_component,weight_component}));
    d.stride=stride;d.bytes.assign(static_cast<std::size_t>(count)*stride,0);
    auto* v=d.bytes.data();
    const auto put16=[&](std::size_t off,std::uint16_t x){std::memcpy(v+off,&x,2);};
    const auto put32=[&](std::size_t off,std::uint32_t x){std::memcpy(v+off,&x,4);};
    const auto putf=[&](std::size_t off,float x){put32(off,std::bit_cast<std::uint32_t>(x));};
    for(unsigned n=0;n<count;++n){
        const std::size_t base=static_cast<std::size_t>(n)*stride;
        if(weight_type==1)for(unsigned k=0;k<weight_count;++k)v[base+k]=64;
        else if(weight_type==2)for(unsigned k=0;k<weight_count;++k)put16(base+k*2u,16384);
        else if(weight_type==3)for(unsigned k=0;k<weight_count;++k)putf(base+k*4u,0.5f);
        if(color_type==7)put32(base+color_offset,0xFF804020u+n*3u);
        else if(color_type)put16(base+color_offset,static_cast<std::uint16_t>(0x1234u+n));
        if(uv==1){v[base+uv_offset]=static_cast<std::uint8_t>(n*17);v[base+uv_offset+1]=static_cast<std::uint8_t>(n*31);}
        else if(uv==2){put16(base+uv_offset,static_cast<std::uint16_t>(n*1000));put16(base+uv_offset+2u,static_cast<std::uint16_t>(n*2000));}
        else if(uv==3){putf(base+uv_offset,0.1f*n);putf(base+uv_offset+4u,0.07f*n);}
        if(through_flag){
            put16(base+position_offset,static_cast<std::uint16_t>(static_cast<std::int16_t>(static_cast<int>(n%256)-64)));
            put16(base+position_offset+2u,static_cast<std::uint16_t>(static_cast<std::int16_t>(static_cast<int>((n*7)%256)-64)));
            put16(base+position_offset+4u,static_cast<std::uint16_t>(n*100));
        }else{
            const float z=-1.0f-0.08f*float(n%64);
            putf(base+position_offset,((int(n%17)-8)*0.25f));
            putf(base+position_offset+4u,((int((n*3)%17)-8)*0.25f));
            putf(base+position_offset+8u,z);
        }
    }
    d.state.vertex_address=0x08810000u;d.state.registers[0xD2]=3;
}
}
int main(){try{
    psprecomp::Runtime rt;auto& memory=rt.memory();
    NativeRenderer renderer(memory);
    Rng rng{0x123456789abcdef0ull};
    unsigned long long compared=0,saw_clip=0,saw_nonfinite=0,saw_weight=0,saw_through=0,saw_reject=0;
    Draw d;
    const unsigned draws=6000;
    for(unsigned index=0;index<draws;++index){
        rng.state=0x123456789abcdef0ull+index*0x9e3779b97f4a7c15ull;
        generate(d,rng,index,true);
        renderer.projection_cache_enabled_=(index%5u)!=0;
        renderer.direct_vertex_reads_enabled_=(index%7u)!=0;
        run_pair(renderer,memory,d,index,compared,saw_clip,saw_nonfinite,saw_weight,saw_through,saw_reject);
    }
    // Textured UV range rejection (encoded cleared), through UV rejection and a
    // nonfinite UV exception, all compared bit for bit with the reference.
    renderer.projection_cache_enabled_=true;renderer.direct_vertex_reads_enabled_=true;
    fix_bench_draw(d,rng,4,16,false,0,7,3,777);
    write24(d.state,0x48,500000.0f);
    run_pair(renderer,memory,d,10000,compared,saw_clip,saw_nonfinite,saw_weight,saw_through,saw_reject);
    fix_bench_draw(d,rng,4,16,true,0,7,3,778);
    for(unsigned k=0;k<d.count;++k){const std::uint32_t bits=std::bit_cast<std::uint32_t>(2000000.0f);std::memcpy(d.bytes.data()+k*d.stride,&bits,4);}
    run_pair(renderer,memory,d,10001,compared,saw_clip,saw_nonfinite,saw_weight,saw_through,saw_reject);
    fix_bench_draw(d,rng,4,16,false,0,7,3,779);
    for(unsigned k=0;k<d.count;++k){const std::uint32_t bits=0x7FC00000u;std::memcpy(d.bytes.data()+k*d.stride,&bits,4);}
    run_pair(renderer,memory,d,10002,compared,saw_clip,saw_nonfinite,saw_weight,saw_through,saw_reject);
    // A finite position can still produce a nonfinite clip after skinning.
    for(unsigned cache=0;cache<2;++cache){
        renderer.projection_cache_enabled_=cache!=0;
        fix_bench_draw(d,rng,4,16,false,3,7,3,780);
        const float weight=std::numeric_limits<float>::quiet_NaN();
        std::memcpy(d.bytes.data(),&weight,sizeof weight);
        run_pair(renderer,memory,d,10003+cache,compared,saw_clip,saw_nonfinite,saw_weight,saw_through,saw_reject);
    }
    std::cout<<"PASS equivalence draws="<<draws<<" checked="<<compared
             <<" clipped="<<saw_clip<<" nonfinite="<<saw_nonfinite<<" weighted="<<saw_weight
             <<" through="<<saw_through<<" rejected="<<saw_reject<<"\n";
    // Timing: reference vs new on representative geometry (warm cache, interleaved
    // chunks so frequency drift affects both sides evenly).
    renderer.projection_cache_enabled_=true;renderer.direct_vertex_reads_enabled_=true;
    struct Case {const char* name;unsigned kind,count;bool through;unsigned weight_type,color_type,uv_type;bool gpu;bool snapshot;bool encode;};
    const Case cases[]={
        {"3D no-weight direct gpu",4,256,false,0,7,3,true,false,true},
        {"3D no-weight snapshot gpu",4,256,false,0,7,3,true,true,true},
        {"3D no-weight snapshot gpu no-encode",4,256,false,0,7,3,true,true,false},
        {"3D no-weight direct cpu",4,256,false,0,7,3,false,false,true},
        {"3D skin-u8 direct gpu",4,256,false,1,5,2,true,false,true},
        {"3D skin-u8 snapshot gpu",4,256,false,1,5,2,true,true,true},
        {"3D skin-u16 snapshot gpu",4,128,false,2,7,3,true,true,true},
        {"2D through direct gpu",4,256,true,0,6,2,true,false,true},
        {"2D through snapshot cpu",4,256,true,0,6,2,false,true,true},
        {"3D skin-u8 untextured cpu",4,256,false,1,0,0,false,false,true},
        {"tiny 3D triangle gpu",3,3,false,0,7,3,true,false,true},
        {"large 3D strip snapshot gpu",4,1024,false,0,7,3,true,true,true},
        {"large 3D strip snapshot gpu no-encode",4,1024,false,0,7,3,true,true,false},
    };
    NoEncodeBackend no_encode;
    for(const auto& c:cases){
        renderer.gpu_raster_=c.encode?nullptr:&no_encode;
        fix_bench_draw(d,rng,c.kind,c.count,c.through,c.weight_type,c.color_type,c.uv_type,uint32_t(c.count*131u+c.uv_type*17u+c.weight_type));
        auto* raw=memory.raw_pointer(d.state.vertex_address,d.bytes.size());
        std::memcpy(raw,d.bytes.data(),d.bytes.size());
        const std::vector<std::uint8_t>* snapshot=c.snapshot?&d.bytes:nullptr;
        NativeRenderer::FlatGeometry old_geo,new_geo;
        new_geo.record_projected=true;
        const unsigned iterations=c.count>=256?2000:4000;
        auto old_run=[&](){bench_old(memory,renderer,d.state,d.kind,d.count,c.gpu,snapshot,old_geo);};
        auto new_run=[&](){bench_new(renderer,d.state,d.kind,d.count,c.gpu,snapshot,new_geo);};
        // Sanity: both paths leave identical geometry.
        bench_old(memory,renderer,d.state,d.kind,d.count,c.gpu,snapshot,old_geo);
        bench_new(renderer,d.state,d.kind,d.count,c.gpu,snapshot,new_geo);
        const auto diff=compare_geometry(old_geo,new_geo);
        if(!diff.empty())throw std::runtime_error(std::string("benchmark geometry differs in ")+diff);
        const auto pair=measure_pair(old_run,new_run,iterations);
        std::cout<<"BENCH "<<c.name<<" [v="<<old_geo.vertices.size()<<" t="<<(old_geo.jobs_ready?old_geo.jobs.size():old_geo.triangles.size())<<" e="<<old_geo.encoded.size()<<"]: old "<<pair.old_cycles<<" cyc / "<<pair.old_ns<<" ns; new "
                 <<pair.new_cycles<<" cyc / "<<pair.new_ns<<" ns; x"<<(pair.old_cycles/pair.new_cycles)<<"\n";
    }
    return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}}

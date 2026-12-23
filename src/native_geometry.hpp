#pragma once
#include "ge_queue.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <span>
#include <vector>
#if defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__SSE2__)
#include <emmintrin.h>
#endif
#if defined(__clang__) || defined(__GNUC__)
#define KON_GEOMETRY_INLINE __attribute__((always_inline)) inline
#define KON_GEOMETRY_ALWAYS_INLINE __attribute__((always_inline))
#else
#define KON_GEOMETRY_INLINE inline
#define KON_GEOMETRY_ALWAYS_INLINE
#endif
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
namespace kon {
// Own column-major transform and polygon clipping. These are GE coordinates,
// not an OpenGL frustum: XY uses the GE 4096-unit range; the far depth clamps
// when depth clipping is enabled. Near clipping precedes perspective division,
// including vertices behind the eye, so discarded endpoints cannot reject XY.
struct GeometryVertex {
    std::array<double,4> clip{},color{};
    double u=0,v=0,q=1,z=0;
    int x=0,y=0;
};
// Clipping one triangle against one plane produces at most four vertices.
// Keep the complete result on the stack without allocating per primitive.
struct ClippedTriangle {
    std::array<GeometryVertex,4> vertices{};unsigned count=0;
    void push_back(const GeometryVertex& vertex){if(count==vertices.size())throw std::runtime_error("Near clipping exceeded four vertices");vertices[count++]=vertex;}
    unsigned size()const{return count;}bool empty()const{return !count;}
    GeometryVertex& front(){return vertices[0];}const GeometryVertex& front()const{return vertices[0];}
    GeometryVertex& operator[](unsigned n){return vertices[n];}
    const GeometryVertex& operator[](unsigned n)const{return vertices[n];}
    auto begin(){return vertices.begin();}auto end(){return vertices.begin()+count;}
    auto begin()const{return vertices.begin();}auto end()const{return vertices.begin()+count;}
};
class NativeGeometry {
public:
    static_assert(std::numeric_limits<float>::is_iec559 && std::numeric_limits<double>::is_iec559);
    static KON_GEOMETRY_INLINE bool is_finite_f32_bits(std::uint32_t bits){
        return (bits&0x7F800000u)!=0x7F800000u;
    }
    static KON_GEOMETRY_INLINE bool all_finite_f32_bits(std::uint32_t a,std::uint32_t b){
        constexpr std::uint32_t kExpMask=0x7F800000u,kExpStep=0x00800000u;
        return ((((a&kExpMask)+kExpStep)|((b&kExpMask)+kExpStep))&0x80000000u)==0u;
    }
    static KON_GEOMETRY_INLINE bool all_finite_f32_bits(std::uint32_t a,std::uint32_t b,std::uint32_t c){
        constexpr std::uint32_t kExpMask=0x7F800000u,kExpStep=0x00800000u;
        return ((((a&kExpMask)+kExpStep)|((b&kExpMask)+kExpStep)|((c&kExpMask)+kExpStep))&0x80000000u)==0u;
    }
    // IEEE-754 finiteness without leaving FP registers: NaN/Inf produce NaN
    // in x-x, so the final comparison fails even with FMA enabled.
    static KON_GEOMETRY_INLINE bool is_finite_f64(double x){
        return (x-x)==0.0;
    }
    static KON_GEOMETRY_INLINE bool all_finite_f64(double a,double b){
        return ((a-a)+(b-b))==0.0;
    }
    static KON_GEOMETRY_INLINE bool all_finite_f64(double a,double b,double c){
        return ((a-a)+(b-b)+(c-c))==0.0;
    }
    static KON_GEOMETRY_INLINE bool all_finite_f64(double a,double b,double c,double d){
        return (((a-a)+(b-b))+((c-c)+(d-d)))==0.0;
    }
#if defined(__aarch64__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
    // Four contiguous doubles: keep the high 32-bit word of each double,
    // shift the sign bit out so the exponent lands in bits 21..31, take the
    // unsigned maximum and reject anything at/above Inf (0xFFE00000).
    static KON_GEOMETRY_INLINE bool finite(const std::array<double,4>& clip){
        const float64x2_t q0=vld1q_f64(clip.data()),q1=vld1q_f64(clip.data()+2);
        const uint32x4_t hi=vuzp2q_u32(vreinterpretq_u32_f64(q0),vreinterpretq_u32_f64(q1));
        return vmaxvq_u32(vshlq_n_u32(hi,1))<0xFFE00000u;
    }
#else
    static KON_GEOMETRY_INLINE bool finite(const std::array<double,4>& clip){return all_finite_f64(clip[0],clip[1],clip[2],clip[3]);}
#endif
    static std::array<double,3> affine(const std::array<float,12>& m,const std::array<double,3>& p){
        std::array<double,3> result{};
        for(unsigned row=0;row<3;++row)result[row]=m[row]*p[0]+m[row+3]*p[1]+m[row+6]*p[2]+m[row+9];
        return result;
    }
    static std::array<double,4> transform(const GeState& state,const std::array<double,3>& p){
        const auto world=affine(state.world,p),eye=affine(state.view,world);
        std::array<double,4> clip{};
        for(unsigned row=0;row<4;++row)clip[row]=state.projection[row]*eye[0]+state.projection[row+4]*eye[1]+state.projection[row+8]*eye[2]+state.projection[row+12];
        // A nonfinite matrix or position (the game itself sent one) is not an
        // error on the PSP: its primitives are dropped (see finite()).
        return clip;
    }
    // The matrices of one draw, converted once for all its vertices. Same
    // operations and order as skin() and transform(), four rows at a time.
    class DrawTransform {
    public:
        DrawTransform(const GeState& state,unsigned bones):world_(affine_matrix(state.world.data())),view_(affine_matrix(state.view.data())),fast_(true),matrices_finite_(true){
            if(bones>bones_.size())throw std::runtime_error("Too many GE bone weights");
            for(unsigned n=0;n<bones;++n){
                bones_[n]=affine_matrix(state.bones.data()+n*12u);
                if(!finite_matrix(bones_[n]))matrices_finite_=false;
            }
            for(unsigned column=0;column<4;++column)for(unsigned row=0;row<4;++row)projection_[column][row]=state.projection[column*4+row];
            if(!finite_matrix(world_) || !finite_matrix(view_) || !finite_matrix(projection_)){fast_=false;matrices_finite_=false;}
            if(fast_){
                world_plan_=diagonal_plan(world_);view_plan_=diagonal_plan(view_);
                const auto masks=projection_masks(projection_);
                if(masks[0]==1u && masks[1]==2u && masks[2]==12u && masks[3]==4u)projection_plan_=1;
            }
        }
        KON_GEOMETRY_INLINE std::array<double,4> skin(const std::array<double,4>& position,std::span<const double> weights)const{return skin_impl<true>(position,weights);}
        KON_GEOMETRY_INLINE std::array<double,4> skin_finite(const std::array<double,4>& position,std::span<const double> weights)const{return skin_impl<false>(position,weights);}
        KON_GEOMETRY_INLINE std::array<double,4> transform_finite(const std::array<double,4>& position)const{
            if(fast_){
                const auto world=world_plan_?multiply_diagonal(world_,position):multiply(world_,position);
                const auto view=view_plan_?multiply_diagonal(view_,world):multiply(view_,world);
                return projection_plan_?multiply_projection_standard(projection_,view):multiply(projection_,view);
            }
            return multiply(projection_,multiply(view_,multiply(world_,position)));
        }
        KON_GEOMETRY_INLINE std::array<double,4> transform_fallback(const std::array<double,4>& position)const{
            return multiply(projection_,multiply(view_,multiply(world_,position)));
        }
        KON_GEOMETRY_INLINE std::array<double,4> transform(const std::array<double,4>& position)const{
            if(fast_ && NativeGeometry::all_finite_f64(position[0],position[1],position[2]))return transform_finite(position);
            return multiply(projection_,multiply(view_,multiply(world_,position)));
        }
        // True when every matrix used by this draw (world, view, projection
        // and the supplied bones) is finite. Finite float vertex/weight inputs
        // then cannot leave the double exponent range in these few products.
        KON_GEOMETRY_INLINE bool matrices_finite()const{return matrices_finite_;}
    private:
        template<bool CheckWeight>
        KON_GEOMETRY_INLINE std::array<double,4> skin_impl(const std::array<double,4>& position,std::span<const double> weights)const{
            std::array<double,4> result{};
            const auto count=weights.size();
#if defined(__aarch64__)
            const float64x2_t p0=vdupq_n_f64(position[0]),p1=vdupq_n_f64(position[1]),p2=vdupq_n_f64(position[2]);
            float64x2_t r01=vdupq_n_f64(0.0);double r2=0.0;
            for(unsigned n=0;n<count;++n){
                if constexpr(CheckWeight)if(!NativeGeometry::is_finite_f64(weights[n]))throw std::runtime_error("Nonfinite GE skin weight");
                const auto& m=bones_[n];
                float64x2_t t01=vmulq_f64(vld1q_f64(m.c[0]),p0);
                t01=vaddq_f64(t01,vmulq_f64(vld1q_f64(m.c[1]),p1));
                t01=vaddq_f64(t01,vmulq_f64(vld1q_f64(m.c[2]),p2));
                t01=vaddq_f64(t01,vld1q_f64(m.c[3]));
                const double t2=m.c[0][2]*position[0]+m.c[1][2]*position[1]+m.c[2][2]*position[2]+m.c[3][2];
                const float64x2_t w=vdupq_n_f64(weights[n]);
                r01=vaddq_f64(r01,vmulq_f64(t01,w));r2+=t2*weights[n];
            }
            vst1q_f64(&result[0],r01);result[2]=r2;
#elif defined(__SSE2__)
            const __m128d p0=_mm_set1_pd(position[0]),p1=_mm_set1_pd(position[1]),p2=_mm_set1_pd(position[2]);
            __m128d r01=_mm_setzero_pd();double r2=0.0;
            for(unsigned n=0;n<count;++n){
                if constexpr(CheckWeight)if(!NativeGeometry::is_finite_f64(weights[n]))throw std::runtime_error("Nonfinite GE skin weight");
                const auto& m=bones_[n];
                __m128d t01=_mm_mul_pd(_mm_loadu_pd(m.c[0]),p0);
                t01=_mm_add_pd(t01,_mm_mul_pd(_mm_loadu_pd(m.c[1]),p1));
                t01=_mm_add_pd(t01,_mm_mul_pd(_mm_loadu_pd(m.c[2]),p2));
                t01=_mm_add_pd(t01,_mm_loadu_pd(m.c[3]));
                const double t2=m.c[0][2]*position[0]+m.c[1][2]*position[1]+m.c[2][2]*position[2]+m.c[3][2];
                const __m128d w=_mm_set1_pd(weights[n]);
                r01=_mm_add_pd(r01,_mm_mul_pd(t01,w));r2+=t2*weights[n];
            }
            _mm_storeu_pd(&result[0],r01);result[2]=r2;
#else
            double r0=0.0,r1=0.0,r2=0.0;
            for(unsigned n=0;n<count;++n){
                if constexpr(CheckWeight)if(!NativeGeometry::is_finite_f64(weights[n]))throw std::runtime_error("Nonfinite GE skin weight");
                const auto& m=bones_[n];
                const double t0=m.c[0][0]*position[0]+m.c[1][0]*position[1]+m.c[2][0]*position[2]+m.c[3][0];
                const double t1=m.c[0][1]*position[0]+m.c[1][1]*position[1]+m.c[2][1]*position[2]+m.c[3][1];
                const double t2=m.c[0][2]*position[0]+m.c[1][2]*position[1]+m.c[2][2]*position[2]+m.c[3][2];
                r0+=t0*weights[n];r1+=t1*weights[n];r2+=t2*weights[n];
            }
            result[0]=r0;result[1]=r1;result[2]=r2;
#endif
            // The affine row 3 is zero; only a nonfinite position can make it NaN.
            if(!NativeGeometry::all_finite_f64(position[0],position[1],position[2])){
                const double row3=0.0*position[0]+0.0*position[1]+0.0*position[2]+0.0;
                for(unsigned n=0;n<count;++n)result[3]+=row3*weights[n];
            }
            return result;
        }
        using Matrix=std::array<std::array<double,4>,4>; // columns
        struct Affine { double c[4][3]; }; // columns, only rows 0..2 are nonzero
        static Affine affine_matrix(const float* m){
            Affine out;for(unsigned column=0;column<4;++column)for(unsigned row=0;row<3;++row)out.c[column][row]=m[column*3+row];return out;
        }
        static std::array<double,4> multiply(const Affine& m,const std::array<double,4>& p){
            std::array<double,4> result{};
#if defined(__aarch64__)
            const float64x2_t p0=vdupq_n_f64(p[0]),p1=vdupq_n_f64(p[1]),p2=vdupq_n_f64(p[2]);
            float64x2_t r01=vmulq_f64(vld1q_f64(m.c[0]),p0);
            r01=vaddq_f64(r01,vmulq_f64(vld1q_f64(m.c[1]),p1));
            r01=vaddq_f64(r01,vmulq_f64(vld1q_f64(m.c[2]),p2));
            r01=vaddq_f64(r01,vld1q_f64(m.c[3]));
            vst1q_f64(&result[0],r01);
            result[2]=m.c[0][2]*p[0]+m.c[1][2]*p[1]+m.c[2][2]*p[2]+m.c[3][2];
#elif defined(__SSE2__)
            const __m128d p0=_mm_set1_pd(p[0]),p1=_mm_set1_pd(p[1]),p2=_mm_set1_pd(p[2]);
            __m128d r01=_mm_mul_pd(_mm_loadu_pd(m.c[0]),p0);
            r01=_mm_add_pd(r01,_mm_mul_pd(_mm_loadu_pd(m.c[1]),p1));
            r01=_mm_add_pd(r01,_mm_mul_pd(_mm_loadu_pd(m.c[2]),p2));
            r01=_mm_add_pd(r01,_mm_loadu_pd(m.c[3]));
            _mm_storeu_pd(&result[0],r01);
            result[2]=m.c[0][2]*p[0]+m.c[1][2]*p[1]+m.c[2][2]*p[2]+m.c[3][2];
#else
            for(unsigned row=0;row<3;++row)result[row]=m.c[0][row]*p[0]+m.c[1][row]*p[1]+m.c[2][row]*p[2]+m.c[3][row];
#endif
            return result;
        }
        static double affine_row_exact(const Affine& m,unsigned row,const std::array<double,4>& p){
            return m.c[0][row]*p[0]+m.c[1][row]*p[1]+m.c[2][row]*p[2]+m.c[3][row];
        }
        static double projection_row_exact(const Matrix& m,unsigned row,const std::array<double,4>& p){
            return m[0][row]*p[0]+m[1][row]*p[1]+m[2][row]*p[2]+m[3][row];
        }
        static bool finite_matrix(const Affine& m){
            for(unsigned c=0;c<4;++c)if(!NativeGeometry::all_finite_f64(m.c[c][0],m.c[c][1],m.c[c][2]))return false;
            return true;
        }
        static bool finite_matrix(const Matrix& m){
            for(unsigned c=0;c<4;++c)if(!NativeGeometry::finite(m[c]))return false;
            return true;
        }
        static unsigned diagonal_plan(const Affine& m){
            for(unsigned row=0;row<3;++row)for(unsigned c=0;c<3;++c)if(c!=row && m.c[c][row]!=0.0)return 0;
            return 1;
        }
        static std::array<unsigned,4> projection_masks(const Matrix& m){
            std::array<unsigned,4> masks{};
            for(unsigned row=0;row<4;++row)for(unsigned c=0;c<4;++c)if(m[c][row]!=0.0)masks[row]|=1u<<c;
            return masks;
        }
        static KON_GEOMETRY_INLINE std::array<double,4> multiply_diagonal(const Affine& m,const std::array<double,4>& p){
            std::array<double,4> r{};
            r[0]=m.c[0][0]*p[0]+m.c[3][0];
            r[1]=m.c[1][1]*p[1]+m.c[3][1];
            r[2]=m.c[2][2]*p[2]+m.c[3][2];
            // A zero result may differ in signed zero after the skipped terms.
            if(!(r[0]!=0.0))r[0]=affine_row_exact(m,0,p);
            if(!(r[1]!=0.0))r[1]=affine_row_exact(m,1,p);
            if(!(r[2]!=0.0))r[2]=affine_row_exact(m,2,p);
            return r;
        }
        static KON_GEOMETRY_INLINE std::array<double,4> multiply_projection_standard(const Matrix& m,const std::array<double,4>& p){
            std::array<double,4> r{};
            r[0]=m[0][0]*p[0];
            r[1]=m[1][1]*p[1];
            r[2]=m[2][2]*p[2]+m[3][2];
            r[3]=m[2][3]*p[2];
            if(!(r[0]!=0.0))r[0]=projection_row_exact(m,0,p);
            if(!(r[1]!=0.0))r[1]=projection_row_exact(m,1,p);
            if(!(r[2]!=0.0))r[2]=projection_row_exact(m,2,p);
            if(!(r[3]!=0.0))r[3]=projection_row_exact(m,3,p);
            return r;
        }
        static std::array<double,4> multiply(const Matrix& m,const std::array<double,4>& p){
            std::array<double,4> result{};
#if defined(__aarch64__)
            const float64x2_t p0=vdupq_n_f64(p[0]),p1=vdupq_n_f64(p[1]),p2=vdupq_n_f64(p[2]);
            const auto pair=[&](unsigned row){
                float64x2_t r=vmulq_f64(vld1q_f64(m[0].data()+row),p0);
                r=vaddq_f64(r,vmulq_f64(vld1q_f64(m[1].data()+row),p1));
                r=vaddq_f64(r,vmulq_f64(vld1q_f64(m[2].data()+row),p2));
                return vaddq_f64(r,vld1q_f64(m[3].data()+row));
            };
            vst1q_f64(&result[0],pair(0));vst1q_f64(&result[2],pair(2));
#elif defined(__SSE2__)
            const __m128d p0=_mm_set1_pd(p[0]),p1=_mm_set1_pd(p[1]),p2=_mm_set1_pd(p[2]);
            const auto pair=[&](unsigned row){
                __m128d r=_mm_mul_pd(_mm_loadu_pd(m[0].data()+row),p0);
                r=_mm_add_pd(r,_mm_mul_pd(_mm_loadu_pd(m[1].data()+row),p1));
                r=_mm_add_pd(r,_mm_mul_pd(_mm_loadu_pd(m[2].data()+row),p2));
                return _mm_add_pd(r,_mm_loadu_pd(m[3].data()+row));
            };
            _mm_storeu_pd(&result[0],pair(0));_mm_storeu_pd(&result[2],pair(2));
#else
            for(unsigned row=0;row<4;++row)result[row]=m[0][row]*p[0]+m[1][row]*p[1]+m[2][row]*p[2]+m[3][row];
#endif
            return result;
        }
        std::array<Affine,8> bones_;Affine world_,view_;Matrix projection_;
        unsigned world_plan_=0,view_plan_=0,projection_plan_=0;bool fast_=false,matrices_finite_=false;
    };
    static std::array<double,3> skin(const GeState& state,const std::array<double,3>& position,std::span<const double> weights){
        if(weights.size()>8)throw std::runtime_error("Too many GE bone weights");
        std::array<double,3> result{};
        for(unsigned n=0;n<weights.size();++n){
            if(!is_finite_f64(weights[n]))throw std::runtime_error("Nonfinite GE skin weight");
            std::array<float,12> bone;std::copy_n(state.bones.begin()+n*12u,12,bone.begin());const auto transformed=affine(bone,position);
            for(unsigned axis=0;axis<3;++axis)result[axis]+=transformed[axis]*weights[n];
        }
        return result;
    }
    static GeometryVertex interpolate(const GeometryVertex& a,const GeometryVertex& b,double t){
        GeometryVertex out;
        for(unsigned i=0;i<4;++i){out.clip[i]=a.clip[i]+(b.clip[i]-a.clip[i])*t;out.color[i]=a.color[i]+(b.color[i]-a.color[i])*t;}
        out.u=a.u+(b.u-a.u)*t;out.v=a.v+(b.v-a.v)*t;return out;
    }
    static ClippedTriangle clip_triangle(const GeState& state,const GeometryVertex& a,const GeometryVertex& b,const GeometryVertex& c){
        const GeometryVertex* input[3]={&a,&b,&c};
        unsigned outside_near=0,outside_far=0,behind=0;
        for(const auto* vertex:input){outside_near+=vertex->clip[2]<-vertex->clip[3];outside_far+=vertex->clip[2]>vertex->clip[3];behind+=vertex->clip[3]<=0;}
        if(behind==3 || outside_near==3 || outside_far==3)return {};
        const auto unchanged=[&](){ClippedTriangle out;for(const auto* v:input)out.push_back(*v);return out;};
        // Without clipping, partial near/far crossings are allowed; viewport Z
        // bounds decide whether the primitive survives. W<=0 cannot project.
        if(!(state.registers[0x1C]&1u)){if(behind)return {};return unchanged();}
        // Most triangles lie entirely in front of the near plane. Their
        // output is already identical to input; avoid building it again.
        if(!outside_near)return unchanged();
        // Sutherland-Hodgman against z+w>=0, carrying the unprojected UV/color.
        ClippedTriangle output;const GeometryVertex* previous=input[2];double previous_distance=previous->clip[2]+previous->clip[3];
        for(const auto* current:input){
            const auto distance=current->clip[2]+current->clip[3];
            if((distance>=0)!=(previous_distance>=0)){
                auto intersection=interpolate(*previous,*current,previous_distance/(previous_distance-distance));
                intersection.clip[2]=-intersection.clip[3];
                output.push_back(intersection);
            }
            if(distance>=0)output.push_back(*current);
            previous=current;previous_distance=distance;
        }
        return output;
    }
    struct Viewport {
        double sx[3]{},ox[3]{};unsigned offset_x=0,offset_y=0;bool clipping=false;
        explicit Viewport(const GeState& state){
            const auto& r=state.registers;
            for(unsigned n=0;n<3;++n){sx[n]=GeState::float24(r[0x42+n]);ox[n]=GeState::float24(r[0x45+n]);}
            offset_x=r[0x4C]&65535u;offset_y=r[0x4D]&65535u;clipping=(r[0x1C]&1u)!=0;
        }
        KON_GEOMETRY_INLINE bool project(GeometryVertex& vertex)const{
            // A zero-W point remaining exactly on the plane is not projectable.
            // Reject its primitive rather than aborting the entire game renderer.
            if(vertex.clip[3]<=0)return false;
            vertex.q=1.0/vertex.clip[3];
            double x,y;
#if defined(__aarch64__)
            const float64x2_t xy=vaddq_f64(vmulq_f64(vmulq_f64(vld1q_f64(&vertex.clip[0]),vdupq_n_f64(vertex.q)),vld1q_f64(sx)),vld1q_f64(ox));
            double both[2];vst1q_f64(both,xy);x=both[0];y=both[1];
#elif defined(__SSE2__)
            const __m128d c01=_mm_loadu_pd(&vertex.clip[0]);
            const __m128d xy=_mm_add_pd(_mm_mul_pd(_mm_mul_pd(c01,_mm_set1_pd(vertex.q)),_mm_loadu_pd(sx)),_mm_loadu_pd(ox));
            double both[2];_mm_storeu_pd(both,xy);x=both[0];y=both[1];
#else
            x=vertex.clip[0]*vertex.q*sx[0]+ox[0];
            y=vertex.clip[1]*vertex.q*sx[1]+ox[1];
#endif
            const double z=vertex.clip[2]*vertex.q*sx[2]+ox[2];
            if(!all_finite_f64(x,y,z))throw std::runtime_error("Nonfinite GE viewport");
            if(x<0 || y<0 || x>=4095.96875 || y>=4095.96875)return false;
            if(!clipping && (z<0 || z>=65536))return false;
            vertex.x=static_cast<int>(x*16.0+0.375-static_cast<double>(offset_x));
            vertex.y=static_cast<int>(y*16.0+0.375-static_cast<double>(offset_y));
            vertex.z=static_cast<std::uint16_t>(std::clamp(z,0.0,65535.0));return true;
        }
    };
    static bool project(const GeState& state,GeometryVertex& vertex){return Viewport(state).project(vertex);}
};
}
#if defined(__clang__)
#pragma clang fp contract(on)
#endif

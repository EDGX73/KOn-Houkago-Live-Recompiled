#pragma once
// fastgeo22: adaptador rápido de NativeGpuRasterTriangle + params[32] a la
// lista de vértices de hw18. Salida bit a bit idéntica a
// hw19::adapt_draw(..., {.allow_depth_only_clear = true}) pero escribe
// directamente en dst (sin std::vector ni lectura de dst), con una ruta
// rápida para jobs totalmente dentro de sus bounds.
//
// Solo depende de src/native_gpu_raster.hpp y de la STL. No usa fast-math.

#include "native_gpu_raster.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace kon {

// Layout exacto de hw18::Vertex / hw19::Hw18Vertex (40 bytes).
struct NativeGpuVertex {
    float x = 0.0f, y = 0.0f;       // posición 4x en píxeles (0..1920, 0..1088)
    float u = 0.0f, v = 0.0f;       // UV normalizado (u/width, v/height)
    float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f; // color 0..255
    float z = 0.0f;                 // profundidad 0..65535
    float w = 1.0f;                 // peso perspectiva (1 en afín/no texturado)
};
static_assert(sizeof(NativeGpuVertex) == 40, "NativeGpuVertex layout must remain 40 bytes");
static_assert(offsetof(NativeGpuVertex, x) == 0 && offsetof(NativeGpuVertex, y) == 4 &&
              offsetof(NativeGpuVertex, u) == 8 && offsetof(NativeGpuVertex, v) == 12 &&
              offsetof(NativeGpuVertex, r) == 16 && offsetof(NativeGpuVertex, g) == 20 &&
              offsetof(NativeGpuVertex, b) == 24 && offsetof(NativeGpuVertex, a) == 28 &&
              offsetof(NativeGpuVertex, z) == 32 && offsetof(NativeGpuVertex, w) == 36,
              "NativeGpuVertex attribute offsets changed");

// Mismos valores numéricos que VkCompareOp / hw19::NativeGpuCompare.
enum class NativeGpuCompare : std::uint32_t {
    Never = 0,
    Less = 1,
    Equal = 2,
    LessOrEqual = 3,
    Greater = 4,
    NotEqual = 5,
    GreaterOrEqual = 6,
    Always = 7,
};

// Mismos campos y semántica que hw19::Hw18DrawState.
struct NativeGpuDrawState {
    bool tex = false;
    bool persp = false;
    bool late = false;
    bool blend = false;
    int blendMode = 0;
    bool depthTest = false;
    bool depthWrite = false;
    NativeGpuCompare compare = NativeGpuCompare::Always;
    bool alphaTest = false;
    std::uint8_t alphaMask = 0xFFu;
    std::uint8_t alphaRef = 0u;
    bool depthOnly = false;
    bool colorWrite = true;
    std::uint32_t keepMask = 0u;
    // Fixed blend factors (24-bit RGB, red in the low byte). blendMode 3:
    // source alpha + fixed destination; 4: fixed source + fixed destination.
    std::uint32_t fixA = 0u;
    std::uint32_t fixB = 0u;
};

enum class NativeGpuFallback : std::uint8_t {
    None = 0,
    InvalidParameters,
    ScissorOutsideTarget,
    UnsupportedFormat,
    UnsupportedKeepMask,
    UnsupportedFlags,
    UnsupportedBlend,
    UnsupportedDepthCompare,
    UnsupportedAlphaCompare,
    UnsupportedTexFunc,
    UnsupportedWrap,
    InvalidTextureSize,
    NearestFilterUnsupported,
    InvalidTriangle,
    InvalidJobBounds,
    NonFiniteAttribute,
    ColorOutOfRange,
    DepthOutOfRange,
    TextureCoordinateOutOfRange,
    ClippingFailure,
};

inline const char* native_gpu_fallback_name(NativeGpuFallback reason) noexcept {
    switch (reason) {
        case NativeGpuFallback::None: return "none";
        case NativeGpuFallback::InvalidParameters: return "invalid-parameters";
        case NativeGpuFallback::ScissorOutsideTarget: return "scissor-outside-target";
        case NativeGpuFallback::UnsupportedFormat: return "unsupported-format";
        case NativeGpuFallback::UnsupportedKeepMask: return "unsupported-keep-mask";
        case NativeGpuFallback::UnsupportedFlags: return "unsupported-flags";
        case NativeGpuFallback::UnsupportedBlend: return "unsupported-blend";
        case NativeGpuFallback::UnsupportedDepthCompare: return "unsupported-depth-compare";
        case NativeGpuFallback::UnsupportedAlphaCompare: return "unsupported-alpha-compare";
        case NativeGpuFallback::UnsupportedTexFunc: return "unsupported-texfunc";
        case NativeGpuFallback::UnsupportedWrap: return "unsupported-wrap";
        case NativeGpuFallback::InvalidTextureSize: return "invalid-texture-size";
        case NativeGpuFallback::NearestFilterUnsupported: return "nearest-filter-unsupported";
        case NativeGpuFallback::InvalidTriangle: return "invalid-triangle";
        case NativeGpuFallback::InvalidJobBounds: return "invalid-job-bounds";
        case NativeGpuFallback::NonFiniteAttribute: return "non-finite-attribute";
        case NativeGpuFallback::ColorOutOfRange: return "color-out-of-range";
        case NativeGpuFallback::DepthOutOfRange: return "depth-out-of-range";
        case NativeGpuFallback::TextureCoordinateOutOfRange: return "texture-coordinate-out-of-range";
        case NativeGpuFallback::ClippingFailure: return "clipping-failure";
    }
    return "unknown";
}

namespace fastgeo_detail {

inline NativeGpuFallback validate_state(const std::array<std::uint32_t, 32>& p,
                                        NativeGpuDrawState& out) noexcept {
    out = NativeGpuDrawState{};

    const std::uint64_t stride = p[7];
    const std::uint64_t zstride = p[8];
    const std::uint64_t left = p[21], top = p[22], right = p[23], bottom = p[24];

    if (stride == 0 || stride > 2044 || left > right || top > bottom ||
        right > stride || bottom > 1024) {
        return NativeGpuFallback::InvalidParameters;
    }
    if (p[9] != 0u) return NativeGpuFallback::UnsupportedFormat;
    const std::uint32_t keep = p[10];
    const bool depthOnly = keep == 0xFFFFu;
    if (keep != 0u && !depthOnly) return NativeGpuFallback::UnsupportedKeepMask;
    if (depthOnly) {
        // allow_depth_only_clear siempre activo en este adaptador.
        if (p[11] != 0x12u) return NativeGpuFallback::UnsupportedFlags;
        for (std::size_t i = 12; i <= 20; ++i) {
            if (p[i] != 0u) return NativeGpuFallback::UnsupportedKeepMask;
        }
    }

    const std::uint32_t flags = p[11];
    if ((flags & ~0x7Fu) != 0u) return NativeGpuFallback::UnsupportedFlags;
    const bool textured = (flags & 1u) != 0u;
    const bool through = (flags & 2u) != 0u;
    const bool blendOn = (flags & 4u) != 0u;
    const bool depthTest = (flags & 8u) != 0u;
    const bool depthWrite = (flags & 16u) != 0u;
    const bool earlyDepth = (flags & 32u) != 0u;
    const bool alphaTest = (flags & 64u) != 0u;

    if (earlyDepth != (depthTest && !alphaTest)) {
        return NativeGpuFallback::UnsupportedFlags;
    }
    if (right > 480 || bottom > 272) return NativeGpuFallback::ScissorOutsideTarget;
    if ((depthTest || depthWrite) &&
        (zstride == 0 || zstride > 2044 || right > zstride)) {
        return NativeGpuFallback::InvalidParameters;
    }

    out.tex = textured;
    out.persp = textured && !through;
    out.blend = blendOn;
    out.blendMode = 0;
    out.depthWrite = depthWrite;
    out.depthTest = depthTest || (depthWrite && !depthTest);
    out.late = (depthTest && alphaTest) || (!depthTest && depthWrite);
    out.compare = NativeGpuCompare::Always;
    out.depthOnly = depthOnly;
    out.colorWrite = !depthOnly;
    out.keepMask = keep;

    if (depthTest) {
        const std::uint32_t depthFn = p[13] & 7u;
        if (depthFn == 1u) out.compare = NativeGpuCompare::Always;
        else if (depthFn == 6u) out.compare = NativeGpuCompare::Greater;
        else return NativeGpuFallback::UnsupportedDepthCompare;
    }

    if (blendOn) {
        const std::uint32_t blend = p[14] & 0xFFFFFFu;
        if (blend == 0x32u) {
            out.blendMode = 1;
        } else if (blend == 0xA2u) {
            out.fixB = p[16] & 0xFFFFFFu;
            out.blendMode = out.fixB == 0xFFFFFFu ? 2 : 3;
        } else if (blend == 0xAAu) {
            out.fixA = p[15] & 0xFFFFFFu;
            out.fixB = p[16] & 0xFFFFFFu;
            out.blendMode = 4;
        } else {
            return NativeGpuFallback::UnsupportedBlend;
        }
    }

    out.alphaTest = alphaTest;
    out.alphaMask = 0xFFu;
    out.alphaRef = 0u;
    if (alphaTest) {
        const std::uint32_t alphaReg = p[12] & 0xFFFFFFu;
        if ((alphaReg & 7u) != 6u) return NativeGpuFallback::UnsupportedAlphaCompare;
        out.alphaMask = static_cast<std::uint8_t>((alphaReg >> 16u) & 0xFFu);
        out.alphaRef = static_cast<std::uint8_t>((alphaReg >> 8u) & 0xFFu);
    }

    if (textured) {
        if ((p[17] & 0x1FFFFu) != 0x100u) return NativeGpuFallback::UnsupportedTexFunc;
        const std::uint64_t tw = p[18];
        const std::uint64_t th = p[19];
        if (tw == 0 || th == 0 || tw > 512 || th > 512) {
            return NativeGpuFallback::InvalidTextureSize;
        }
        if ((p[20] & 0x101u) != 0u) return NativeGpuFallback::UnsupportedWrap;
    }
    return NativeGpuFallback::None;
}

struct InternalVertex {
    double x = 0.0, y = 0.0;
    double r = 0.0, g = 0.0, b = 0.0, a = 0.0;
    double z = 0.0;
    double up = 0.0, vp = 0.0, w = 1.0;
};

struct Polygon {
    std::array<InternalVertex, 8> v;
    unsigned n = 0;
};

inline bool is_finite_d(double value) noexcept {
    return (value - value) == 0.0;
}

inline bool is_finite_f(float value) noexcept {
    return (std::bit_cast<std::uint32_t>(value) & 0x7F800000u) != 0x7F800000u;
}

// Comprueba si (value * weight) / weight devuelve exactamente los mismos bits
// IEEE-754 que value, con weight = pv / 4096 (1 <= pv <= 4096).
// Cuando pv es potencia de dos, basta evitar subnormales en el producto
// (exponente sesgado >= 13, o ±0). En el resto, si los 12 bits bajos de la
// mantisa de value son 0, la mantisa tiene <= 41 bits y M * pv < 2^53 es
// exacto en doble precisión.
inline bool roundtrip_weight_exact(double value, bool pow2_weight) noexcept {
    const std::uint64_t bits = std::bit_cast<std::uint64_t>(value);
    const bool in_range =
        ((bits & 0x7FF0000000000000ull) >= (13ull << 52)) ||
        ((bits & 0x7FFFFFFFFFFFFFFFull) == 0u);
    return in_range && (pow2_weight || (bits & 0xFFFull) == 0u);
}

inline InternalVertex lerp_vertex(const InternalVertex& a, const InternalVertex& b,
                                  double t) noexcept {
    InternalVertex out;
    out.x = a.x + (b.x - a.x) * t;
    out.y = a.y + (b.y - a.y) * t;
    out.r = a.r + (b.r - a.r) * t;
    out.g = a.g + (b.g - a.g) * t;
    out.b = a.b + (b.b - a.b) * t;
    out.a = a.a + (b.a - a.a) * t;
    out.z = a.z + (b.z - a.z) * t;
    out.up = a.up + (b.up - a.up) * t;
    out.vp = a.vp + (b.vp - a.vp) * t;
    out.w = a.w + (b.w - a.w) * t;
    return out;
}

inline void clip_plane(const Polygon& in, Polygon& out, int axis, double bound,
                       bool keepGreater) noexcept {
    out.n = 0;
    if (in.n == 0) return;
    unsigned prev_idx = in.n - 1u;
    for (unsigned i = 0; i < in.n; ++i) {
        const InternalVertex& cur = in.v[i];
        const InternalVertex& prev = in.v[prev_idx];
        prev_idx = i;
        const double cc = axis == 0 ? cur.x : cur.y;
        const double pc = axis == 0 ? prev.x : prev.y;
        const bool curInside = keepGreater ? cc >= bound : cc <= bound;
        const bool prevInside = keepGreater ? pc >= bound : pc <= bound;
        if (curInside != prevInside) {
            const double denom = cc - pc;
            if (denom != 0.0 && is_finite_d(denom)) {
                double t = (bound - pc) / denom;
                t = std::clamp(t, 0.0, 1.0);
                InternalVertex cut = lerp_vertex(prev, cur, t);
                if (axis == 0) cut.x = bound; else cut.y = bound;
                if (out.n < out.v.size()) out.v[out.n++] = cut;
            }
        }
        if (curInside && out.n < out.v.size()) out.v[out.n++] = cur;
    }
}

inline float finite_float(double value) noexcept {
    return is_finite_d(value) ? static_cast<float>(value) : 0.0f;
}

// División exacta por una dimensión de textura potencia de dos: multiplicar
// por su recíproco (también exacto) da el mismo bit pattern IEEE que dividir.
inline double div_tex(double value, double dim, double inv_pow2) noexcept {
    return inv_pow2 != 0.0 ? value * inv_pow2 : value / dim;
}

struct EmitResult {
    bool ok = true;
    bool emitted = false;
};

inline EmitResult emit_triangle(const InternalVertex& va, const InternalVertex& vb,
                                const InternalVertex& vc, bool textured,
                                NativeGpuVertex* dst, std::size_t& count,
                                std::size_t capacity) noexcept {
    const double area2 = (vb.x - va.x) * (vc.y - va.y) -
                         (vb.y - va.y) * (vc.x - va.x);
    if (!(area2 > 0.0) || !is_finite_d(area2)) return {true, false};
    if (capacity - count < 3u) return {false, false};
    const InternalVertex* src[3] = {&va, &vb, &vc};
    for (const InternalVertex* s : src) {
        if (!is_finite_d(s->x) || !is_finite_d(s->y) ||
            !is_finite_d(s->z) || !is_finite_d(s->w) ||
            !is_finite_d(s->up) || !is_finite_d(s->vp) ||
            !(s->w > 0.0)) {
            return {false, false};
        }
    }
    NativeGpuVertex tmp[3];
    for (unsigned i = 0; i < 3; ++i) {
        const InternalVertex* s = src[i];
        NativeGpuVertex vtx;
        vtx.x = finite_float(s->x * 4.0);
        vtx.y = finite_float(s->y * 4.0);
        if (textured) {
            vtx.u = finite_float(s->up / s->w);
            vtx.v = finite_float(s->vp / s->w);
            vtx.w = finite_float(s->w);
        } else {
            vtx.u = 0.0f;
            vtx.v = 0.0f;
            vtx.w = 1.0f;
        }
        vtx.r = finite_float(s->r);
        vtx.g = finite_float(s->g);
        vtx.b = finite_float(s->b);
        vtx.a = finite_float(s->a);
        vtx.z = finite_float(s->z);
        if (!is_finite_f(vtx.x) || !is_finite_f(vtx.y) ||
            !is_finite_f(vtx.u) || !is_finite_f(vtx.v) ||
            !is_finite_f(vtx.z) || !is_finite_f(vtx.w) ||
            !is_finite_f(vtx.r) || !is_finite_f(vtx.g) ||
            !is_finite_f(vtx.b) || !is_finite_f(vtx.a)) {
            return {false, false};
        }
        tmp[i] = vtx;
    }
    NativeGpuVertex* out = dst + count;
    out[0] = tmp[0];
    out[1] = tmp[1];
    out[2] = tmp[2];
    count += 3u;
    return {true, true};
}

// MODE 0: sin textura; MODE 1: textura afín; MODE 2: textura perspectiva.
#if defined(__ANDROID__) && defined(__aarch64__)
template <int MODE, bool Prevalidated = false>
#else
template <int MODE>
#endif
std::ptrdiff_t append_impl(std::span<const kon::NativeGpuRasterTriangle> jobs,
                           const std::array<std::uint32_t, 32>& p,
                           NativeGpuVertex* dst, std::size_t capacity) noexcept {
    const std::uint32_t left = p[21], top = p[22], right = p[23], bottom = p[24];
    if (left == right || top == bottom || jobs.empty()) return 0;

    double twd = 1.0, thd = 1.0, invTw = 0.0, invTh = 0.0;
    if constexpr (MODE != 0) {
        twd = static_cast<double>(p[18]);
        thd = static_cast<double>(p[19]);
        if ((p[18] & (p[18] - 1u)) == 0u) invTw = 1.0 / twd;
        if ((p[19] & (p[19] - 1u)) == 0u) invTh = 1.0 / thd;
    }

    std::size_t count = 0;
    const NativeGpuRasterTriangle* it = jobs.data();
    const NativeGpuRasterTriangle* const end = it + jobs.size();
    for (; it != end; ++it) {
        const NativeGpuRasterTriangle& job = *it;
        const std::uint32_t b0 = job.state[0], b1 = job.state[1];
        const std::uint32_t b2 = job.state[2], b3 = job.state[3];
#if defined(__ANDROID__) && defined(__aarch64__)
        const std::int32_t* xy = job.xy.data();
        const double* const attr = job.attributes.data();
        std::uint32_t jobFlags;
        if constexpr (!Prevalidated) {
            if (b0 < left || b1 < top || b2 > right || b3 > bottom ||
                b0 >= b2 || b1 >= b3) {
                return -1;
            }

            for (unsigned i = 0; i < 6; ++i) {
                if (static_cast<std::uint32_t>(xy[i]) + 1048576u > 2097152u) return -1;
            }

            bool attrs_ok = true;
            for (unsigned v = 0; v < 3; ++v) {
                const double* const q = attr + v * 8u;
                const bool col =
                    (q[0] >= 0.0) & (q[0] <= 255.0) &
                    (q[1] >= 0.0) & (q[1] <= 255.0) &
                    (q[2] >= 0.0) & (q[2] <= 255.0) &
                    (q[3] >= 0.0) & (q[3] <= 255.0);
                const bool dep = (q[7] >= 0.0) & (q[7] <= 65535.0);
                bool uvq;
                if constexpr (MODE != 0) {
                    uvq = (std::fabs(q[4]) <= 1000000.0) &
                          (std::fabs(q[5]) <= 1000000.0) &
                          is_finite_d(q[6]);
                } else {
                    uvq = is_finite_d(q[4]) && is_finite_d(q[5]) &&
                          is_finite_d(q[6]);
                }
                attrs_ok &= col & dep & uvq;
            }
            if (!attrs_ok) return -1;

            const std::int64_t area =
                std::int64_t(xy[2] - xy[0]) * std::int64_t(xy[5] - xy[1]) -
                std::int64_t(xy[3] - xy[1]) * std::int64_t(xy[4] - xy[0]);
            if (area <= 0) return -1;

            const std::uint32_t edges =
                ((xy[3] < xy[1] || (xy[3] == xy[1] && xy[2] > xy[0])) ? 8u : 0u) |
                ((xy[5] < xy[3] || (xy[5] == xy[3] && xy[4] > xy[2])) ? 16u : 0u) |
                ((xy[1] < xy[5] || (xy[1] == xy[5] && xy[0] > xy[4])) ? 32u : 0u);
            jobFlags = job.state[4];
            if ((jobFlags & 56u) != edges || (jobFlags & ~63u) != 0u) return -1;
            if constexpr (MODE != 0) {
                if ((jobFlags & 1u) == 0u) return -1;
            }
        } else {
            jobFlags = job.state[4];
        }
#else
        if (b0 < left || b1 < top || b2 > right || b3 > bottom ||
            b0 >= b2 || b1 >= b3) {
            return -1;
        }

        const std::int32_t* xy = job.xy.data();
        for (unsigned i = 0; i < 6; ++i) {
            if (static_cast<std::uint32_t>(xy[i]) + 1048576u > 2097152u) return -1;
        }

        const double* const attr = job.attributes.data();
        bool attrs_ok = true;
        for (unsigned v = 0; v < 3; ++v) {
            const double* const q = attr + v * 8u;
            const bool col =
                (q[0] >= 0.0) & (q[0] <= 255.0) &
                (q[1] >= 0.0) & (q[1] <= 255.0) &
                (q[2] >= 0.0) & (q[2] <= 255.0) &
                (q[3] >= 0.0) & (q[3] <= 255.0);
            const bool dep = (q[7] >= 0.0) & (q[7] <= 65535.0);
            bool uvq;
            if constexpr (MODE != 0) {
                uvq = (std::fabs(q[4]) <= 1000000.0) &
                      (std::fabs(q[5]) <= 1000000.0) &
                      is_finite_d(q[6]);
            } else {
                uvq = is_finite_d(q[4]) && is_finite_d(q[5]) &&
                      is_finite_d(q[6]);
            }
            attrs_ok &= col & dep & uvq;
        }
        if (!attrs_ok) return -1;

        const std::int64_t area =
            std::int64_t(xy[2] - xy[0]) * std::int64_t(xy[5] - xy[1]) -
            std::int64_t(xy[3] - xy[1]) * std::int64_t(xy[4] - xy[0]);
        if (area <= 0) return -1;

        const std::uint32_t edges =
            ((xy[3] < xy[1] || (xy[3] == xy[1] && xy[2] > xy[0])) ? 8u : 0u) |
            ((xy[5] < xy[3] || (xy[5] == xy[3] && xy[4] > xy[2])) ? 16u : 0u) |
            ((xy[1] < xy[5] || (xy[1] == xy[5] && xy[0] > xy[4])) ? 32u : 0u);
        const std::uint32_t jobFlags = job.state[4];
        if ((jobFlags & 56u) != edges || (jobFlags & ~63u) != 0u) return -1;
        if constexpr (MODE != 0) {
            if ((jobFlags & 1u) == 0u) return -1;
        }
#endif

        const bool flatColor = (jobFlags & 2u) != 0u;
        const bool flatDepth = (jobFlags & 4u) != 0u;
        const std::uint32_t flatWord = job.state[5];
        const double zConstant = flatDepth ? std::trunc(attr[7]) : 0.0;

        const std::int32_t lx = static_cast<std::int32_t>(b0) << 4;
        const std::int32_t ty = static_cast<std::int32_t>(b1) << 4;
        const std::int32_t rx = static_cast<std::int32_t>(b2) << 4;
        const std::int32_t by = static_cast<std::int32_t>(b3) << 4;
        const bool inside =
            xy[0] >= lx && xy[0] <= rx && xy[1] >= ty && xy[1] <= by &&
            xy[2] >= lx && xy[2] <= rx && xy[3] >= ty && xy[3] <= by &&
            xy[4] >= lx && xy[4] <= rx && xy[5] >= ty && xy[5] <= by;

        if (inside) {
            if (capacity - count < 3u) return -1;
            double qmax = 0.0;
            if constexpr (MODE == 2) {
                qmax = std::max(qmax, std::abs(attr[6]));
                qmax = std::max(qmax, std::abs(attr[14]));
                qmax = std::max(qmax, std::abs(attr[22]));
            }
            NativeGpuVertex* const out = dst + count;
            const float fr = flatColor ? static_cast<float>((flatWord >> 0u) & 255u) : 0.0f;
            const float fg = flatColor ? static_cast<float>((flatWord >> 8u) & 255u) : 0.0f;
            const float fb = flatColor ? static_cast<float>((flatWord >> 16u) & 255u) : 0.0f;
            const float fa = flatColor ? static_cast<float>((flatWord >> 24u) & 255u) : 0.0f;
            const float fz = flatDepth ? static_cast<float>(zConstant) : 0.0f;
            for (unsigned v = 0; v < 3; ++v) {
                NativeGpuVertex& o = out[v];
                o.x = static_cast<float>(xy[v * 2u]) * 0.25f;
                o.y = static_cast<float>(xy[v * 2u + 1u]) * 0.25f;
                const double* const q = attr + v * 8u;
                if constexpr (MODE == 0) {
                    o.u = 0.0f;
                    o.v = 0.0f;
                    o.w = 1.0f;
                } else if constexpr (MODE == 1) {
                    o.u = static_cast<float>(div_tex(q[4], twd, invTw));
                    o.v = static_cast<float>(div_tex(q[5], thd, invTh));
                    o.w = 1.0f;
                } else {
                    const double un = div_tex(q[4], twd, invTw);
                    const double vn = div_tex(q[5], thd, invTh);
                    const double aq = std::abs(q[6]);
                    // El vértice de mayor Q (todos, si Q es constante) tiene
                    // peso 1 exacto: x/x == 1, y multiplicar y dividir por 1
                    // no cambia ningún bit.
                    if (aq == qmax) {
                        o.u = static_cast<float>(un);
                        o.v = static_cast<float>(vn);
                        o.w = 1.0f;
                    } else {
                        std::int64_t pv = static_cast<std::int64_t>(
                            aq / qmax * 4096.0 + 0.5);
                        pv = std::clamp<std::int64_t>(pv, 1, 4096);
                        const double weight = static_cast<double>(pv) * (1.0 / 4096.0);
                        // 1..4096: scalar power-of-two test (avoids LLVM's
                        // NEON popcount lowering of (pv & (pv - 1)) == 0).
                        const int msb = 63 - std::countl_zero(static_cast<std::uint64_t>(pv));
                        const bool pow2 = pv == (std::int64_t(1) << msb);
                        o.u = static_cast<float>(
                            roundtrip_weight_exact(un, pow2) ? un : (un * weight) / weight);
                        o.v = static_cast<float>(
                            roundtrip_weight_exact(vn, pow2) ? vn : (vn * weight) / weight);
                        o.w = static_cast<float>(weight);
                    }
                }
                if (flatColor) {
                    o.r = fr; o.g = fg; o.b = fb; o.a = fa;
                } else {
                    o.r = static_cast<float>(q[0]);
                    o.g = static_cast<float>(q[1]);
                    o.b = static_cast<float>(q[2]);
                    o.a = static_cast<float>(q[3]);
                }
                o.z = flatDepth ? fz : static_cast<float>(q[7]);
            }
            count += 3u;
            continue;
        }

        // Ruta general con recorte Sutherland-Hodgman en doble precisión.
        std::array<InternalVertex, 3> tri{};
        std::array<double, 3> weight{}, up{}, vp{};
        if constexpr (MODE == 2) {
            double qmax = 0.0;
            for (unsigned v = 0; v < 3; ++v) {
                qmax = std::max(qmax, std::abs(attr[v * 8u + 6u]));
            }
            for (unsigned v = 0; v < 3; ++v) {
                std::int64_t pv = 4096;
                if (qmax > 0.0) {
                    pv = static_cast<std::int64_t>(
                        std::abs(attr[v * 8u + 6u]) / qmax * 4096.0 + 0.5);
                    pv = std::clamp<std::int64_t>(pv, 1, 4096);
                }
                weight[v] = static_cast<double>(pv) * (1.0 / 4096.0);
                const double un = div_tex(attr[v * 8u + 4u], twd, invTw);
                const double vn = div_tex(attr[v * 8u + 5u], thd, invTh);
                up[v] = un * weight[v];
                vp[v] = vn * weight[v];
            }
        } else if constexpr (MODE == 1) {
            for (unsigned v = 0; v < 3; ++v) {
                weight[v] = 1.0;
                up[v] = div_tex(attr[v * 8u + 4u], twd, invTw);
                vp[v] = div_tex(attr[v * 8u + 5u], thd, invTh);
            }
        } else {
            for (unsigned v = 0; v < 3; ++v) {
                weight[v] = 1.0;
                up[v] = vp[v] = 0.0;
            }
        }
        for (unsigned v = 0; v < 3; ++v) {
            InternalVertex& d = tri[v];
            d.x = static_cast<double>(xy[v * 2u]) / 16.0;
            d.y = static_cast<double>(xy[v * 2u + 1u]) / 16.0;
            if (flatColor) {
                d.r = static_cast<double>((flatWord >> 0u) & 255u);
                d.g = static_cast<double>((flatWord >> 8u) & 255u);
                d.b = static_cast<double>((flatWord >> 16u) & 255u);
                d.a = static_cast<double>((flatWord >> 24u) & 255u);
            } else {
                d.r = attr[v * 8u + 0u];
                d.g = attr[v * 8u + 1u];
                d.b = attr[v * 8u + 2u];
                d.a = attr[v * 8u + 3u];
            }
            d.z = flatDepth ? zConstant : attr[v * 8u + 7u];
            d.up = up[v];
            d.vp = vp[v];
            d.w = weight[v];
        }

        Polygon poly_a, poly_b;
        poly_a.n = 3;
        poly_a.v[0] = tri[0];
        poly_a.v[1] = tri[1];
        poly_a.v[2] = tri[2];
        Polygon* cur = &poly_a;
        Polygon* next = &poly_b;
        clip_plane(*cur, *next, 0, static_cast<double>(b0), true);
        std::swap(cur, next);
        if (cur->n) { clip_plane(*cur, *next, 0, static_cast<double>(b2), false); std::swap(cur, next); }
        if (cur->n) { clip_plane(*cur, *next, 1, static_cast<double>(b1), true); std::swap(cur, next); }
        if (cur->n) { clip_plane(*cur, *next, 1, static_cast<double>(b3), false); std::swap(cur, next); }
        if (cur->n < 3) continue;

        for (unsigned i = 1; i + 1u < cur->n; ++i) {
            const EmitResult r = emit_triangle(cur->v[0], cur->v[i], cur->v[i + 1u],
                                               MODE != 0, dst, count, capacity);
            if (!r.ok) return -1;
        }
    }
    return static_cast<std::ptrdiff_t>(count);
}

} // namespace fastgeo_detail

inline NativeGpuFallback adapt_state(const std::array<std::uint32_t, 32>& p,
                                     NativeGpuDrawState& out) {
    return fastgeo_detail::validate_state(p, out);
}

// Igual que append_vertices, sin repetir la validación de p. Precondición:
// adapt_state(p, s) devolvió None con estos mismos p y s.
inline std::ptrdiff_t append_validated_vertices(
    std::span<const kon::NativeGpuRasterTriangle> jobs,
    const std::array<std::uint32_t, 32>& p,
    const NativeGpuDrawState& s,
    NativeGpuVertex* dst,
    std::size_t capacity) {
    if (!s.tex) return fastgeo_detail::append_impl<0>(jobs, p, dst, capacity);
    if (s.persp) return fastgeo_detail::append_impl<2>(jobs, p, dst, capacity);
    return fastgeo_detail::append_impl<1>(jobs, p, dst, capacity);
}

#if defined(__ANDROID__) && defined(__aarch64__)
// Android ARM64 overload: jobs_prevalidated is set only by build_flat_jobs
// after proving every invariant checked by append_impl<2>.
inline std::ptrdiff_t append_validated_vertices(
    std::span<const kon::NativeGpuRasterTriangle> jobs,
    const std::array<std::uint32_t, 32>& p,
    const NativeGpuDrawState& s,
    NativeGpuVertex* dst,
    std::size_t capacity,
    bool jobs_prevalidated) {
    if (!s.tex) return fastgeo_detail::append_impl<0>(jobs, p, dst, capacity);
    if (s.persp) {
        if (jobs_prevalidated) return fastgeo_detail::append_impl<2, true>(jobs, p, dst, capacity);
        return fastgeo_detail::append_impl<2>(jobs, p, dst, capacity);
    }
    return fastgeo_detail::append_impl<1>(jobs, p, dst, capacity);
}
#endif

// Escribe directamente en dst (solo escritura secuencial, nunca lee dst).
// Devuelve el número de vértices escritos, o -1 si el estado/algún job no es
// adaptable o si la salida no cabe en capacity.
inline std::ptrdiff_t append_vertices(
    std::span<const kon::NativeGpuRasterTriangle> jobs,
    const std::array<std::uint32_t, 32>& p,
    const NativeGpuDrawState& s,
    NativeGpuVertex* dst,
    std::size_t capacity) {
    NativeGpuDrawState checked;
    if (fastgeo_detail::validate_state(p, checked) != NativeGpuFallback::None) {
        return -1;
    }
    // s es el resultado de adapt_state(p, s); checked coincide con él.
    (void)s;
    return append_validated_vertices(jobs, p, checked, dst, capacity);
}

} // namespace kon

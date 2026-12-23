#pragma once
#include "native_present_filter.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>
#include <stdexcept>
namespace kon {
// Prevalidated, projected geometry. Each pixel processes its tile's triangles
// in original order; CPU geometry does not modify the guest framebuffer.
struct NativeGpuRasterTriangle {
    std::array<std::int32_t,6> xy{};
    std::array<double,24> attributes{}; // RGBA,U,V,Q,Z for each vertex
    std::array<std::uint32_t,8> state{}; // bounds, flags, flat RGBA, reserved
};
static_assert(sizeof(NativeGpuRasterTriangle)==248);
struct NativeGpuRasterStats {std::uint64_t covered=0,alpha=0,depth=0,drawn=0;bool deferred=false;};
struct NativeGpuRasterBatch {
    std::vector<std::uint32_t> colors,depths;
    // Or views of the backend's own memory, valid until its next submission
    // (no per-batch copy of the destination buffers).
    std::span<const std::uint32_t> color_words,depth_words;
    std::span<const std::uint32_t> color_span()const{return colors.empty()?color_words:std::span<const std::uint32_t>(colors);}
    std::span<const std::uint32_t> depth_span()const{return depths.empty()?depth_words:std::span<const std::uint32_t>(depths);}
    std::array<std::uint32_t,32> parameters{};
    NativeGpuRasterStats stats{};
    std::uint64_t draws=0;
    // Lazy resolve.comp metadata: when words_pending is true, VRAM has not been
    // updated yet and color_words/depth_words are empty until materialize_vram().
    bool words_pending=false;
    bool depth_discarded=false;
    bool has_dirty_rect=false;
    std::array<unsigned,4> dirty_rect{}; // left, top, right, bottom
    std::size_t pending_color_bytes=0,pending_depth_bytes=0;
};
// Optional hint for the next raster() call only: describes a uniform
// full-screen clear so hardware backends can use VK_ATTACHMENT_LOAD_OP_CLEAR
// without changing the 32-word shader parameter packet.
struct NativeGpuClearHint {
    bool full_color=false,full_depth=false;
    std::uint32_t color_word=0; // packed framebuffer color (RGB565)
    std::uint32_t color_rgba=0; // raw 8888 vertex color
    std::uint16_t depth_word=0; // D16 depth value
    unsigned width=0,height=0;
};
struct NativeGpuBatchOptions {
    bool allow_lazy_resolve=false;
    bool allow_depth_dont_care=false;
    bool disable_load_op_clear=false;
};
struct NativeGpuBatchFull:std::runtime_error {NativeGpuBatchFull():std::runtime_error("GPU batch needs ordered capacity flush"){} };
// Internal resolution: a displayed framebuffer redrawn at `scale` times its
// size. `pixels` holds one opaque BGRA word per sample (row stride
// stride*scale) for `rows` original rows; `snapshot` is the original buffer
// as its last batch left it (stride words per row): wherever the guest's
// buffer no longer matches it, something else wrote there and the original
// pixels must be shown instead.
struct NativeHiresView {
    const std::uint32_t* pixels=nullptr;std::span<const std::uint32_t> snapshot;
    unsigned scale=1,stride=0,width=0,rows=0;
    // Held while `pixels` is read; the backend does not overwrite the plane meanwhile.
    std::atomic<int>* readers=nullptr;
    // True when samples are already RGBA in memory (Android window order).
    bool rgba=false;
    // Direct presentation: the frame as a GPU image. `pixels` is null while
    // only the image was made; read_samples() (same thread as hires_view, at
    // once) then returns them, converting the image if needed, and makes the
    // following frames come with samples too. Null: they cannot be had.
    NativePresentImage present_image{};
    std::function<const std::uint32_t*()> read_samples{};
    explicit operator bool()const{return pixels!=nullptr || present_image;}
};
class NativeGpuRaster {
public:
    virtual ~NativeGpuRaster()=default;
    virtual void begin_batch(){}
    virtual NativeGpuRasterBatch end_batch(){return {};}
    // Asynchronous form of end_batch: submit without waiting, then collect the
    // completed result before any further use of this backend.
    virtual void submit_batch(){submitted_=end_batch();}
    // GPU upload/shade/readback ns, dispatches, barriers (diagnostic only).
    virtual std::array<std::uint64_t,6> profile()const{return {};}
    // Whether collect_batch would return without waiting for the GPU.
    virtual bool batch_ready(){return true;}
    virtual NativeGpuRasterBatch collect_batch(){auto result=std::move(submitted_);submitted_={};return result;}
    // Optional, for the next raster() call only: its jobs already validated
    // and encoded (kFixedJobWords each) by the caller's worker threads.
    virtual void set_encoded_jobs(std::span<const std::uint32_t>){}
    // False while draws go to the hardware rasterizer, which does not read
    // that form (called from the worker threads).
    virtual bool wants_encoded_jobs()const{return true;}
    // Internal resolution (1 = original only). Batches drawing to a buffer
    // recently passed to note_display_address are also shaded at `scale`.
    virtual bool set_internal_scale(unsigned){return false;}
    virtual unsigned internal_scale()const{return 1;}
    // Optional, for the next raster() call only: an enlarged copy of its
    // texture (`scale` times each side, see native_upscale.hpp) that its
    // samples at internal resolution use instead; `token` identifies it.
    virtual void set_hires_texture(std::span<const std::uint32_t>,unsigned,std::uint32_t){}
    virtual void note_display_address(std::uint32_t){}
    // Optional: prepare the open batch's submission before waiting for the batch in flight.
    virtual void prepare_batch(){}
    // Any thread: whether the window can show NativeHiresView::present_image.
    // Off by default, and again when the presenter that could goes away.
    virtual void set_direct_present(bool){}
    // Optional optimization hooks (for the next clear raster() call / batch).
    // Backends register callbacks without changing derived class headers.
    virtual void set_clear_hint(const NativeGpuClearHint& hint){clear_hint_=hint;}
    virtual void set_batch_options(const NativeGpuBatchOptions& options){batch_options_=options;}
    virtual NativeGpuRasterBatch materialize_vram(){return materialize_fn_?materialize_fn_(ops_ctx_):NativeGpuRasterBatch{};}
    virtual bool has_pending_vram()const{return has_pending_fn_ && has_pending_fn_(ops_ctx_);}
    virtual void notify_depth_needed(){if(depth_needed_fn_)depth_needed_fn_(ops_ctx_);}
    // After the batches drawing `address` were collected (same thread).
    virtual NativeHiresView hires_view(std::uint32_t,unsigned){return {};}
    virtual NativeGpuRasterStats raster(std::span<std::uint32_t> colors,
        std::span<std::uint32_t> depths,std::span<const std::uint32_t> texture,
        std::span<const NativeGpuRasterTriangle> triangles,
        const std::array<std::uint32_t,32>& parameters)=0;
#if defined(__ANDROID__) && defined(__aarch64__)
    // Optional overload preserving the interface above. `jobs_owner`, when
    // present, is the caller's mutable vector backing `triangles`: a backend
    // may swap it into a recycled batch slot instead of copying the jobs.
    // The span stays valid until raster() returns (and until the batch ends
    // if moved); the caller must not reuse its contents after a move.
    // `jobs_prevalidated` is true only when the caller proved every job meets
    // the backend's construction invariants (see build_flat_jobs).
    virtual NativeGpuRasterStats raster(std::span<std::uint32_t> colors,
        std::span<std::uint32_t> depths,std::span<const std::uint32_t> texture,
        std::span<const NativeGpuRasterTriangle> triangles,
        const std::array<std::uint32_t,32>& parameters,
        std::vector<NativeGpuRasterTriangle>* jobs_owner,
        bool jobs_prevalidated=false){
        (void)jobs_owner;(void)jobs_prevalidated;
        return raster(colors,depths,texture,triangles,parameters);
    }
#endif
protected:
    NativeGpuClearHint take_clear_hint(){auto h=clear_hint_;clear_hint_={};return h;}
    const NativeGpuBatchOptions& batch_options()const{return batch_options_;}
    void set_opt_hooks(void* ctx,NativeGpuRasterBatch(*materialize)(void*),bool(*has_pending)(void*),void(*depth_needed)(void*)){
        ops_ctx_=ctx;materialize_fn_=materialize;has_pending_fn_=has_pending;depth_needed_fn_=depth_needed;
    }
private:
    NativeGpuRasterBatch submitted_;
    NativeGpuClearHint clear_hint_{};
    NativeGpuBatchOptions batch_options_{};
    void* ops_ctx_=nullptr;
    NativeGpuRasterBatch(*materialize_fn_)(void*)=nullptr;
    bool(*has_pending_fn_)(void*)=nullptr;
    void(*depth_needed_fn_)(void*)=nullptr;
};
}

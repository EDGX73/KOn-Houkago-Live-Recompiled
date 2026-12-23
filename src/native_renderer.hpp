#pragma once
#include "ge_queue.hpp"
#include "native_texture.hpp"
#include "native_upscale.hpp"
#include "native_geometry.hpp"
#include "native_blend.hpp"
#include "native_raster_pool.hpp"
#include "native_gpu_clear.hpp"
#include "native_gpu_triangles.hpp"
#include "native_gpu_raster.hpp"
#include "native_frame_stream.hpp"
#include "native_vram_ownership.hpp"
#include <iostream>
#include <deque>
#include <functional>
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdint>
#include <stdexcept>
#include <optional>
#include "native_fixed_raster.hpp"
#include "native_wait.hpp"
#include "platform/scheduling.hpp"
#include <chrono>
#include <memory>
#ifdef __ANDROID__
#include <pthread.h>
#endif
#if defined(__SSE2__)
#include <emmintrin.h>
#endif
namespace kon {
// Initial native drawing backend. Only exact supported operations are accepted;
// other primitive/state combinations remain explicit incomplete-port stops.
class NativeRenderer {
public:
    // Geometry of one flat-triangle draw: vertex fetch, transform, clipping,
    // projection and the GPU jobs. A pure function of the draw's state and
    // guest memory, so queued draws are built in parallel (process_pending).
    struct FlatGeometry {
        bool ok=false,bounded_through_uv=true,jobs_ready=false,record_projected=false;unsigned vertex_stride=0;
#if defined(__ANDROID__) && defined(__aarch64__)
        bool jobs_prevalidated=false; // build_flat_jobs proved every append_impl<2> invariant
#endif
        std::vector<std::array<GeometryVertex,3>> triangles;std::vector<NativeGpuRasterTriangle> jobs;
        std::uint64_t projections=0,nonfinite=0;int x0=0,y0=0,x1=0,y1=0;std::exception_ptr error;
        std::vector<GeometryVertex> vertices;std::vector<unsigned char> projected; // reused scratch
        std::vector<std::uint16_t> projected_stamp;std::uint16_t projected_epoch=0; // 11-bit epoch (bits 5..15) + 5-bit clip/proj flags (bits 0..4)
        std::vector<std::uint32_t> encoded; // jobs in GPU packet form
        // Triangles as vertex indices; `color` is the vertex that colors a
        // flat-shaded one. Expanded to `triangles` only for the CPU path.
        static constexpr unsigned kOwnColors=~0u;
        struct Indexed {unsigned a,b,c,color;};
        std::vector<Indexed> indexed;
        void expand(){
            triangles.reserve(indexed.size());
            for(const auto& t:indexed){
                triangles.push_back({vertices[t.a],vertices[t.b],vertices[t.c]});
                if(t.color!=kOwnColors)for(auto& v:triangles.back())v.color=vertices[t.color].color;
            }
            indexed.clear();
        }
        std::size_t capacity_bytes()const{
            return triangles.capacity()*sizeof(triangles[0])+jobs.capacity()*sizeof(jobs[0])+
                   vertices.capacity()*sizeof(vertices[0])+projected.capacity()+projected_stamp.capacity()*sizeof(std::uint16_t)+encoded.capacity()*sizeof(encoded[0])+indexed.capacity()*sizeof(indexed[0]);
        }
        void reset(){ok=jobs_ready=false;bounded_through_uv=true;vertex_stride=0;triangles.clear();jobs.clear();encoded.clear();indexed.clear();projections=nonfinite=0;x0=y0=x1=y1=0;error=nullptr;
#if defined(__ANDROID__) && defined(__aarch64__)
            jobs_prevalidated=false;
#endif
        }
    };
    explicit NativeRenderer(psprecomp::GuestMemory& memory,unsigned lanes=4,bool texture_cache=true,bool projection_cache=true,bool persistent_texture_cache=false,bool prepared_raster=false,bool direct_vertex_reads=true,bool fast_blend=true,unsigned parallel_threshold=8192,bool balanced_rows=true):memory_(memory),raster_pool_(lanes),texture_cache_enabled_(texture_cache),projection_cache_enabled_(projection_cache),persistent_texture_cache_enabled_(persistent_texture_cache),prepared_raster_enabled_(prepared_raster),direct_vertex_reads_enabled_(direct_vertex_reads),fast_blend_enabled_(fast_blend),parallel_threshold_(parallel_threshold),balanced_rows_(balanced_rows){}
    void set_gpu_clear(NativeGpuClear* backend){gpu_clear_=backend;}
    // The backend records into its other staging slot while a submitted batch
    // is still in flight, so the next batch opens without waiting.
    static bool env_enabled(const char* name){const char* v=std::getenv(name);return v && *v && std::strcmp(v,"0")!=0;}
    static bool no_load_op_clear(){static const bool v=env_enabled("KON_NO_LOAD_OP_CLEAR");return v;}
    static bool always_resolve(){static const bool v=env_enabled("KON_ALWAYS_RESOLVE");return v;}
    static bool exact_displayed_mode(){static const bool v=std::getenv("KON_EXACT_DISPLAYED")!=nullptr;return v;}
    void update_gpu_batch_options(){
        if(!gpu_raster_)return;
        const bool exact=exact_displayed_mode() || frame_stream_!=nullptr || native_write_watch_enabled();
        NativeGpuBatchOptions opts;
        opts.disable_load_op_clear=exact || no_load_op_clear();
        opts.allow_lazy_resolve=!exact && !always_resolve();
        // A full clear at the start of this batch says nothing about the next
        // guest read. Keep depth in the attachment until it is superseded.
        opts.allow_depth_dont_care=false;
        gpu_raster_->set_batch_options(opts);
    }
    void begin_gpu_batch_now(){if(gpu_raster_ && !gpu_batch_open_){gpu_batch_open_=true;gpu_batch_has_draws_=false;gpu_batch_only_clears_=false;gpu_batch_colors_bytes_=gpu_batch_depth_bytes_=0;gpu_batch_zrect_=kEmptyRect;update_gpu_batch_options();gpu_raster_->begin_batch();}}
    void begin_gpu_batch(){if(async_main()){push({~std::uint64_t{0},[this]{begin_gpu_batch_now();},false});return;}begin_gpu_batch_now();}
    // Synchronous end: publish everything and close the batch, even if empty.
    void end_gpu_batch(){
        if(async_main())drain();
        process_pending();submit_gpu_batch(true);collect_gpu_batch();
        if(gpu_batch_open_){gpu_batch_open_=false;gpu_batch_only_clears_=false;NativeVramInternalScope ownership;gpu_raster_->end_batch();}
        materialize_pending_words();
    }
    // Submit the open batch without waiting. Its destination stays owned by
    // the GPU (pending_vram_access) until collect_gpu_batch publishes it.
    // Diagnostic (KON_RENDER_TIMELINE=<start ms>): render-thread events of 3000
    // batches with host microseconds and each batch's GPU time.
    void timeline(char kind,std::uint64_t value=0){
        static const char* env=std::getenv("KON_RENDER_TIMELINE");if(!env)return;
        static const auto origin=std::chrono::steady_clock::now();static const std::uint64_t start=std::strtoull(env,nullptr,10)*1000u;
        static std::mutex mutex;std::lock_guard lock(mutex);static std::vector<std::array<std::uint64_t,3>> events;static bool written=false;if(written)return;
        const auto now=std::uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-origin).count());if(now<start)return;
        events.push_back({now,std::uint64_t(kind),value});
        if(events.size()>=6000){written=true;for(const auto& e:events)std::cout<<"tl "<<e[0]+std::uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(origin.time_since_epoch()).count())<<' '<<char(e[1])<<' '<<e[2]<<'\n';}
    }
    void submit_gpu_batch(bool force=false){
        // An open batch without draws has nothing to submit: keep it open and
        // leave any in-flight batch running instead of waiting for it.
        // A clear-only batch also stays open unless forced so the scene list
        // that follows merges into a single render pass with LOAD_OP_CLEAR.
        if(async_main()){push({~std::uint64_t{0},[this,force]{submit_gpu_batch(force);},false});return;}
        process_pending();
        if(!gpu_batch_open_ || !gpu_batch_has_draws_ || (!force && gpu_batch_only_clears_))return;
        if(gpu_inflight_){NativeVramInternalScope ownership;gpu_raster_->prepare_batch();} // overlaps the batch in flight
        collect_gpu_batch();gpu_batch_open_=false;gpu_batch_only_clears_=false;
        timeline('s');{NativeVramInternalScope ownership;gpu_raster_->submit_batch();}timeline('S');
        if(gpu_batch_has_draws_){gpu_inflight_=true;gpu_inflight_identity_=gpu_batch_identity_;gpu_inflight_colors_bytes_=gpu_batch_colors_bytes_;gpu_inflight_depth_bytes_=gpu_batch_depth_bytes_;gpu_inflight_zrect_=gpu_batch_zrect_;gpu_inflight_depth_superseded_=false;
#ifdef __ANDROID__
            batch_submit_us_.store(steady_us(),std::memory_order_relaxed);
#endif
        }
    }
    void collect_gpu_batch(){
        if(async_main())drain();
        collect_gpu_batch_now();
    }
    void collect_gpu_batch_now(){
        if(gpu_inflight_){gpu_inflight_=false;
            NativeVramInternalScope ownership;const auto start=std::chrono::steady_clock::now();timeline('c');const auto before=gpu_raster_->profile();const auto result=gpu_raster_->collect_batch();
            {const auto after=gpu_raster_->profile();timeline('C',(after[0]+after[1]+after[2]-before[0]-before[1]-before[2])/1000u);}
            gpu_collect_wait_us+=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
            if(result.draws){
                const auto& p=result.parameters;const auto bytes=p[9]==3?4u:2u;
                if(result.words_pending){
                    note_pending_vram(p[28],result.pending_color_bytes,p[7],false);
                    if(!result.depth_discarded && !gpu_inflight_depth_superseded_ && result.pending_depth_bytes)note_pending_vram(p[29],result.pending_depth_bytes,p[8]?p[8]:p[7],true);
                    else clear_pending_vram_for(p[29],true);
                }else{
                    const auto color_words=result.color_span(),depth_words=result.depth_span();
                    NativeMemoryView colors(memory_,p[28],color_words.size()*bytes,true),depths(memory_,p[29],depth_words.size()*2u,true);
                    colors.write_words(color_words,bytes);
                    clear_pending_vram_for(p[28],false);
                    // A later full depth clear already replaced every depth word this batch changed.
                    if(!gpu_inflight_depth_superseded_){depths.write_words(depth_words,2);if(!depth_words.empty())clear_pending_vram_for(p[29],true);}
                }
                draw_covered_pixels+=result.stats.covered;alpha_rejected_pixels+=result.stats.alpha;depth_rejected_pixels+=result.stats.depth;draw_pixels+=result.stats.drawn;
                gpu_raster_primitives+=result.draws;gpu_raster_pixels+=result.stats.drawn;
            }
        }
        run_pending_show(); // the buffer it waited for is complete in VRAM now
    }
    // `queued`: also draws produced but not recorded yet. The render thread
    // passes false for its own commands: such draws come after them.
    // `include_lazy`: include resolved-only-in-GPU-image planes (present_when_ready
    // passes false so showing a direct image never forces resolve.comp).
    bool pending_vram_access(std::uint32_t address,std::size_t length,bool queued=true,bool include_lazy=true)const{
        if(!length)return false;
        // With work still queued for the render thread the access waits for it.
        if(async_main() && !render_idle())return true;
        // Queued draws own their color and depth buffers until recorded (their
        // vertices and textures are never in VRAM: such draws are not queued).
        if(queued)for(std::uint64_t n=recorded_.load(),end=produced_.load();n<end;++n){const auto& r=slot(n).state.registers;
            const unsigned bytes=(r[0xD2]&3u)==3?4u:2u,stride=r[0x9D]&0x7FCu,zstride=r[0x9F]&0x7FCu,rows=((r[0xD5]>>10u)&1023u)+1u;
            if(vram_overlap(address,length,0x04000000u|(r[0x9C]&0x1FFFF0u),std::size_t(std::max(stride,512u))*rows*bytes))return true;
            if((r[0x23]&1u) && vram_overlap(address,length,0x04000000u|(r[0x9E]&0x1FFFF0u),std::size_t(std::max(zstride,512u))*rows*2u)){if(include_lazy)lazy_depth_access_seen_.store(true,std::memory_order_relaxed);return true;}
        }
        const auto offset=std::size_t(address&(psprecomp::GuestMemory::kVramSize-1));
        const auto overlaps=[&](unsigned base,std::size_t size){const auto first=std::size_t(base&(psprecomp::GuestMemory::kVramSize-1));return size && offset<first+size && first<offset+length;};
        const bool open=gpu_batch_open_ && gpu_batch_has_draws_;
        const bool lazy=include_lazy && pending_vram_count_!=0;
        if(!open && !gpu_inflight_ && !lazy)return false;
        if(length>psprecomp::GuestMemory::kVramSize-offset)return true;
        if(include_lazy && pending_vram_overlaps(address,length)){
            if(pending_vram_overlaps_depth(address,length))lazy_depth_access_seen_.store(true,std::memory_order_relaxed);
            return true;
        }
        const bool hit_depth=(open && overlaps(gpu_batch_identity_[4],gpu_batch_depth_bytes_)) || (gpu_inflight_ && !gpu_inflight_depth_superseded_ && overlaps(gpu_inflight_identity_[4],gpu_inflight_depth_bytes_));
        if(include_lazy && hit_depth)lazy_depth_access_seen_.store(true,std::memory_order_relaxed);
        return (open && overlaps(gpu_batch_identity_[3],gpu_batch_colors_bytes_)) ||
            (gpu_inflight_ && overlaps(gpu_inflight_identity_[3],gpu_inflight_colors_bytes_)) || hit_depth;
    }
    std::uint64_t gpu_collect_wait_us=0,vram_texture_flushes=0;
    // Called before GE work whenever original code may have run since the
    // previous call; main-RAM textures are then revalidated once per epoch.
    void begin_guest_epoch(){process_pending();std::lock_guard lock(texture_mutex_);++texture_epoch_;decoded_texture_cache_.set_epoch(texture_epoch_);gpu_decoded_texture_cache_.set_epoch(texture_epoch_);}
    std::array<std::uint64_t,6> gpu_profile()const{return gpu_raster_?gpu_raster_->profile():std::array<std::uint64_t,6>{};}
    void flush_gpu_batch(unsigned reason=0){if(async_main())drain();process_pending();if(gpu_batch_open_){if(gpu_batch_has_draws_)++flush_reasons[std::min(reason,4u)];end_gpu_batch();begin_gpu_batch_now();}}
    std::array<std::uint64_t,5> flush_reasons{}; // external, clear/VRAM source, unsafe, identity, capacity
    void set_frame_stream(NativeFrameStream* stream){drain();process_pending();frame_stream_=stream;if(stream)materialize_pending_words();update_gpu_batch_options();}
    void set_gpu_raster(NativeGpuRaster* backend){gpu_raster_=backend;}
    std::uint64_t gpu_raster_primitives=0,gpu_raster_pixels=0,gpu_resident_words_reused=0;
    void set_gpu_triangles(NativeGpuTriangles* backend){gpu_triangles_=backend;}
    std::uint64_t gpu_triangle_primitives=0,gpu_triangle_pixels=0;
    std::uint64_t gpu_clear_primitives=0,gpu_clear_pixels=0;
    std::uint64_t clear_primitives=0,clear_pixels=0;
    std::uint64_t texture_cache_preparations=0,texture_cache_hits=0,vertex_projection_evaluations=0;
    std::uint64_t draw_primitives=0,draw_pixels=0;
    std::uint64_t draw_covered_pixels=0,alpha_rejected_pixels=0,depth_rejected_pixels=0;
    std::uint64_t nonfinite_triangles=0;
    // Draws that waited for the in-flight batch: other path/VRAM source, color,
    // depth, clear color, partial clear depth; and full depth clears superseding it.
    mutable std::array<std::uint64_t,6> overlap_waits{};
    ~NativeRenderer(){try{drain();}catch(...){}stop_render_thread();stop_builders();}
private:
    // Keep tiny UI strips local. A rare large mesh must not grow all 2048
    // slots permanently as the ring turns. Larger storage follows the draw
    // until recording is finished, then returns to a bounded size class.
    struct DrawStorage {
        FlatGeometry geo;
        std::vector<std::uint8_t> vertices; // asynchronous snapshot of guest bytes
        std::size_t capacity_bytes()const{return geo.capacity_bytes()+vertices.capacity();}
    };
    class DrawStoragePool {
        // Eight size classes: at most 2 MiB each, 16 MiB total retained by the pool.
        static constexpr std::size_t kBytesPerClass=2u*1024u*1024u;
        struct Bucket {
            std::array<std::unique_ptr<DrawStorage>,128> free;
            std::size_t count=0,bytes=0;
        };
        std::array<Bucket,8> buckets_;
        std::mutex mutex_;
        // 9..16, 17..32, ..., 513..1024, 1025 and up.
        Bucket& bucket(unsigned count){return buckets_[std::min(7u,std::bit_width(count-1u)-4u)];}
    public:
        std::unique_ptr<DrawStorage> take(unsigned count){
            if(count<=8)return {};
            {
                std::lock_guard lock(mutex_);
                auto& b=bucket(count);
                if(b.count){
                    auto storage=std::move(b.free[--b.count]);
                    b.bytes-=storage->capacity_bytes();
                    return storage;
                }
            }
            return std::make_unique<DrawStorage>();
        }
        void recycle(unsigned count,std::unique_ptr<DrawStorage> storage){
            if(!storage)return;
            const auto bytes=storage->capacity_bytes();
            {
                std::lock_guard lock(mutex_);
                auto& b=bucket(count);
                if(b.count<b.free.size() && bytes<=kBytesPerClass-b.bytes){
                    b.bytes+=bytes;
                    b.free[b.count++]=std::move(storage);
                }
            }
        }
        void recycle_batch(std::pair<unsigned,std::unique_ptr<DrawStorage>>* items,std::size_t count){
            if(!count)return;
            {
                std::lock_guard lock(mutex_);
                for(std::size_t i=0;i<count;++i){
                    auto& [draw_count,storage]=items[i];
                    if(!storage)continue;
                    const auto bytes=storage->capacity_bytes();
                    auto& b=bucket(draw_count);
                    if(b.count<b.free.size() && bytes<=kBytesPerClass-b.bytes){
                        b.bytes+=bytes;
                        b.free[b.count++]=std::move(storage);
                    }
                }
            }
            // Destroy unpooled overflow storages outside mutex_.
            for(std::size_t i=0;i<count;++i)items[i].second.reset();
        }
        std::size_t retained_bytes()const{
            std::size_t bytes=0;
            for(const auto& b:buckets_)bytes+=b.bytes;
            return bytes;
        }
    } draw_storage_;
    // Draw queue: a ring of fixed slots (never reallocated while builders read
    // them). produced_ counts queued slots and claimed_ the slots a builder took
    // (both guarded by queue_mutex_); recorded_ counts slots recorded, in order.
    struct PendingDraw {
        GeState state;unsigned kind=0,count=0;std::atomic<bool> done{false};
        std::atomic<unsigned> sleepers{0}; // skip notify syscall when no waiter is parked
        DrawStorage local;
        std::unique_ptr<DrawStorage> large;
        DrawStorage& storage(){return large?*large:local;}
        // Asynchronous mode: texture decoded and pinned when the draw was queued.
        bool texture_ready=false;std::span<const std::uint32_t> texels;std::uint32_t token=0;
        TextureMods::PackKey pack_key{};
    };
    static constexpr std::uint64_t kQueueSlots=2048;
    std::vector<PendingDraw> pending_=std::vector<PendingDraw>(kQueueSlots);
    // produced_ and claimed_ change only under queue_mutex_; they are atomic so
    // that help_build can see an empty queue without taking the lock.
    std::atomic<std::uint64_t> produced_{0},claimed_{0},recorded_{0};
    std::mutex queue_mutex_;std::condition_variable queue_work_,queue_space_;bool builders_stop_=false;
    // Threads actually blocked: signals are skipped (no system call) otherwise.
    unsigned builders_waiting_=0;std::atomic<bool> producer_waiting_{false};
    unsigned builders_woken_=0; // notified waiters not yet returned from the wait
    std::mutex done_mutex_;std::condition_variable done_ready_; // parks wait_done
    // Waking a thread per draw costs more than building most draws: another
    // builder is woken only when the backlog exceeds what the active ones take.
    // This is a throughput hint, never needed for progress: whoever records a
    // draw builds it itself if no builder claimed it (wait_done). `spare` draws
    // are left to the render thread before the first builder is woken; a large
    // mesh always counts as worth a wake-up. Call with queue_mutex_ held.
    static constexpr unsigned kLargeDraw=64; // vertices: several microseconds of work
    bool wake_builder(unsigned count){
        const unsigned active=unsigned(builders_.size())-builders_waiting_+builders_woken_;
        const unsigned spare=async_ && count<kLargeDraw?2u:0u;
        if(builders_waiting_<=builders_woken_ || produced_.load()-claimed_.load()<=2u*active+spare)return false;
        ++builders_woken_;return true;
    }
    std::vector<std::thread> builders_;
    bool processing_pending_=false,draw_queue_=false;
    FlatGeometry sync_geometry_;
    PendingDraw* recording_slot_=nullptr; // queued draw being recorded (its prepared texture)
    // gpu_decoded_texture_cache_: the game thread prepares and pins textures,
    // the render thread unpins them after recording.
    std::mutex texture_mutex_;
    PendingDraw& slot(std::uint64_t n){return pending_[n%kQueueSlots];}
    const PendingDraw& slot(std::uint64_t n)const{return pending_[n%kQueueSlots];}
    void build_slot(PendingDraw& p){
        auto& data=p.storage();
        try{build_flat_geometry(p.state,p.kind,p.count,true,data.geo,data.vertices.empty()?nullptr:&data.vertices);}
        catch(...){data.geo.error=std::current_exception();}
        // seq_cst store paired with the sleeper registration below: either the
        // waiter sees done or this load sees its sleeper count. In that case
        // passing through done_mutex_ means the waiter is already blocked (or
        // has not tested done yet), so the signal cannot be lost.
        p.done.store(true,std::memory_order_seq_cst);
        if(p.sleepers.load(std::memory_order_seq_cst)){{std::lock_guard lock(done_mutex_);}done_ready_.notify_all();}
    }
    bool help_build(){
        // Both counters only grow, and the caller already sees its own draw in
        // produced_: an unclaimed draw it waits for never looks claimed here.
        if(claimed_.load()>=produced_.load())return false;
        std::unique_lock lock(queue_mutex_);if(claimed_>=produced_)return false;
        auto& p=slot(claimed_++);lock.unlock();build_slot(p);return true;
    }
    static void cpu_relax(){
#if defined(__SSE2__)
        _mm_pause();
#elif defined(__aarch64__)
        __asm__ __volatile__("yield");
#endif
    }
    // Builds other draws while there are any. With none left another thread is
    // finishing this one: a short spin covers small draws, then this thread
    // really blocks. Not std::atomic::wait: libc++ has no address wait on
    // Windows and falls back to polling with sleeps of a millisecond or more.
    void wait_done(PendingDraw& p){
        for(unsigned spins=0;;){
            if(p.done.load(std::memory_order_acquire))return;
            if(help_build())continue;
            if(spins<16){
                if(++spins<=8)for(unsigned n=0;n<32;++n)cpu_relax();else std::this_thread::yield();
                continue;
            }
            std::unique_lock lock(done_mutex_);
            p.sleepers.fetch_add(1,std::memory_order_seq_cst);
            done_ready_.wait(lock,[&]{return p.done.load(std::memory_order_seq_cst);});
            p.sleepers.fetch_sub(1,std::memory_order_seq_cst);
            return;
        }
    }
    void start_builders(){
        if(!builders_.empty())return;
        const unsigned count=platform::frame_helpers();
        for(unsigned n=0;n<count;++n)builders_.emplace_back([this]{
#ifdef __ANDROID__
            pthread_setname_np(pthread_self(),"kon-build");
#endif
            const platform::FrameThreadScope scheduling(platform::FrameThread::Worker);
            for(;;){
                std::unique_lock lock(queue_mutex_);
                while(!builders_stop_ && claimed_>=produced_){ // counted per wake-up: another thread may have taken the draw
                    ++builders_waiting_;queue_work_.wait(lock);--builders_waiting_;
                    if(builders_woken_)--builders_woken_;
                }
                if(builders_stop_)return;
                auto& p=slot(claimed_++);lock.unlock();build_slot(p);
            }
        });
    }
    void stop_builders(){{std::lock_guard lock(queue_mutex_);builders_stop_=true;}queue_work_.notify_all();for(auto& b:builders_)b.join();builders_.clear();}
    // Pins released by the render thread, handed back in groups: one lock per
    // draw contended with the game thread preparing the next draw's texture.
    // Holding a pin for longer only delays an eviction. Render thread only.
    std::array<std::uint32_t,64> released_pins_{};unsigned released_pin_count_=0;
    // Small batches keep the pool supplied without letting main's take() run
    // dry while the render thread accumulates released storages.
    std::array<std::pair<unsigned,std::unique_ptr<DrawStorage>>,4> released_storages_{};unsigned released_storage_count_=0;
    void flush_released_pins(){
        if(!released_pin_count_)return;
        std::lock_guard lock(texture_mutex_);
        for(unsigned n=0;n<released_pin_count_;++n)gpu_decoded_texture_cache_.unpin(released_pins_[n]);
        released_pin_count_=0;
    }
    void flush_released_storages(){
        if(!released_storage_count_)return;
        draw_storage_.recycle_batch(released_storages_.data(),released_storage_count_);
        released_storage_count_=0;
    }
    void release_slot(PendingDraw& p){
        if(p.texture_ready){
            p.texture_ready=false;
            if(on_render_thread()){released_pins_[released_pin_count_++]=p.token;if(released_pin_count_==released_pins_.size())flush_released_pins();}
            else {std::lock_guard lock(texture_mutex_);gpu_decoded_texture_cache_.unpin(p.token);}
        }
        if(p.large){
            if(on_render_thread()){
                released_storages_[released_storage_count_++]={p.count,std::move(p.large)};
                if(released_storage_count_==released_storages_.size())flush_released_storages();
            }else draw_storage_.recycle(p.count,std::move(p.large));
        }
        p.done.store(false,std::memory_order_relaxed);
        recorded_.fetch_add(1); // sequentially consistent with producer_waiting_ (no lost wake-up)
        if(producer_waiting_.load()){std::lock_guard lock(queue_mutex_);queue_space_.notify_all();}
    }
    void record_slot(std::uint64_t n){
        auto& p=slot(n);
        wait_done(p);
        struct Release {NativeRenderer& r;PendingDraw& p;~Release(){r.recording_slot_=nullptr;r.release_slot(p);}} release{*this,p};
        if(!gpu_batch_open_)begin_gpu_batch();
        if(gpu_inflight_ && inflight_conflict(p.state,false))collect_gpu_batch();
        NativeVramInternalScope ownership;recording_slot_=&p;
        if(!draw_flat_triangles(p.state,p.kind,p.count,&p.storage().geo))throw std::runtime_error("Queued GE draw is not supported");
    }
    // Render thread (asynchronous mode): runs queued draws, clears, batch
    // operations and frame presentations in order while original code runs.
    struct Command {std::uint64_t slot=~std::uint64_t{0};std::function<void()> call;bool present=false;};
    std::deque<Command> commands_;mutable std::mutex command_mutex_;std::condition_variable command_ready_,command_done_;
    bool render_busy_=false,render_stop_=false,async_=false,render_waiting_=false;unsigned queued_presents_=0;
    std::thread render_thread_;std::thread::id render_id_;std::exception_ptr render_error_;
    std::atomic<bool> render_failed_{false}; // render_error_ is set; written with command_mutex_ held
    // Draws pushed while the render thread is parked wake it in groups. Every
    // other command, every wait for the render thread and the end of a GE pass
    // (process_pending) wake it at once, so no draw stays behind.
    static constexpr std::size_t kRenderWakeDraws=8;
    std::atomic<bool> render_wake_deferred_{false};
    void wake_render(){
        if(!render_wake_deferred_.load(std::memory_order_relaxed))return;
        bool wake;
        {std::lock_guard lock(command_mutex_);render_wake_deferred_.store(false,std::memory_order_relaxed);
         wake=render_waiting_ && !commands_.empty();if(wake)render_waiting_=false;}
        if(wake)command_ready_.notify_one();
    }
#ifdef __ANDROID__
    // Fence polling: mean time from batch submission to ready.
    std::atomic<std::int64_t> batch_submit_us_{0};
    std::atomic<double> batch_ema_us_{0.0};
    static std::int64_t steady_us(){return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
    void observe_batch_duration(){
        const auto submit=batch_submit_us_.exchange(0,std::memory_order_relaxed);
        if(submit<=0)return;
        const auto elapsed=double(steady_us()-submit);
        if(elapsed<=0.0)return;
        double old=batch_ema_us_.load(std::memory_order_relaxed),next;
        do{next=old>0.0?old*0.875+elapsed*0.125:elapsed;}while(!batch_ema_us_.compare_exchange_weak(old,next,std::memory_order_relaxed));
    }
    std::chrono::microseconds fence_wait(bool pending)const{
        if(!pending)return std::chrono::microseconds(1000000);
        const auto ema=batch_ema_us_.load(std::memory_order_relaxed);
        const auto submit=batch_submit_us_.load(std::memory_order_relaxed);
        if(ema<=0.0 || submit<=0 || !gpu_inflight_)return std::chrono::microseconds(100);
        // Sleep to 80 % of the expected batch time, then poll every 250 us.
        const auto left=ema*0.8-double(steady_us()-submit);
        return left>1.0?std::chrono::microseconds(static_cast<std::int64_t>(left)):std::chrono::microseconds(250);
    }
#endif
    bool on_render_thread()const{return render_thread_.joinable() && std::this_thread::get_id()==render_id_;}
    bool async_main()const{return async_ && !on_render_thread();}
    void start_render_thread(){
        if(render_thread_.joinable())return;
        render_thread_=std::thread([this]{
#ifdef __ANDROID__
            pthread_setname_np(pthread_self(),"kon-render");
#endif
            const platform::FrameThreadScope scheduling(platform::FrameThread::Main);
            auto last_fence_poll=std::chrono::steady_clock::now();
#ifdef _WIN32
            // libc++ on Windows rounds a timed condition wait down to whole
            // milliseconds, so the 100 us wait below returned at once and the
            // render thread spun on the fence for as long as the GPU worked
            // (a whole core lost on 4-thread CPUs). A high-resolution timer
            // sleeps for real; new commands are picked up within ~0.5 ms.
            std::unique_ptr<NativeWait> idle_wait;
            try{
                idle_wait=std::make_unique<NativeWait>();
                if(!idle_wait->high_resolution())idle_wait.reset();
            }catch(const std::runtime_error&){}
#endif
            // Commands are taken from the queue all at once, so that recording
            // them does not take the lock the game thread needs for each draw.
            // render_busy_ stays set until the last of them has finished.
            std::deque<Command> batch;
            for(;;){
                // Show a finished frame as soon as its GPU work is done; with
                // nothing else to do, wait for it.
                if(pending_show_){
                    bool idle=batch.empty();if(idle){std::lock_guard lock(command_mutex_);idle=commands_.empty();}
                    // The driver's fence query is a system call: at most every 250 us.
                    const auto now=std::chrono::steady_clock::now();
                    bool poll=idle || now-last_fence_poll>=std::chrono::microseconds(250);if(poll && !idle)last_fence_poll=now;
                    // Never block here waiting for the GPU: draws of the next
                    // frame arriving meanwhile are recorded at once (blocking
                    // delayed them all to the end of the batch, and the next
                    // submission past the frame period).
                    static const bool blocking=std::getenv("KON_BLOCKING_SHOW")!=nullptr; // previous behaviour (A/B)
                    if((blocking && idle) || !gpu_raster_ || (poll && gpu_raster_->batch_ready())){
#ifdef __ANDROID__
                        if(gpu_raster_ && !(blocking && idle) && gpu_inflight_)observe_batch_duration();
#endif
                        try{collect_gpu_batch();run_pending_show();}
                        catch(...){{std::lock_guard lock(command_mutex_);if(!render_error_)render_error_=std::current_exception();render_failed_=true;pending_show_=nullptr;show_pending_=false;}command_done_.notify_all();}
                    }
                }
                if(batch.empty()){std::unique_lock lock(command_mutex_);
#ifdef _WIN32
                 if(pending_show_ && idle_wait && !render_stop_ && commands_.empty()){
                     lock.unlock();
                     try{idle_wait->wait_for(200);}
                     catch(const std::runtime_error&){idle_wait.reset();}
                     continue;
                 }
#endif
                 if(!render_stop_ && commands_.empty()){render_waiting_=true;
#ifdef __ANDROID__
                     command_ready_.wait_for(lock,fence_wait(bool(pending_show_)),[this]{return render_stop_ || !commands_.empty();});
#else
                     command_ready_.wait_for(lock,std::chrono::microseconds(pending_show_?100:1000000),[this]{return render_stop_ || !commands_.empty();});
#endif
                     render_waiting_=false;}
                 if(commands_.empty() && !render_stop_)continue;
                 if(commands_.empty()){flush_released_pins();flush_released_storages();return;}
                 batch.swap(commands_);render_busy_=true;}
                Command command=std::move(batch.front());batch.pop_front();
                const bool failed=render_failed_.load();
                std::exception_ptr error;
                try{
                    if(command.slot!=~std::uint64_t{0}){
                        if(failed){auto& p=slot(command.slot);wait_done(p);release_slot(p);}
                        else record_slot(command.slot);
                    }else if(!failed)command.call();
                }catch(...){error=std::current_exception();}
                // Waiters look for an empty queue, a finished presentation or
                // an error: nothing else needs the lock or a signal.
                const bool last=batch.empty();
                if(last){flush_released_pins();flush_released_storages();}
                if(last || command.present || error){
                    {std::lock_guard lock(command_mutex_);if(error && !render_error_)render_error_=error;if(error)render_failed_=true;
                     if(command.present && queued_presents_)--queued_presents_;if(last)render_busy_=false;}
                    command_done_.notify_all();
                }
            }
        });
        render_id_=render_thread_.get_id();
    }
    void stop_render_thread(){
        if(!render_thread_.joinable())return;
        {std::lock_guard lock(command_mutex_);render_stop_=true;}command_ready_.notify_all();render_thread_.join();
    }
    void push(Command command){
        const bool draw=command.slot!=~std::uint64_t{0};
        bool wake;
        {std::lock_guard lock(command_mutex_);if(command.present)++queued_presents_;commands_.push_back(std::move(command));
         // render_waiting_ is cleared by whoever signals: one signal per wait.
         wake=render_waiting_ && (!draw || commands_.size()>=kRenderWakeDraws);if(wake)render_waiting_=false;
         render_wake_deferred_.store(render_waiting_,std::memory_order_relaxed);}
        if(wake)command_ready_.notify_one();
    }
    void rethrow_render_error(){
        if(!render_failed_.load())return;
        std::exception_ptr error;{std::lock_guard lock(command_mutex_);error=render_error_;render_error_=nullptr;render_failed_=false;}
        if(error)std::rethrow_exception(error);
    }
    bool render_idle()const{std::lock_guard lock(command_mutex_);return commands_.empty() && !render_busy_ && !show_pending_.load();}
    // A presentation waiting for the batch that writes its buffer (render
    // thread only; show_pending_ lets other threads see that it exists).
    std::function<void()> pending_show_;std::atomic<bool> show_pending_{false};
    void run_pending_show(){
        if(!pending_show_)return;
#ifdef __ANDROID__
        static unsigned log_resolved=0;const auto n=++log_resolved;
        if(n<=3 || n%300==0)std::cout<<"android_vk_present_resolved n="<<n<<std::endl;
#endif
        auto show=std::move(pending_show_);pending_show_=nullptr;
        struct Done {NativeRenderer& r;~Done(){{std::lock_guard lock(r.command_mutex_);r.show_pending_=false;}r.command_done_.notify_all();}} done{*this};
        NativeVramInternalScope ownership;show();
    }
public:
    // Asynchronous rendering, enabled by the game together with the draw
    // queue: original code only queues GE work; anything that must observe
    // its results first waits for the render thread (drain).
    void set_async(bool enabled){drain();if(enabled)start_render_thread();async_=enabled;}
    bool async()const{return async_;}
    void drain(){
        if(!render_thread_.joinable() || on_render_thread())return;
        const auto start=std::chrono::steady_clock::now();wake_render();
        {std::unique_lock lock(command_mutex_);if(!commands_.empty() || render_busy_)++async_drains;
         // A presentation still waiting for its batch is finished by the render thread.
         command_done_.wait(lock,[this]{return commands_.empty() && !render_busy_ && !show_pending_.load();});}
        drain_wait_us+=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
        rethrow_render_error();
    }
    // Render thread: show `address` once the GPU work writing it is done,
    // while recording continues (the open batch is submitted if it writes it).
    void set_sync_show(bool sync){sync_show_=sync;}bool sync_show_=false;
    // Any thread: change the internal resolution at the next presentation,
    // once no batch is open with draws or in flight.
    void request_internal_scale(unsigned scale){requested_scale_.store(scale);}
    std::atomic<unsigned> requested_scale_{0};
    void present_when_ready(std::uint32_t address,std::size_t bytes,std::function<void()> show){
        timeline('P');
        if(pending_show_){collect_gpu_batch();run_pending_show();}
        if(const auto scale=requested_scale_.exchange(0);scale && gpu_raster_){
            if(gpu_batch_open_ && gpu_batch_has_draws_)submit_gpu_batch(true);
            collect_gpu_batch_now();
            materialize_pending_words_now();
            if(gpu_raster_->set_internal_scale(scale))sync_show_=scale>1 && std::getenv("KON_SYNC_HIRES_SHOW");
        }
        // Draws already queued after this presentation do not delay it.
        if(address && pending_vram_access(address,bytes,false,false)){
            if(gpu_batch_open_ && gpu_batch_has_draws_)submit_gpu_batch(true);
            // Deferred until the batch is collected (later draws to other
            // buffers are recorded meanwhile); KON_SYNC_HIRES_SHOW waits here
            // instead at internal resolution (diagnostic).
            if(gpu_inflight_){if(sync_show_)collect_gpu_batch_now();else{
#ifdef __ANDROID__
                static unsigned log_pending=0;const auto n=++log_pending;
                if(n<=3 || n%300==0)std::cout<<"android_vk_present_pending n="<<n<<" address="<<address<<" bytes="<<bytes<<std::endl;
#endif
                pending_show_=std::move(show);show_pending_=true;return;}}
        }
        NativeVramInternalScope ownership;show();
    }
    // Runs `call` on the render thread after everything queued before it
    // (directly when not asynchronous). A presentation counts towards the
    // frames in flight (wait_presents).
    void enqueue(std::function<void()> call,bool present=false){
        if(!async_main()){call();return;}
        rethrow_render_error();push({~std::uint64_t{0},std::move(call),present});
    }
    // Back-pressure: the game may run at most `limit` frames ahead of the screen.
    void wait_presents(unsigned limit){
        if(!async_main())return;
        const auto start=std::chrono::steady_clock::now();timeline('w');wake_render();
        {std::unique_lock lock(command_mutex_);command_done_.wait(lock,[&]{return queued_presents_<limit || render_error_;});}
        timeline('W');
        present_wait_us+=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
        rethrow_render_error();
    }
    std::uint64_t async_drains=0,drain_wait_us=0,present_wait_us=0; // game-thread waits for the render thread
    std::uint64_t batch_clear_primitives=0; // clears shaded inside the open GPU batch
    static unsigned flat_vertex_stride(const GeState& state,unsigned kind,unsigned count){
        const auto& r=state.registers;
        const auto type=r[0x12]&0xFFFFFFu;
        const bool through=type&0x800000u;
        const unsigned position_type=(type>>7u)&3u,normal_type=(type>>5u)&3u;
        const unsigned weight_type=(type>>9u)&3u,weight_count=weight_type?((type>>14u)&7u)+1u:0u;
        if((through?position_type!=2:position_type!=3) || (type&~0x81C7FFu) || (through && weight_type) || kind<3 || kind>5 || count<3 || (kind==3 && count%3))return 0;
        for(unsigned flag:{0x1Fu,0x20u,0x24u,0x25u,0x27u,0x28u})if(r[flag]&1u)return 0;
        const bool lighting=!through && (r[0x17]&1u);
        if(lighting)for(unsigned flag:{0x18u,0x19u,0x1Au,0x1Bu})if(r[flag]&1u)return 0;
        const bool textured=r[0x1E]&1u;
        const unsigned uv_type=type&3u,color_type=(type>>2u)&7u;
        if(color_type && color_type<4)return 0;
        const unsigned min_filter=r[0xC6]&7u;
        if(textured && (!uv_type || (r[0xC3]&15u)>10 || (r[0xC2]&0x70000u) || min_filter==2 || min_filter==3 || ((r[0xC9]&7u)!=0 && (r[0xC9]&7u)!=3) || (!through && (r[0xC0]&3u))))return 0;
        if((r[0x21]&1u) && !NativeBlend::supported(r[0xDF]&0xFFFFFFu))return 0;
        const unsigned uv_bytes=uv_type==1?2u:uv_type==2?4u:uv_type==3?8u:0u,color_bytes=color_type==7?4u:color_type?2u:0u;
        const auto align=[](unsigned value,unsigned boundary){return (value+boundary-1u)&~(boundary-1u);};
        const unsigned weight_component=weight_type==3?4u:weight_type==2?2u:weight_type?1u:0u,uv_component=uv_type==3?4u:uv_type==2?2u:1u;
        const unsigned uv_offset=align(weight_component*weight_count,uv_component);
        const unsigned normal_component=normal_type==3?4u:normal_type==2?2u:normal_type?1u:0u,position_component=position_type==3?4u:2u;
        const unsigned color_offset=align(uv_offset+uv_bytes,color_bytes?color_bytes:1u),normal_offset=align(color_offset+color_bytes,normal_component?normal_component:1u),position_offset=align(normal_offset+normal_component*3u,position_component);
        return align(position_offset+3u*position_component,std::max({position_component,normal_component,color_bytes,uv_component,weight_component}));
    }
    // Records every queued draw in order (synchronous mode). Builders keep
    // working ahead; this thread builds unclaimed ones itself. In asynchronous
    // mode the render thread records them; here only their guest memory reads
    // must finish before original code runs again.
    void process_pending(){
        // Asynchronous mode: queued draws carry their vertices and textures, so
        // original code may continue at once.
        if(async_){wake_render();return;}
        if(processing_pending_ || recorded_.load()==produced_)return;
        processing_pending_=true;struct Reset {bool& flag;~Reset(){flag=false;}} reset{processing_pending_};
        ++pending_flushes;pending_draws+=produced_-recorded_.load();
        while(recorded_.load()<produced_)record_slot(recorded_.load());
    }
    std::uint64_t pending_flushes=0,pending_draws=0;
    // Diagnostics only. Inspect capacities after the last worker has finished.
    std::size_t retained_draw_bytes(){
        drain();process_pending();
        std::size_t bytes=draw_storage_.retained_bytes();
        for(const auto& p:pending_)bytes+=p.local.capacity_bytes();
        return bytes;
    }
    // Opt-in (the game enables it): callers that inspect results right after
    // draw() keep the synchronous behaviour.
    void set_draw_queue(bool enabled){drain();process_pending();draw_queue_=enabled;}
    // A reused effect buffer can still contain the note quad when the game
    // binds its smaller judgement atlas. Wrapping that quad shows every
    // judgement for one frame. Restrict the workaround to the game's packed
    // 2D CLUT8 strips. A single judgement cannot span two rows of tiles
    // or lie completely outside the page on both axes.
    bool stale_judgement_quad(const GeState& state,unsigned kind,unsigned count) const {
        const auto& r=state.registers;
        if(kind!=4 || count!=4 || (r[0x12]&0xFFFFFFu)!=0x80011Au ||
           !(r[0x1E]&1u) || (r[0xD3]&1u) || (r[0xC3]&15u)!=5 ||
           (r[0xB8]&0xF0Fu)!=0x607u || !memory_.contains(state.vertex_address,48))return false;
        unsigned u0=65535,v0=65535,u1=0,v1=0;
        for(unsigned n=0;n<4;++n){
            const auto v=state.vertex_address+n*12u;
            const unsigned x=memory_.load16(v),y=memory_.load16(v+2);
            u0=std::min(u0,x);u1=std::max(u1,x);
            v0=std::min(v0,y);v1=std::max(v1,y);
        }
        return (u0>=128 && v0>=64) || u1-u0>128 || v1-v0>64;
    }
    std::uint64_t stale_judgement_quads=0;
    static void copy_ge_state(GeState& dst,const GeState& src,bool copy_clut,bool copy_bones){
        static_assert(sizeof(GeState)==3704);
        dst.registers=src.registers;
        if(copy_clut)dst.clut=src.clut;
        dst.clut_loads=src.clut_loads;
        dst.clut_loaded_bytes=src.clut_loaded_bytes;
        if(copy_bones)dst.bones=src.bones;
        dst.world=src.world;
        dst.view=src.view;
        dst.texture_matrix=src.texture_matrix;
        dst.projection=src.projection;
        dst.vertex_address=src.vertex_address;
        dst.index_address=src.index_address;
        dst.offset=src.offset;
        dst.bone_index=src.bone_index;
        dst.world_index=src.world_index;
        dst.view_index=src.view_index;
        dst.projection_index=src.projection_index;
        dst.texture_index=src.texture_index;
    }
    bool draw(GeState& state,unsigned kind,unsigned count) {
        if(stale_judgement_quad(state,kind,count)){
            ++stale_judgement_quads;
            state.vertex_address+=48;
            return true;
        }
        const bool vram_source=((state.vertex_address&0x3F000000u)==0x04000000u) || ((state.index_address&0x3F000000u)==0x04000000u) || ((state.registers[0x1E]&1u) && (((state.registers[0xA8]<<8)&0x0F000000u)==0x04000000u));
        const bool clear_draw=state.registers[0xD3]&1u;
        if(draw_queue_ && !clear_draw && !vram_source && gpu_raster_ && (async_ || gpu_batch_open_) && !frame_stream_ && !native_write_watch_enabled()){
            if(const auto stride=flat_vertex_stride(state,kind,count)){
                bool queueable=true,texture_ready=false,buffers_direct=false;std::span<const std::uint32_t> texels;std::uint32_t token=0;
                TextureMods::PackKey pack_key{};
                if(async_main() && !memory_.contains(state.vertex_address,static_cast<std::size_t>(count)*stride))queueable=false;
                struct PinGuard{
                    using Cache=decltype(gpu_decoded_texture_cache_);
                    Cache* cache=nullptr;std::mutex* mutex=nullptr;std::uint32_t token=0;
                    void arm(Cache& c,std::mutex& m,std::uint32_t t){cache=&c;mutex=&m;token=t;}
                    void disarm(){token=0;}
                    ~PinGuard(){if(token && cache && mutex){std::lock_guard lock(*mutex);cache->unpin(token);}}
                } pin_guard;
                if(queueable && async_main() && (state.registers[0x1E]&1u)){
                    // The render thread must not read guest memory: decode now and pin.
                    try{
                        NativeVramInternalScope addresses_only; // the views below only compare address ranges
                        const auto& r=state.registers;const unsigned bytes=(r[0xD2]&3u)==3?4u:2u,stride_words=r[0x9D]&0x7FCu,zstride=r[0x9F]&0x7FCu,rows=((r[0xD5]>>10u)&1023u)+1u;
                        NativeMemoryView color(memory_,0x04000000u|(r[0x9C]&0x1FFFF0u),std::size_t(std::max(stride_words,1u))*rows*bytes,true);
                        NativeMemoryView depth(memory_,0x04000000u|(r[0x9E]&0x1FFFF0u),(r[0x23]&1u)?std::size_t(std::max(zstride,1u))*rows*2u:0u,true);
                        buffers_direct=color.direct() && (!(r[0x23]&1u) || depth.direct()) && !color.overlaps(depth);
                        std::lock_guard lock(texture_mutex_);NativeTexture texture(memory_,state);
                        if(!texture.parallel_safe(color,depth))queueable=false;
                        else{
                            if(texture.prepare_cache(gpu_decoded_texture_cache_))++texture_cache_preparations;else ++texture_cache_hits;
                            texels=texture.decoded_pixels();token=texture.decoded_token();
                            pack_key=texture.pack_key();
                            if(texels.empty() || !token)queueable=false;else{gpu_decoded_texture_cache_.pin(token);pin_guard.arm(gpu_decoded_texture_cache_,texture_mutex_,token);texture_ready=true;}
                        }
                    }catch(const std::exception&){queueable=false;}
                }
                if(queueable){
                    if(produced_-recorded_.load(std::memory_order_acquire)==kQueueSlots){
                        if(async_main()){std::unique_lock lock(queue_mutex_);producer_waiting_=true;queue_space_.wait(lock,[&]{return produced_-recorded_.load()<kQueueSlots;});producer_waiting_=false;}
                        else process_pending();
                    }
                    start_builders();
                    const auto n=produced_.load();
                    const bool textured=(state.registers[0x1E]&1u)!=0u;
                    const unsigned tex_fmt=state.registers[0xC3]&15u;
                    const bool indexed_tex=textured && tex_fmt>=4u && tex_fmt<=7u;
                    // When the texture is already decoded/pinned on main and
                    // color/depth buffers are direct and disjoint, draw_flat_triangles
                    // always takes the GPU path and never reads state.clut.
                    const bool copy_clut=indexed_tex && !(texture_ready && buffers_direct);
                    const bool copy_bones=((state.registers[0x12]>>9u)&3u)!=0u;
                    {auto& p=slot(n);copy_ge_state(p.state,state,copy_clut,copy_bones);p.kind=kind;p.count=count;p.texture_ready=texture_ready;p.texels=texels;p.token=token;
                     p.pack_key=pack_key;
                     p.large=draw_storage_.take(count);
                     auto& vertices=p.storage().vertices;
                     if(async_main()){vertices.resize(static_cast<std::size_t>(count)*stride);memory_.copy_out(state.vertex_address,vertices);}else vertices.clear();
                     // Signalled outside the lock: the woken builder needs it.
                     bool wake;{std::lock_guard lock(queue_mutex_);++produced_;wake=wake_builder(count);}
                     if(wake)queue_work_.notify_one();
                    }
                    pin_guard.disarm();
                    if(async_main())push({n,{},false});
                    state.vertex_address+=count*stride;return true;
                }
            }
        }
        if(async_main()){
            const auto type=state.registers[0x12]&0xFFFFFFu;
            if(clear_draw && kind==6 && type==0x80011Cu && !(count&1u) && memory_.contains(state.vertex_address,static_cast<std::size_t>(count)*12u) && !frame_stream_ && !native_write_watch_enabled()){
                // Clears read only their vertex pairs: a copy goes with the command.
                std::vector<std::uint8_t> vertices(static_cast<std::size_t>(count)*12u);memory_.copy_out(state.vertex_address,vertices);
                GeState copy;copy_ge_state(copy,state,false,false);
                push({~std::uint64_t{0},[this,copy=std::move(copy),kind,count,vertices=std::move(vertices)]()mutable{
                    if(!draw_now(copy,kind,count,&vertices))throw std::runtime_error("Queued GE clear is not supported");},false});
                state.vertex_address+=count*12u;return true;
            }
            drain();
        }
        return draw_now(state,kind,count,nullptr);
    }
    bool draw_now(GeState& state,unsigned kind,unsigned count,const std::vector<std::uint8_t>* clear_vertices){
        const bool vram_source=((state.vertex_address&0x3F000000u)==0x04000000u) || ((state.index_address&0x3F000000u)==0x04000000u) || ((state.registers[0x1E]&1u) && (((state.registers[0xA8]<<8)&0x0F000000u)==0x04000000u));
        process_pending();
        // The previous frame's batch may still be shading: only a draw that
        // touches its outputs (or a path outside the open batch) waits for it.
        if(gpu_inflight_ && inflight_conflict(state,vram_source))collect_gpu_batch();
        NativeVramInternalScope ownership;
        if(gpu_batch_open_ && gpu_batch_has_draws_ && (state.registers[0x1E]&1u) && (((state.registers[0xA8]<<8)&0x0F000000u)==0x04000000u))++vram_texture_flushes;
        if(gpu_batch_open_ && (vram_source || ((state.registers[0xD3]&1u) && gpu_batch_has_draws_ && !clear_joins_batch(state))))flush_gpu_batch(1);
        const auto clear=state.registers[0xD3]&0xFFFFFFu;
        const auto type=state.registers[0x12]&0xFFFFFFu;
        if(!(clear&1u))return draw_flat_triangles(state,kind,count);
        const auto vertex16=[&](std::uint32_t address)->int{if(!clear_vertices)return memory_.load16(address);const auto o=address-state.vertex_address;return int((*clear_vertices)[o]|((*clear_vertices)[o+1]<<8));};
        const auto vertex32=[&](std::uint32_t address)->std::uint32_t{if(!clear_vertices)return memory_.load32(address);const auto o=address-state.vertex_address;return std::uint32_t((*clear_vertices)[o])|(std::uint32_t((*clear_vertices)[o+1])<<8)|(std::uint32_t((*clear_vertices)[o+2])<<16)|(std::uint32_t((*clear_vertices)[o+3])<<24);};
        if(kind!=6 || type!=0x80011Cu)return false;
        if(count&1u)throw std::runtime_error("GE clear sprite has an incomplete vertex pair");
        if(!memory_.contains(state.vertex_address,static_cast<std::size_t>(count)*12u))throw std::runtime_error("GE clear vertices outside mapped memory");
        const unsigned format=state.registers[0xD2]&3u,bytes=format==3?4u:2u;
        const unsigned stride=state.registers[0x9D]&0x7FCu,zstride=state.registers[0x9F]&0x7FCu;
        const auto frame=0x04000000u|(state.registers[0x9C]&0x1FFFF0u);
        const auto depth=0x04000000u|(state.registers[0x9E]&0x1FFFF0u);
        const bool rgb=clear&0x100u,alpha=clear&0x200u,zwrite=clear&0x400u;
        const unsigned rgbmask=format==0?0xFFFFu:format==1?0x7FFFu:format==2?0x0FFFu:0xFFFFFFu;
        const unsigned allmask=format==3?0xFFFFFFFFu:0xFFFFu;
        const auto mask=(rgb?rgbmask:0u)|(alpha?(allmask^rgbmask):0u);
        const int sx0=state.registers[0xD4]&1023u,sy0=(state.registers[0xD4]>>10u)&1023u;
        const int sx1=(state.registers[0xD5]&1023u)+1,sy1=((state.registers[0xD5]>>10u)&1023u)+1;
        auto& rectangles=clear_rectangles_scratch_;rectangles.clear();
        for(unsigned n=0;n<count;n+=2u){
            const auto first=state.vertex_address+n*12u,last=first+12u;
            const int ax=vertex16(first+4u),ay=vertex16(first+6u),bx=vertex16(last+4u),by=vertex16(last+6u);
            ClearRectangle r{std::max(sx0,std::min(ax,bx)),std::max(sy0,std::min(ay,by)),std::min(sx1,std::max(ax,bx)),std::min(sy1,std::max(ay,by)),pack(vertex32(last),format),static_cast<std::uint16_t>(vertex16(last+8u))};
            if(r.left>=r.right || r.top>=r.bottom)continue;
            if(mask && (!stride || r.right>static_cast<int>(stride) || !memory_.contains(frame,(static_cast<std::size_t>(r.bottom-1)*stride+r.right)*bytes)))throw std::runtime_error("GE clear color range outside framebuffer");
            if(zwrite && (!zstride || r.right>static_cast<int>(zstride) || !memory_.contains(depth,(static_cast<std::size_t>(r.bottom-1)*zstride+r.right)*2u)))throw std::runtime_error("GE clear depth range outside framebuffer");
            rectangles.push_back(r);
        }
        // Validate every rectangle before changing either output buffer.
        std::size_t color_length=0,depth_length=0;
        for(const auto& rectangle:rectangles){
            if(mask)color_length=std::max(color_length,(static_cast<std::size_t>(rectangle.bottom-1)*stride+rectangle.right)*bytes);
            if(zwrite)depth_length=std::max(depth_length,(static_cast<std::size_t>(rectangle.bottom-1)*zstride+rectangle.right)*2u);
        }
        if(gpu_batch_open_ && (gpu_batch_has_draws_?clear_joins_batch(state):can_start_clear_batch(state,format,stride,zstride,mask,allmask,zwrite))){
            // The same rectangles with the clear's 8888 colors (last vertex of each pair).
            auto& boxes=clear_boxes_scratch_;boxes.clear();boxes.reserve(rectangles.size());
            for(unsigned n=0;n<count;n+=2u){
                const auto first=state.vertex_address+n*12u,last=first+12u;
                const int ax=vertex16(first+4u),ay=vertex16(first+6u),bx=vertex16(last+4u),by=vertex16(last+6u);
                const BatchClear b{std::max(sx0,std::min(ax,bx)),std::max(sy0,std::min(ay,by)),std::min(sx1,std::max(ax,bx)),std::min(sy1,std::max(ay,by)),vertex32(last),static_cast<std::uint16_t>(vertex16(last+8u))};
                if(b.left<b.right && b.top<b.bottom)boxes.push_back(b);
            }
            const bool join_allowed=gpu_batch_has_draws_ || [&]{const auto h=analyze_uniform_full_clear(boxes,480u,272u,format,mask,allmask,zwrite);return h.full_color || h.full_depth;}();
            if(join_allowed && clear_in_batch(boxes,mask,zwrite,format,bytes,stride,zstride,frame,depth,color_length,depth_length)){
                if(frame_stream_){std::vector<NativeFrameClear> commands;for(const auto& r:rectangles)commands.push_back({unsigned(r.left),unsigned(r.top),unsigned(r.right),unsigned(r.bottom),r.color,mask,r.z});frame_stream_->clear(frame,depth,stride,zstride,format,zwrite,commands);}
                for(const auto& r:rectangles)clear_pixels+=static_cast<std::uint64_t>(r.right-r.left)*(r.bottom-r.top);
                state.vertex_address+=count*12u;++clear_primitives;++batch_clear_primitives;return true;
            }
            if(gpu_batch_has_draws_)flush_gpu_batch(1);
        }
        if(gpu_inflight_){
            // A clear covering every depth word the in-flight batch changed
            // supersedes its depth result instead of waiting for it.
            // The game clears in 64-pixel strips: the strips spanning z's rows
            // must together span its columns.
            const bool same_depth=depth==gpu_inflight_identity_[4] && zstride==gpu_inflight_identity_[1];
            const auto& z=gpu_inflight_zrect_;bool covered=same_depth && (z[0]>=z[2] || z[1]>=z[3]);
            if(same_depth && !covered){
                auto& spans=clear_spans_scratch_;spans.clear();
                for(const auto& rectangle:rectangles)if(rectangle.top<=z[1] && rectangle.bottom>=z[3])spans.push_back({rectangle.left,rectangle.right});
                std::sort(spans.begin(),spans.end());int reach=z[0];
                for(const auto& [left,right]:spans){if(left>reach)break;reach=std::max(reach,right);}
                covered=reach>=z[2];
            }
            const bool color_owned=color_length && (vram_overlap(frame,color_length,gpu_inflight_identity_[3],gpu_inflight_colors_bytes_) || (!gpu_inflight_depth_superseded_ && vram_overlap(frame,color_length,gpu_inflight_identity_[4],gpu_inflight_depth_bytes_)));
            const bool depth_hits_color=depth_length && vram_overlap(depth,depth_length,gpu_inflight_identity_[3],gpu_inflight_colors_bytes_);
            const bool depth_owned=depth_length && !gpu_inflight_depth_superseded_ && vram_overlap(depth,depth_length,gpu_inflight_identity_[4],gpu_inflight_depth_bytes_);
            static const bool disabled=std::getenv("KON_NO_GPU_OVERLAP")!=nullptr;
            if(depth_owned && !covered && std::getenv("KON_OVERLAP_TRACE") && overlap_waits[4]<8){std::cout<<"overlap_clear z="<<z[0]<<","<<z[1]<<","<<z[2]<<","<<z[3];for(const auto& r:rectangles)std::cout<<" rect="<<r.left<<","<<r.top<<","<<r.right<<","<<r.bottom;std::cout<<" depth="<<std::hex<<depth<<" inflight_depth="<<gpu_inflight_identity_[4]<<std::dec<<" bytes="<<depth_length<<"/"<<gpu_inflight_depth_bytes_<<"\n";}
            if(disabled || color_owned || depth_hits_color || (depth_owned && !covered)){++overlap_waits[(color_owned||depth_hits_color)?3:4];collect_gpu_batch();}else if(depth_owned){++overlap_waits[5];gpu_inflight_depth_superseded_=true;}
        }
        // CPU clear mutates VRAM directly: materialize any lazy words overlapping it first.
        if((color_length && pending_vram_overlaps(frame,color_length)) || (depth_length && pending_vram_overlaps(depth,depth_length))){
            if(depth_length && pending_vram_overlaps_depth(depth,depth_length))lazy_depth_access_seen_.store(true,std::memory_order_relaxed);
            materialize_pending_words_now();
        }
        NativeMemoryView color_buffer(memory_,frame,color_length,true),depth_buffer(memory_,depth,depth_length,true);
        if(frame_stream_){std::vector<NativeFrameClear> commands;for(const auto& r:rectangles)commands.push_back({unsigned(r.left),unsigned(r.top),unsigned(r.right),unsigned(r.bottom),r.color,mask,r.z});frame_stream_->clear(frame,depth,stride,zstride,format,zwrite,commands);}
        // A clear with disjoint color/depth buffers can run on the optional
        // native GPU backend. Feedback, mirrored views and write watches retain
        // the original CPU ordering. Guest VRAM is committed only after all GPU
        // passes finish, so the compiled game's next read sees completed pixels.
        // A synchronous GPU clear costs a full round trip; with an open raster
        // batch (pending work already published above) the CPU clear is faster.
        if(gpu_clear_ && !gpu_batch_open_ && !rectangles.empty() && (mask || zwrite) &&
           (!mask || color_buffer.direct()) && (!zwrite || depth_buffer.direct()) &&
           !(mask && zwrite && color_buffer.overlaps(depth_buffer)) && !native_write_watch_enabled()){
            gpu_color_scratch_.resize(color_length/bytes);gpu_depth_scratch_.resize(depth_length/2u);
            color_buffer.read_words(gpu_color_scratch_,bytes);
            depth_buffer.read_words(gpu_depth_scratch_,2);
            gpu_rectangles_.clear();
            if(mask){
                for(const auto& r:rectangles)gpu_rectangles_.push_back({static_cast<unsigned>(r.left),static_cast<unsigned>(r.top),static_cast<unsigned>(r.right),static_cast<unsigned>(r.bottom),r.color,mask});
                gpu_clear_->clear(gpu_color_scratch_,stride,gpu_rectangles_);
            }
            if(zwrite){
                gpu_rectangles_.clear();
                for(const auto& r:rectangles)gpu_rectangles_.push_back({static_cast<unsigned>(r.left),static_cast<unsigned>(r.top),static_cast<unsigned>(r.right),static_cast<unsigned>(r.bottom),r.z,0xFFFFu});
                gpu_clear_->clear(gpu_depth_scratch_,zstride,gpu_rectangles_);
            }
            color_buffer.write_words(gpu_color_scratch_,bytes);
            depth_buffer.write_words(gpu_depth_scratch_,2);
            for(const auto& r:rectangles){const auto pixels=static_cast<std::uint64_t>(r.right-r.left)*(r.bottom-r.top);clear_pixels+=pixels;gpu_clear_pixels+=pixels;}
            state.vertex_address+=count*12u;++clear_primitives;++gpu_clear_primitives;return true;
        }
        // Whole-word writes to direct 16-bit buffers fill each row at once.
        const bool fill_color=!mask || (bytes==2 && mask==allmask && color_buffer.direct());
        const bool fill_depth=!zwrite || depth_buffer.direct();
        if(fill_color && fill_depth){
            auto* color_bytes=mask?const_cast<std::uint8_t*>(color_buffer.data()):nullptr;
            auto* depth_bytes=zwrite?const_cast<std::uint8_t*>(depth_buffer.data()):nullptr;
            auto& color_row=clear_color_row_scratch_;auto& depth_row=clear_depth_row_scratch_;
            for(const auto& r:rectangles){
                const auto width=static_cast<std::size_t>(r.right-r.left);
                color_row.assign(width,static_cast<std::uint16_t>(r.color));depth_row.assign(width,r.z);
                for(int y=r.top;y<r.bottom;y++){
                    if(color_bytes)std::memcpy(color_bytes+(std::size_t(y)*stride+r.left)*2u,color_row.data(),width*2u);
                    if(depth_bytes)std::memcpy(depth_bytes+(std::size_t(y)*zstride+r.left)*2u,depth_row.data(),width*2u);
                }
                clear_pixels+=static_cast<std::uint64_t>(r.right-r.left)*(r.bottom-r.top);
            }
            state.vertex_address+=count*12u;++clear_primitives;return true;
        }
        for(const auto& r:rectangles)for(int y=r.top;y<r.bottom;y++)for(int x=r.left;x<r.right;x++){
            if(mask){
                const auto offset=(static_cast<unsigned>(y)*stride+static_cast<unsigned>(x))*bytes;
                const auto old=bytes==4?color_buffer.load32(offset):color_buffer.load16(offset);
                const auto value=(old&~mask)|(r.color&mask);
                if(bytes==4)color_buffer.store32(offset,value);else color_buffer.store16(offset,static_cast<std::uint16_t>(value));
            }
            if(zwrite)depth_buffer.store16((static_cast<unsigned>(y)*zstride+static_cast<unsigned>(x))*2u,r.z);
            ++clear_pixels;
        }
        state.vertex_address+=count*12u;++clear_primitives;return true;
    }
private:
    unsigned parallel_threshold_=8192;
    bool balanced_rows_=true;
    psprecomp::GuestMemory& memory_;
    NativeRasterPool raster_pool_;
    NativeGpuClear* gpu_clear_=nullptr;
    bool gpu_batch_open_=false,gpu_batch_has_draws_=false,gpu_batch_only_clears_=false,gpu_inflight_=false,gpu_inflight_depth_superseded_=false;
    // Union of the pixel bounds of depth-writing draws (left, top, right, bottom).
    static constexpr std::array<int,4> kEmptyRect{1024,1024,0,0};
    std::array<int,4> gpu_batch_zrect_=kEmptyRect,gpu_inflight_zrect_=kEmptyRect;
    static bool vram_overlap(std::uint32_t a,std::size_t a_size,std::uint32_t b,std::size_t b_size){
        const auto first=std::size_t(a&(psprecomp::GuestMemory::kVramSize-1)),second=std::size_t(b&(psprecomp::GuestMemory::kVramSize-1));
        return a_size && b_size && first<second+b_size && second<first+a_size;
    }
    // Whether a draw must wait for the in-flight batch: any path other than
    // recording into the open batch, VRAM sources, or its color/depth outputs.
    // A clear's depth is decided in the clear path (it may supersede instead).
    // Mid-frame clears (a full depth clear between the 2D background and the
    // 3D scene, for instance) are shaded inside the open GPU batch, in draw
    // order, instead of ending it: ending it waited for the GPU in the middle
    // of every frame. Same destination buffers as the batch; KON_NO_BATCH_CLEAR
    // keeps the previous path (diagnostic A/B).
    struct ClearRectangle {int left,top,right,bottom;std::uint32_t color;std::uint16_t z;};
    struct BatchClear {int left,top,right,bottom;std::uint32_t color;std::uint16_t z;};
    std::vector<ClearRectangle> clear_rectangles_scratch_;
    std::vector<BatchClear> clear_boxes_scratch_;
    std::vector<std::pair<int,int>> clear_spans_scratch_;
    std::vector<std::uint16_t> clear_color_row_scratch_,clear_depth_row_scratch_;
    struct PendingVramRange {std::uint32_t address=0;std::size_t bytes=0;unsigned stride=0;bool is_depth=false;};
    std::array<PendingVramRange,8> pending_vram_{};
    std::size_t pending_vram_count_=0;
    mutable std::atomic<bool> lazy_depth_access_seen_{false};
    void note_pending_vram(std::uint32_t address,std::size_t bytes,unsigned stride,bool is_depth){
        address&=0x1FFFFFF0u;if(!address || !bytes)return;
        for(std::size_t i=0;i<pending_vram_count_;++i){
            auto& e=pending_vram_[i];
            if(e.address==address && e.is_depth==is_depth){e.bytes=std::max(e.bytes,bytes);e.stride=stride;return;}
        }
        if(pending_vram_count_<pending_vram_.size())pending_vram_[pending_vram_count_++]={address,bytes,stride,is_depth};
    }
    void clear_pending_vram_for(std::uint32_t address,bool is_depth){
        address&=0x1FFFFFF0u;if(!address)return;
        for(std::size_t i=0;i<pending_vram_count_;){
            if(pending_vram_[i].address==address && pending_vram_[i].is_depth==is_depth)pending_vram_[i]=pending_vram_[--pending_vram_count_];
            else ++i;
        }
    }
    bool pending_vram_overlaps(std::uint32_t address,std::size_t length)const{
        for(std::size_t i=0;i<pending_vram_count_;++i)if(vram_overlap(address,length,pending_vram_[i].address,pending_vram_[i].bytes))return true;
        return false;
    }
    bool pending_vram_overlaps_depth(std::uint32_t address,std::size_t length)const{
        for(std::size_t i=0;i<pending_vram_count_;++i)if(pending_vram_[i].is_depth && vram_overlap(address,length,pending_vram_[i].address,pending_vram_[i].bytes))return true;
        return false;
    }
    bool pending_vram_covers_plane(std::uint32_t address,std::size_t length,unsigned stride,bool is_depth)const{
        address&=0x1FFFFFF0u;
        for(std::size_t i=0;i<pending_vram_count_;++i){
            const auto& e=pending_vram_[i];
            if(e.is_depth==is_depth && e.address==address && e.stride==stride && e.bytes>=length)return true;
        }
        return false;
    }
    void ensure_pending_room(std::uint32_t color_address,unsigned stride){
        if(!pending_vram_count_)return;
        color_address&=0x1FFFFFF0u;
        unsigned color_planes=0;bool matched=false;
        for(std::size_t i=0;i<pending_vram_count_;++i){
            const auto& e=pending_vram_[i];if(e.is_depth)continue;
            ++color_planes;
            if(e.address==color_address){if(e.stride!=stride){materialize_pending_words_now();return;}matched=true;}
        }
        if(!matched && color_planes>=2u)materialize_pending_words_now();
    }
    static void write_rect_words(NativeMemoryView& dst,std::span<const std::uint32_t> words,unsigned bytes,unsigned stride,const std::array<unsigned,4>& r){
        if(r[0]>=r[2] || r[1]>=r[3] || !stride)return;
        for(unsigned y=r[1];y<r[3];++y){
            const std::size_t first=std::size_t(y)*stride+r[0],count=std::size_t(r[2]-r[0]);
            if(first+count>words.size())break;
            if(dst.direct() && bytes==4){std::memcpy(const_cast<std::uint8_t*>(dst.data())+first*4u,words.data()+first,count*4u);}
            else if(dst.direct() && bytes==2){
                auto* out=const_cast<std::uint8_t*>(dst.data())+first*2u;
                for(std::size_t x=0;x<count;++x){const auto v=static_cast<std::uint16_t>(words[first+x]);std::memcpy(out+x*2u,&v,2);}
            }else{
                for(std::size_t x=0;x<count;++x){if(bytes==4)dst.store32((first+x)*4u,words[first+x]);else dst.store16((first+x)*2u,static_cast<std::uint16_t>(words[first+x]));}
            }
        }
    }
    void materialize_pending_words_now(){
        if(!gpu_raster_)return;
        if(lazy_depth_access_seen_.exchange(false,std::memory_order_relaxed))gpu_raster_->notify_depth_needed();
        if(!pending_vram_count_ && !gpu_raster_->has_pending_vram())return;
        // Wait for any in-flight batch before invoking the synchronous resolve command buffer.
        if(gpu_inflight_)collect_gpu_batch_now();
        NativeVramInternalScope ownership;
        const auto start=std::chrono::steady_clock::now();
        while(gpu_raster_->has_pending_vram()){
            const auto result=gpu_raster_->materialize_vram();
            if(!result.draws)break;
            const auto& p=result.parameters;const auto bytes=p[9]==3?4u:2u;
            const auto color_words=result.color_span(),depth_words=result.depth_span();
            if(!color_words.empty()){
                NativeMemoryView colors(memory_,p[28],color_words.size()*bytes,true);
                if(result.has_dirty_rect)write_rect_words(colors,color_words,bytes,p[7],result.dirty_rect);
                else colors.write_words(color_words,bytes);
            }
            if(!depth_words.empty() && !result.depth_discarded){
                const unsigned zstride=p[8]?p[8]:p[7];
                NativeMemoryView depths(memory_,p[29],depth_words.size()*2u,true);
                if(result.has_dirty_rect)write_rect_words(depths,depth_words,2u,zstride,result.dirty_rect);
                else depths.write_words(depth_words,2u);
            }
        }
        pending_vram_count_=0;
        gpu_collect_wait_us+=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
    }
    void materialize_pending_words(){
        if(async_main()){drain();enqueue([this]{materialize_pending_words_now();});drain();return;}
        materialize_pending_words_now();
    }
    // Exact O(1)-bounded check for whether clear boxes cover [0,width)x[0,height)
    // with one uniform packed color (mask==allmask) and/or one uniform depth (zwrite).
    static NativeGpuClearHint analyze_uniform_full_clear(const std::vector<BatchClear>& boxes,unsigned width,unsigned height,unsigned format,unsigned mask,unsigned allmask,bool zwrite){
        NativeGpuClearHint hint{};
        if(boxes.empty() || boxes.size()>64u || (!mask && !zwrite))return hint;
        bool same_color=(mask==allmask);
        bool same_depth=zwrite;
        const std::uint32_t color0=pack(boxes.front().color,format);
        const std::uint32_t rgba0=boxes.front().color;
        const std::uint16_t z0=boxes.front().z;
        int x0=1024,y0=1024,x1=0,y1=0;
        bool all_full_height=true;
        for(const auto& b:boxes){
            x0=std::min(x0,b.left);y0=std::min(y0,b.top);x1=std::max(x1,b.right);y1=std::max(y1,b.bottom);
            if(b.top>0 || b.bottom<int(height))all_full_height=false;
            if(same_color && pack(b.color,format)!=color0)same_color=false;
            if(same_depth && b.z!=z0)same_depth=false;
            if(!same_color && !same_depth)return hint;
        }
        if(x0!=0 || y0!=0 || x1!=int(width) || y1!=int(height))return hint;
        bool covered=false;
        if(boxes.size()==1u){
            covered=true;
        }else if(all_full_height){
            std::array<std::pair<int,int>,64> spans{};
            for(std::size_t i=0;i<boxes.size();++i)spans[i]={boxes[i].left,boxes[i].right};
            std::sort(spans.begin(),spans.begin()+boxes.size());
            int reach=0;
            for(std::size_t i=0;i<boxes.size();++i){if(spans[i].first>reach)break;reach=std::max(reach,spans[i].second);}
            covered=reach>=int(width);
        }else{
            std::array<int,130> ys{};std::size_t ny=0;
            ys[ny++]=0;ys[ny++]=int(height);
            for(const auto& b:boxes){ys[ny++]=std::clamp(b.top,0,int(height));ys[ny++]=std::clamp(b.bottom,0,int(height));}
            std::sort(ys.begin(),ys.begin()+ny);
            ny=std::size_t(std::unique(ys.begin(),ys.begin()+ny)-ys.begin());
            covered=true;
            std::array<std::pair<int,int>,64> spans{};
            for(std::size_t band=0;band+1<ny && covered;++band){
                const int ya=ys[band],yb=ys[band+1];if(ya>=yb)continue;
                std::size_t ns=0;
                for(const auto& b:boxes)if(b.top<=ya && b.bottom>=yb)spans[ns++]={b.left,b.right};
                std::sort(spans.begin(),spans.begin()+ns);
                int reach=0;
                for(std::size_t i=0;i<ns;++i){if(spans[i].first>reach)break;reach=std::max(reach,spans[i].second);}
                if(reach<int(width))covered=false;
            }
        }
        if(!covered)return hint;
        hint.full_color=same_color;hint.full_depth=same_depth;
        hint.color_word=color0;hint.color_rgba=rgba0;hint.depth_word=z0;
        hint.width=width;hint.height=height;
        return hint;
    }
    bool can_start_clear_batch(const GeState& state,unsigned format,unsigned stride,unsigned zstride,unsigned mask,unsigned allmask,bool zwrite)const{
        static const bool disabled=std::getenv("KON_NO_BATCH_CLEAR")!=nullptr;
        if(disabled || no_load_op_clear() || exact_displayed_mode() || !gpu_raster_ || gpu_raster_->internal_scale()<2u || frame_stream_ || native_write_watch_enabled())return false;
        if(format!=0u || !stride || stride>512u || (zwrite && (!zstride || zstride>512u)))return false;
        if((state.registers[0x12]&0xFFFFFFu)!=0x80011Cu)return false;
        return mask==allmask || (mask==0u && zwrite);
    }
    bool clear_joins_batch(const GeState& state)const{
        static const bool disabled=std::getenv("KON_NO_BATCH_CLEAR")!=nullptr;
        if(disabled || !gpu_raster_ || native_write_watch_enabled())return false;
        const auto& r=state.registers;
        const std::array<unsigned,5> identity{r[0x9D]&0x7FCu,r[0x9F]&0x7FCu,r[0xD2]&3u,0x04000000u|(r[0x9C]&0x1FFFF0u),0x04000000u|(r[0x9E]&0x1FFFF0u)};
        return identity==gpu_batch_identity_ && (r[0x12]&0xFFFFFFu)==0x80011Cu;
    }
    bool clear_in_batch(const std::vector<BatchClear>& boxes,unsigned mask,bool zwrite,unsigned format,unsigned bytes,unsigned stride,unsigned zstride,std::uint32_t frame,std::uint32_t depth,std::size_t color_length,std::size_t depth_length){
        if(boxes.empty() || (!mask && !zwrite) || !stride)return false;
        int x0=1024,y0=1024,x1=0,y1=0;
        for(const auto& b:boxes){x0=std::min(x0,b.left);y0=std::min(y0,b.top);x1=std::max(x1,b.right);y1=std::max(y1,b.bottom);}
        if(x0>=x1 || y0>=y1 || x1>static_cast<int>(stride))return false;
        // Whole batch extent (the batch's own prefix plus this clear's rows).
        // Even depth-only clears must cover (y1-1)*stride+x1 in color storage
        // because Vulkan raster validates color_storage against batch bounds.
        color_length=std::max({color_length,gpu_batch_colors_bytes_,(static_cast<std::size_t>(y1-1)*stride+static_cast<std::size_t>(x1))*bytes});
        if(!memory_.contains(frame,color_length))return false;
        if(zwrite)depth_length=std::max(depth_length,gpu_batch_depth_bytes_);
        NativeMemoryView color_buffer(memory_,frame,color_length,true),depth_buffer(memory_,depth,zwrite?depth_length:0u,true);
        if(!color_buffer.direct() || (zwrite && (!depth_buffer.direct() || color_buffer.overlaps(depth_buffer))))return false;
        // The batch in flight (the previous frame's) may still own these words:
        // the words read below must include its result, unless this clear
        // replaces all of its depth (then its depth result is dropped, as on
        // the CPU clear path).
        if(gpu_inflight_){
            const bool color_owned=vram_overlap(frame,color_length,gpu_inflight_identity_[3],gpu_inflight_colors_bytes_) || (!gpu_inflight_depth_superseded_ && vram_overlap(frame,color_length,gpu_inflight_identity_[4],gpu_inflight_depth_bytes_));
            const bool depth_hits_color=zwrite && vram_overlap(depth,depth_length,gpu_inflight_identity_[3],gpu_inflight_colors_bytes_);
            const bool depth_owned=zwrite && !gpu_inflight_depth_superseded_ && vram_overlap(depth,depth_length,gpu_inflight_identity_[4],gpu_inflight_depth_bytes_);
            const bool same_depth=depth==gpu_inflight_identity_[4] && zstride==gpu_inflight_identity_[1];
            const auto& z=gpu_inflight_zrect_;bool covered=same_depth && (z[0]>=z[2] || z[1]>=z[3]);
            if(same_depth && !covered){auto& spans=clear_spans_scratch_;spans.clear();for(const auto& b:boxes)if(b.top<=z[1] && b.bottom>=z[3])spans.push_back({b.left,b.right});
                std::sort(spans.begin(),spans.end());int reach=z[0];for(const auto& [l,r]:spans){if(l>reach)break;reach=std::max(reach,r);}covered=reach>=z[2];}
            if(color_owned || depth_hits_color || (depth_owned && !covered)){++overlap_waits[(color_owned||depth_hits_color)?3:4];collect_gpu_batch();}else if(depth_owned){++overlap_waits[5];gpu_inflight_depth_superseded_=true;}
        }
        ensure_pending_room(frame,stride);
        auto& jobs=gpu_clear_jobs_;jobs.clear();
        const auto inclusive=[](int ax,int ay,int bx,int by){return by<ay || (by==ay && bx>ax);};
        for(const auto& b:boxes){
            // Two triangles over the rectangle's pixel centers (1/16 pixel units).
            const int l=b.left*16,t=b.top*16,r=b.right*16,d=b.bottom*16;
            const std::array<std::array<int,6>,2> halves{{{l,t,r,t,r,d},{l,t,r,d,l,d}}};
            for(auto xy:halves){
                const auto area=std::int64_t(xy[2]-xy[0])*(xy[5]-xy[1])-std::int64_t(xy[3]-xy[1])*(xy[4]-xy[0]);
                if(!area)continue;
                if(area<0){std::swap(xy[2],xy[4]);std::swap(xy[3],xy[5]);}
                NativeGpuRasterTriangle job;job.xy={xy[0],xy[1],xy[2],xy[3],xy[4],xy[5]};
                for(unsigned v=0;v<3;++v){for(unsigned k=0;k<4;++k)job.attributes[v*8+k]=double((b.color>>(k*8u))&255u);job.attributes[v*8+7]=double(b.z);}
                const unsigned flags=(1u<<1)|(1u<<2)|(unsigned(inclusive(xy[0],xy[1],xy[2],xy[3]))<<3)|(unsigned(inclusive(xy[2],xy[3],xy[4],xy[5]))<<4)|(unsigned(inclusive(xy[4],xy[5],xy[0],xy[1]))<<5);
                job.state={unsigned(b.left),unsigned(b.top),unsigned(b.right),unsigned(b.bottom),flags,b.color,unsigned(b.right<=512 && b.bottom<=512),0};
                jobs.push_back(job);
            }
        }
        if(jobs.empty())return false;
        const unsigned allmask=format==3?0xFFFFFFFFu:0xFFFFu;
        const auto hint=(!frame_stream_ && !exact_displayed_mode() && format==0u)?analyze_uniform_full_clear(boxes,480u,272u,format,mask,allmask,zwrite):NativeGpuClearHint{};
        static const bool compute_raster=std::getenv("KON_COMPUTE_RASTER")!=nullptr;
        // Zero-copy contract (Paquete 4B): when starting a hardware LOAD_OP_CLEAR
        // batch over a color plane already backed by a lazy_resolve snapshot (so
        // plane.snapshot exists from the first frame), omit read_words and pass
        // empty spans; gpu_batch_colors_bytes_ / gpu_batch_depth_bytes_ still
        // record the full buffer byte sizes.
        const bool skip_clear_upload=!gpu_batch_has_draws_ && hint.full_color && (!zwrite || hint.full_depth) &&
            !frame_stream_ && !exact_displayed_mode() && !no_load_op_clear() && !always_resolve() &&
            !compute_raster && !native_write_watch_enabled() &&
            pending_vram_covers_plane(frame,color_buffer.size(),stride,false);
        std::span<std::uint32_t> color_span{},depth_span{};
        if(!skip_clear_upload){
            gpu_color_scratch_.resize(color_buffer.size()/bytes);gpu_depth_scratch_.resize(zwrite?depth_buffer.size()/2u:0u);
            color_buffer.read_words(gpu_color_scratch_,bytes,gpu_batch_colors_bytes_/bytes);
            if(zwrite)depth_buffer.read_words(gpu_depth_scratch_,2,gpu_batch_depth_bytes_/2u);
            color_span=gpu_color_scratch_;depth_span=gpu_depth_scratch_;
        }
        std::array<std::uint32_t,32> params{};params[7]=stride;params[8]=zstride;params[9]=format;params[10]=allmask^mask;
        // Through mode, flat color, no texture/blend/test; bit 4 writes depth without testing it.
        params[11]=(1u<<1)|(zwrite?(1u<<4):0u);
        params[21]=unsigned(x0);params[22]=unsigned(y0);params[23]=unsigned(x1);params[24]=unsigned(y1);params[28]=frame;params[29]=depth;
        NativeGpuRasterStats result;
        try{
            if(hint.full_color || hint.full_depth)gpu_raster_->set_clear_hint(hint);
            result=gpu_raster_->raster(color_span,depth_span,{},jobs,params);
        }
        catch(const NativeGpuBatchFull&){gpu_raster_->set_clear_hint({});return false;}
        if(!result.deferred)throw std::runtime_error("GPU batch clear was not deferred");
        if(!gpu_batch_has_draws_){gpu_batch_identity_={stride,zstride,format,frame,depth};gpu_batch_has_draws_=true;gpu_batch_only_clears_=true;}
        if(zwrite){auto& z=gpu_batch_zrect_;z={std::min(z[0],x0),std::min(z[1],y0),std::max(z[2],x1),std::max(z[3],y1)};}
        gpu_batch_colors_bytes_=std::max(gpu_batch_colors_bytes_,color_buffer.size());gpu_batch_depth_bytes_=std::max(gpu_batch_depth_bytes_,depth_buffer.size());
        return true;
    }
    std::vector<NativeGpuRasterTriangle> gpu_clear_jobs_;
    bool inflight_conflict(const GeState& state,bool vram_source)const{
        static const bool disabled=std::getenv("KON_NO_GPU_OVERLAP")!=nullptr; // diagnostic A/B
        if(disabled || !gpu_raster_ || !gpu_batch_open_ || vram_source){++overlap_waits[0];return true;}
        const auto& r=state.registers;
        const unsigned bytes=(r[0xD2]&3u)==3?4u:2u,stride=r[0x9D]&0x7FCu,zstride=r[0x9F]&0x7FCu,rows=((r[0xD5]>>10u)&1023u)+1u;
        const auto frame=0x04000000u|(r[0x9C]&0x1FFFF0u),depth=0x04000000u|(r[0x9E]&0x1FFFF0u);
        const auto color_span=std::size_t(std::max(stride,512u))*rows*bytes;
        if(vram_overlap(frame,color_span,gpu_inflight_identity_[3],gpu_inflight_colors_bytes_) ||
           (!gpu_inflight_depth_superseded_ && vram_overlap(frame,color_span,gpu_inflight_identity_[4],gpu_inflight_depth_bytes_))){++overlap_waits[1];return true;}
        const bool clear=r[0xD3]&1u,depth_test=r[0x23]&1u;
        const auto depth_span=std::size_t(std::max(zstride,512u))*rows*2u;
        const bool depth_conflict=!clear && depth_test &&
            (vram_overlap(depth,depth_span,gpu_inflight_identity_[3],gpu_inflight_colors_bytes_) ||
             (!gpu_inflight_depth_superseded_ && vram_overlap(depth,depth_span,gpu_inflight_identity_[4],gpu_inflight_depth_bytes_)));
        if(depth_conflict)++overlap_waits[2];return depth_conflict;
    }
    std::uint64_t texture_epoch_=0;
    std::array<unsigned,5> gpu_inflight_identity_{};std::size_t gpu_inflight_colors_bytes_=0,gpu_inflight_depth_bytes_=0;
    std::array<unsigned,5> gpu_batch_identity_{};
    std::size_t gpu_batch_colors_bytes_=0,gpu_batch_depth_bytes_=0;
    NativeGpuRaster* gpu_raster_=nullptr;
    NativeFrameStream* frame_stream_=nullptr;
    std::vector<NativeGpuRasterTriangle> gpu_raster_jobs_;
    std::vector<std::uint32_t> gpu_texture_scratch_;
    NativeGpuTriangles* gpu_triangles_=nullptr;
    std::vector<NativeGpuFlatTriangle> gpu_triangle_scratch_;
    std::vector<std::uint32_t> gpu_color_scratch_,gpu_depth_scratch_;
    std::vector<NativeGpuClearRectangle> gpu_rectangles_;
    bool texture_cache_enabled_;
    // Guest execution uses one renderer at a time and the draw barrier finishes
    // before reuse. Workers only read these completed geometry buffers.
    bool projection_cache_enabled_=true;
    std::vector<unsigned char> projected_vertex_status_;
    std::vector<GeometryVertex> vertex_scratch_;
    std::vector<std::array<GeometryVertex,3>> triangle_scratch_;
    struct PreparedTriangle {
        std::array<GeometryVertex,3> vertices;
        std::int64_t area=0,step_a=0,step_b=0,step_c=0;
        int left=0,top=0,right=0,bottom=0;
        bool constant_color=false,constant_depth=false,linear=false,include_a=false,include_b=false,include_c=false;
        std::uint32_t flat_color=0;
        NativeFixedTriangle fixed;
    };
    std::vector<PreparedTriangle> prepared_triangle_scratch_;
    bool prepared_raster_enabled_=false;
    bool direct_vertex_reads_enabled_=true;
    bool fast_blend_enabled_=true;
    bool persistent_texture_cache_enabled_=true;
    NativeTexture::Cache decoded_texture_cache_,gpu_decoded_texture_cache_{256,128u*1024u*1024u};
    std::vector<std::uint32_t> decoded_texture_scratch_;
    static bool compare(unsigned function,unsigned value,unsigned reference){
        switch(function&7u){case 0:return false;case 1:return true;case 2:return value==reference;case 3:return value!=reference;case 4:return value<reference;case 5:return value<=reference;case 6:return value>reference;default:return value>=reference;}
    }
    static std::uint32_t unpack(std::uint32_t value,unsigned format){
        if(format==3)return value;
        const auto five=[](unsigned v){return (v<<3u)|(v>>2u);};const auto six=[](unsigned v){return (v<<2u)|(v>>4u);};
        if(format==0)return five(value&31u)|(six((value>>5u)&63u)<<8u)|(five((value>>11u)&31u)<<16u);
        if(format==1)return five(value&31u)|(five((value>>5u)&31u)<<8u)|(five((value>>10u)&31u)<<16u)|((value&0x8000u)?0xFF000000u:0);
        return (value&15u)*17u|(((value>>4u)&15u)*17u<<8u)|(((value>>8u)&15u)*17u<<16u)|(((value>>12u)&15u)*17u<<24u);
    }
    static KON_GEOMETRY_INLINE std::uint8_t read8(const std::uint8_t* p,std::size_t o){return p[o];}
    static KON_GEOMETRY_INLINE std::uint16_t read16(const std::uint8_t* p,std::size_t o){std::uint16_t v;std::memcpy(&v,p+o,2);return v;}
    static KON_GEOMETRY_INLINE std::uint32_t read32(const std::uint8_t* p,std::size_t o){std::uint32_t v;std::memcpy(&v,p+o,4);return v;}
    // fixed(color, 256, 65535) for four channels at once; same rounding and clamp.
    static KON_GEOMETRY_INLINE void fixed_color4(const double* a,std::int32_t* out){
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
#if defined(__aarch64__)
        const float64x2_t half=vdupq_n_f64(0.5),pos=vdupq_n_f64(65535.0),neg=vdupq_n_f64(-65535.0),zero=vdupq_n_f64(0.0),scale=vdupq_n_f64(256.0);
        for(unsigned pair=0;pair<2;++pair){
            float64x2_t v=vmulq_f64(vld1q_f64(a+pair*2),scale);
            v=vmaxq_f64(vminq_f64(v,pos),neg);
            const float64x2_t p=vaddq_f64(vabsq_f64(v),half),n=vsubq_f64(zero,p);
            alignas(16) std::int64_t tmp[2];vst1q_s64(tmp,vcvtq_s64_f64(vbslq_f64(vcltzq_f64(v),n,p)));
            out[pair*2]=static_cast<std::int32_t>(tmp[0]);out[pair*2+1]=static_cast<std::int32_t>(tmp[1]);
        }
#elif defined(__SSE2__)
        const __m128d half=_mm_set1_pd(0.5),pos=_mm_set1_pd(65535.0),neg=_mm_set1_pd(-65535.0),zero=_mm_setzero_pd(),scale=_mm_set1_pd(256.0);
        for(unsigned pair=0;pair<2;++pair){
            __m128d v=_mm_mul_pd(_mm_loadu_pd(a+pair*2),scale);
            v=_mm_max_pd(_mm_min_pd(v,pos),neg);
            const __m128d abs=_mm_andnot_pd(_mm_set1_pd(-0.0),v),p=_mm_add_pd(abs,half),n=_mm_sub_pd(zero,p);
            const __m128d mask=_mm_cmplt_pd(v,zero);
            const __m128i q=_mm_cvttpd_epi32(_mm_or_pd(_mm_and_pd(mask,n),_mm_andnot_pd(mask,p)));
            _mm_storel_epi64(reinterpret_cast<__m128i*>(out+pair*2),q);
        }
#else
        const auto fixed=[](double value,double scale,double limit){const auto v=std::clamp(value*scale,-limit,limit);return v>=0?static_cast<std::int64_t>(v+0.5):-static_cast<std::int64_t>(0.5-v);};
        for(unsigned c=0;c<4;++c)out[c]=static_cast<std::int32_t>(fixed(a[c],256.0,65535.0));
#endif
    }
    // Same arithmetic and packet layout as write_fixed_job, specialized on the
    // draw's perspective flag so non-perspective draws skip the qmax path.
    template<bool Perspective>
    KON_GEOMETRY_INLINE static void encode_fixed_job(std::uint32_t* out,const NativeGpuRasterTriangle& job){
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        const auto& xy=job.xy;
        const auto area=static_cast<std::int64_t>(xy[2]-xy[0])*(xy[5]-xy[1])-static_cast<std::int64_t>(xy[3]-xy[1])*(xy[4]-xy[0]);
        const auto inverse=static_cast<std::int64_t>((std::uint64_t(1)<<56)/std::uint64_t(std::max<std::int64_t>(area,1)));
        const auto fixed=[](double value,double scale,double limit){const auto v=std::clamp(value*scale,-limit,limit);return v>=0?static_cast<std::int64_t>(v+0.5):-static_cast<std::int64_t>(0.5-v);};
        double qmax=0;
        if constexpr(Perspective)for(unsigned k=0;k<3;++k)qmax=std::max(qmax,std::abs(job.attributes[k*8+6]));
        std::array<std::int64_t,3> z{},u{},v{};std::array<std::array<std::int32_t,4>,3> color{};std::array<std::int32_t,3> p{};
        for(unsigned k=0;k<3;++k){
            const auto* a=job.attributes.data()+k*8;
            z[k]=fixed(a[7],256.0,2147483647.0);
            fixed_color4(a,color[k].data());
            if constexpr(Perspective)p[k]=qmax>0?static_cast<std::int32_t>(std::clamp<std::int64_t>(static_cast<std::int64_t>(std::abs(a[6])/qmax*4096.0+0.5),1,4096)):4096;
            else p[k]=4096;
            const auto uu=fixed(a[4],4096.0,2147483647.0),vv=fixed(a[5],4096.0,2147483647.0);
            u[k]=Perspective?uu*p[k]:uu;v[k]=Perspective?vv*p[k]:vv;
        }
        const auto put64=[&](unsigned at,std::int64_t value){out[at]=static_cast<std::uint32_t>(value);out[at+1]=static_cast<std::uint32_t>(std::uint64_t(value)>>32);};
        for(unsigned k=0;k<6;++k)out[k]=static_cast<std::uint32_t>(xy[k]);
        for(unsigned k=0;k<4;++k)out[6+k]=job.state[k];
        out[10]=job.state[4];out[11]=job.state[5];out[12]=job.state[6];
        out[13]=static_cast<std::uint32_t>(std::clamp(job.attributes[7],0.0,65535.0));
        put64(14,inverse);
        for(unsigned k=0;k<3;++k){
            put64(16+k*2,z[k]);
            for(unsigned c=0;c<4;++c)out[22+k*4+c]=static_cast<std::uint32_t>(color[k][c]);
            put64(34+k*2,u[k]);put64(40+k*2,v[k]);out[46+k]=static_cast<std::uint32_t>(p[k]);
        }
        out[49]=0;
    }
    template<bool Perspective,bool Textured>
    void encode_flat_jobs(const std::vector<NativeGpuRasterTriangle>& jobs,FlatGeometry& geo)const{
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        geo.encoded.resize(jobs.size()*kFixedJobWords);
        auto* out=geo.encoded.data();
        for(std::size_t n=0;n<jobs.size();++n){
            const auto& job=jobs[n];
            if constexpr(Textured){
                const auto& a=job.attributes;
                const auto mag=[](double x){return std::bit_cast<std::uint64_t>(x)&0x7FFFFFFFFFFFFFFFull;};
                const auto maxmag=std::max(std::max(std::max(mag(a[4]),mag(a[5])),std::max(mag(a[12]),mag(a[13]))),std::max(mag(a[20]),mag(a[21])));
                if(maxmag>std::bit_cast<std::uint64_t>(1000000.0)){geo.encoded.clear();return;}
            }
            encode_fixed_job<Perspective>(out+n*kFixedJobWords,job);
        }
    }
    // Complete geometry validation/clipping before any framebuffer mutation.
    void build_flat_indexed(const GeState& state,std::vector<GeometryVertex>& vertices,bool through,unsigned kind,unsigned count,FlatGeometry& geo,bool all_clips_finite)const{
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        using Vertex=GeometryVertex;
        const auto& r=state.registers;
        auto& indexed=geo.indexed;const bool flat_shading=!(r[0x50]&1u);
        const unsigned triangles=kind==3?count/3:count-2;
        auto& projected_status=geo.projected;auto& projected_stamp=geo.projected_stamp;
        const bool record_projected=geo.record_projected;
        const bool cache=!through && projection_cache_enabled_;
        std::uint16_t tag=0;
        if(cache){
            // Monotonic 11-bit stamp in bits 5..15 (flags in bits 0..4); clear
            // only on wrap so reused FlatGeometry skips memset on every draw.
            std::uint16_t epoch=static_cast<std::uint16_t>((geo.projected_epoch+1u)&0x7FFu);
            if(!epoch){
                epoch=1u;
                std::fill(projected_stamp.begin(),projected_stamp.end(),std::uint16_t{0});
            }
            geo.projected_epoch=epoch;
            tag=static_cast<std::uint16_t>(epoch<<5u);
            if(projected_stamp.size()<count)projected_stamp.resize(count,0);
            if(record_projected && projected_status.size()<count)projected_status.resize(count,0);
        }
        const NativeGeometry::Viewport viewport(state);
        indexed.reserve(std::size_t(triangles)*(through?1u:2u));
        if(through){
            for(unsigned n=0;n<triangles;++n){
                unsigned ia=kind==3?n*3u:kind==5?0u:n,ib=kind==3?n*3u+1u:n+1u,ic=kind==3?n*3u+2u:n+2u;
                const unsigned color=flat_shading?ic:FlatGeometry::kOwnColors;
                if(kind==4 && (n&1u))std::swap(ia,ib);
                indexed.push_back({ia,ib,ic,color});
            }
        }else{
            // A strip/fan reuses vertices across triangles. Cache viewport state
            // and per-vertex clip classification, retaining exact operation order.
            const auto classify=[&](unsigned idx) KON_GEOMETRY_ALWAYS_INLINE -> std::uint16_t&{
                auto& s=projected_stamp[idx];
                if((s&0xFFE0u)!=tag){
                    const auto& c=vertices[idx].clip;
                    const std::uint16_t nonfinite=!all_clips_finite && !NativeGeometry::finite(c) ? 4u : 0u;
                    s=static_cast<std::uint16_t>(tag|nonfinite|((c[3]>0 && c[2]>=-c[3])?8u:0u)|((c[2]>c[3])?16u:0u));
                }
                return s;
            };
            const auto ensure_projected=[&](std::uint16_t& s,unsigned idx) KON_GEOMETRY_ALWAYS_INLINE{
                if(!(s&3u)){
                    ++geo.projections;
                    const unsigned p=viewport.project(vertices[idx])?1u:2u;
                    s|=static_cast<std::uint16_t>(p);
                    if(record_projected)projected_status[idx]=static_cast<unsigned char>(p);
                }
            };
            for(unsigned n=0;n<triangles;++n){
                unsigned ia=kind==3?n*3u:kind==5?0u:n,ib=kind==3?n*3u+1u:n+1u,ic=kind==3?n*3u+2u:n+2u;
                const unsigned color=flat_shading?ic:FlatGeometry::kOwnColors;
                if(cache){
                    auto& sa=classify(ia);auto& sb=classify(ib);auto& sc=classify(ic);
                    if((sa|sb|sc)&4u){++geo.nonfinite;continue;}
                    if(kind==4 && (n&1u))std::swap(ia,ib);
                    auto& pa=projected_stamp[ia];auto& pb=projected_stamp[ib];auto& pc=projected_stamp[ic];
                    const unsigned common=pa&pb&pc;
                    if(common&8u){
                        if(common&16u)continue;
                        ensure_projected(pa,ia);ensure_projected(pb,ib);ensure_projected(pc,ic);
                        if((pa&pb&pc&3u)==1u)indexed.push_back({ia,ib,ic,color});
                        continue;
                    }
                }else{
                    if(!all_clips_finite && !(NativeGeometry::finite(vertices[ia].clip) && NativeGeometry::finite(vertices[ib].clip) && NativeGeometry::finite(vertices[ic].clip))){++geo.nonfinite;continue;}
                    if(kind==4 && (n&1u))std::swap(ia,ib);
                }
                auto polygon=NativeGeometry::clip_triangle(state,vertices[ia],vertices[ib],vertices[ic]);
                if(flat_shading){const auto flat_color=vertices[ic].color;for(auto& v:polygon)v.color=flat_color;}
                bool inside=true;
                for(auto& vertex:polygon){++geo.projections;inside=viewport.project(vertex) && inside;}
                if(!inside || polygon.size()<3)continue;
                const auto first=static_cast<unsigned>(vertices.size());vertices.insert(vertices.end(),polygon.begin(),polygon.end());
                for(unsigned i=1;i+1<polygon.size();++i)indexed.push_back({first,first+i,first+i+1,FlatGeometry::kOwnColors});
            }
        }
    }
    // Kept out of build_flat_geometry so the job loop gets its own inlining
    // budget for the vector and fixed-job helpers.
#if defined(__ANDROID__) && defined(__aarch64__)
    void build_flat_jobs(const GeState& state,const std::vector<GeometryVertex>& vertices,const std::vector<FlatGeometry::Indexed>& indexed,bool through,bool textured,FlatGeometry& geo,bool uv_bounded)const{
#else
    void build_flat_jobs(const GeState& state,const std::vector<GeometryVertex>& vertices,const std::vector<FlatGeometry::Indexed>& indexed,bool through,bool textured,FlatGeometry& geo)const{
#endif
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        using Vertex=GeometryVertex;
        const auto& r=state.registers;
        const int left=std::max(r[0xD4]&1023u,r[0x15]&1023u),top=std::max((r[0xD4]>>10u)&1023u,(r[0x15]>>10u)&1023u);
        const int right=std::min(r[0xD5]&1023u,r[0x16]&1023u)+1,bottom=std::min((r[0xD5]>>10u)&1023u,(r[0x16]>>10u)&1023u)+1;
        auto& jobs=geo.jobs;jobs.reserve(indexed.size());
        int x0=right,y0=bottom,x1=left,y1=top;
        const bool cull=r[0x1D]&1u,cull_positive=(r[0x9B]&1u)!=0;
        const bool minified=r[0xC6]&1u,magnified=r[0xC6]&0x100u,filter_changes=minified!=magnified;
        const Vertex* const verts=vertices.data();
#if defined(__ANDROID__) && defined(__aarch64__)
        bool all_linear=true;
#endif
        const auto run=[&]<bool Textured,bool FilterChanges,bool Cull>() KON_GEOMETRY_ALWAYS_INLINE{
            const bool min_f=minified,mag_f=magnified,cull_pos=cull_positive;
            const int sc_l=left,sc_t=top,sc_r=right,sc_b=bottom;
            const Vertex* const verts_local=verts;
            auto& jobs_local=jobs;
            int lx0=x0,ly0=y0,lx1=x1,ly1=y1;
            for(const auto& triangle:indexed){
                const Vertex* va=&verts_local[triangle.a];
                const Vertex* vb=&verts_local[triangle.b];
                const Vertex* vc=&verts_local[triangle.c];
                std::int64_t abx=std::int64_t(vb->x-va->x),aby=std::int64_t(vb->y-va->y);
                auto area=abx*(vc->y-va->y)-aby*(vc->x-va->x);if(!area)continue;
                if constexpr(Cull)if((area>0)!=cull_pos)continue;
                if(area<0){std::swap(vb,vc);area=-area;abx=std::int64_t(vb->x-va->x);aby=std::int64_t(vb->y-va->y);}
                const auto& a=*va;const auto& b=*vb;const auto& c=*vc;
                // Rounding outwards to whole pixels; coordinates have 4 fractional bits.
                const int min_x=std::min(a.x,std::min(b.x,c.x)),max_x=std::max(a.x,std::max(b.x,c.x));
                const int min_y=std::min(a.y,std::min(b.y,c.y)),max_y=std::max(a.y,std::max(b.y,c.y));
                const int pl=std::max(sc_l,min_x>>4),pr=std::min(sc_r,(max_x+15)>>4);
                const int pt=std::max(sc_t,min_y>>4),pb=std::min(sc_b,(max_y+15)>>4);
                if(pl>=pr || pt>=pb)continue;
                const bool flat=triangle.color!=FlatGeometry::kOwnColors;
                const bool constant_color=flat || (a.color==b.color && b.color==c.color),constant_depth=a.z==b.z && b.z==c.z;
                const auto& color0=flat?verts_local[triangle.color].color:a.color;
                const auto& ca=flat?color0:a.color;const auto& cb=flat?color0:b.color;const auto& cc=flat?color0:c.color;
                const std::uint32_t flat_color=static_cast<unsigned>(color0[0])|(static_cast<unsigned>(color0[1])<<8u)|(static_cast<unsigned>(color0[2])<<16u)|(static_cast<unsigned>(color0[3])<<24u);
                bool linear=false;
                if constexpr(Textured){
                    linear=min_f;
                    if constexpr(FilterChanges){
                        const double determinant=area/16.0;
                        const double cya=double(c.y-a.y),bya=double(b.y-a.y),bxa=double(b.x-a.x),cxa=double(c.x-a.x);
                        const double du_b=b.u-a.u,du_c=c.u-a.u,dv_b=b.v-a.v,dv_c=c.v-a.v;
                        const double num_ux=du_b*cya-du_c*bya,num_uy=bxa*du_c-cxa*du_b;
                        const double num_vx=dv_b*cya-dv_c*bya,num_vy=bxa*dv_c-cxa*dv_b;
                        const double max_num=std::max(std::max(std::abs(num_ux),std::abs(num_uy)),std::max(std::abs(num_vx),std::abs(num_vy)));
                        linear=(max_num>determinant && max_num/determinant>1.0)?min_f:mag_f;
                    }
                }
#if defined(__ANDROID__) && defined(__aarch64__)
                if constexpr(Textured)if(!linear)all_linear=false;
#endif
                const bool include_a=aby<0 || (aby==0 && abx>0);
                const bool include_b=c.y<b.y || (c.y==b.y && c.x>b.x);
                const bool include_c=a.y<c.y || (a.y==c.y && a.x>c.x);
                const unsigned flags=unsigned(linear)|(unsigned(constant_color)<<1)|(unsigned(constant_depth)<<2)|(unsigned(include_a)<<3)|(unsigned(include_b)<<4)|(unsigned(include_c)<<5);
                const bool narrow=pr<=512 && pb<=512 && min_x>=-8192 && min_y>=-8192 && max_x<=8191 && max_y<=8191;
                // All 6/24/8 fields are initialized in one aggregate construction:
                // the vector slot is written directly without zero-initializing 248 B.
                jobs_local.emplace_back(
                    std::array<std::int32_t,6>{a.x,a.y,b.x,b.y,c.x,c.y},
                    std::array<double,24>{ca[0],ca[1],ca[2],ca[3],a.u,a.v,a.q,a.z,
                                          cb[0],cb[1],cb[2],cb[3],b.u,b.v,b.q,b.z,
                                          cc[0],cc[1],cc[2],cc[3],c.u,c.v,c.q,c.z},
                    std::array<std::uint32_t,8>{unsigned(pl),unsigned(pt),unsigned(pr),unsigned(pb),flags,flat_color,unsigned(narrow),0});
                lx0=std::min(lx0,pl);ly0=std::min(ly0,pt);lx1=std::max(lx1,pr);ly1=std::max(ly1,pb);
            }
            x0=lx0;y0=ly0;x1=lx1;y1=ly1;
        };
        if(textured){
            if(filter_changes){if(cull)run.template operator()<true,true,true>();else run.template operator()<true,true,false>();}
            else{if(cull)run.template operator()<true,false,true>();else run.template operator()<true,false,false>();}
        }else{
            if(cull)run.template operator()<false,false,true>();else run.template operator()<false,false,false>();
        }
        geo.x0=x0;geo.y0=y0;geo.x1=x1;geo.y1=y1;geo.jobs_ready=true;
#if defined(__ANDROID__) && defined(__aarch64__)
        geo.jobs_prevalidated=textured && !through && uv_bounded && all_linear && !jobs.empty();
#endif
        if(gpu_raster_ && !gpu_raster_->wants_encoded_jobs())return;
        // Jobs are constructed normalized and finite here; only textured UV
        // limits can reject one, matching validate_raster_job's checked case.
        if(!textured)encode_flat_jobs<false,false>(jobs,geo);
        else if(through)encode_flat_jobs<false,true>(jobs,geo);
        else encode_flat_jobs<true,true>(jobs,geo);
    }
    // `snapshot`: the draw's vertex bytes copied when it was queued (asynchronous
    // mode), so builders never read guest memory that original code may change.
    void build_flat_geometry(const GeState& state,unsigned kind,unsigned count,bool gpu_jobs,FlatGeometry& geo,const std::vector<std::uint8_t>* snapshot=nullptr)const{
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        geo.reset();
        const auto& r=state.registers;
        const auto type=r[0x12]&0xFFFFFFu;
        const bool through=type&0x800000u;
        const unsigned position_type=(type>>7u)&3u,normal_type=(type>>5u)&3u;
        const unsigned weight_type=(type>>9u)&3u,weight_count=weight_type?((type>>14u)&7u)+1u:0u;
        if((through?position_type!=2:position_type!=3) || (type&~0x81C7FFu) || (through && weight_type) || kind<3 || kind>5 || count<3 || (kind==3 && count%3))return;
        for(unsigned flag:{0x1Fu,0x20u,0x24u,0x25u,0x27u,0x28u})if(r[flag]&1u)return;
        // Ambient-only lighting is independent of normals. Active light channels
        // need their own diffuse/specular/attenuation path and remain a stop.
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
        if(!memory_.contains(state.vertex_address,static_cast<std::size_t>(count)*vertex_stride))throw std::runtime_error("GE triangle vertices outside mapped memory");
        if(snapshot && snapshot->size()<static_cast<std::size_t>(count)*vertex_stride)throw std::logic_error("Queued vertex snapshot is too short");
        std::optional<NativeMemoryView> vertex_data;if(!snapshot)vertex_data.emplace(memory_,state.vertex_address,static_cast<std::size_t>(count)*vertex_stride,false,!direct_vertex_reads_enabled_);
        const std::uint8_t* raw=snapshot?snapshot->data():vertex_data->data();
        bool bounded_through_uv=true;
        // True only while every processed vertex is proven to produce finite
        // clip coordinates, letting build_flat_indexed omit per-vertex checks.
        bool all_clips_finite=true;
#if defined(__ANDROID__) && defined(__aarch64__)
        bool uv_bounded=true;
#endif
        using Vertex=GeometryVertex;auto& vertices=geo.vertices;vertices.clear();vertices.reserve(count);
        std::optional<NativeGeometry::DrawTransform> matrices;if(!through)matrices.emplace(state,weight_count);
        const double u_scale=GeState::float24(r[0x48]),u_offset=GeState::float24(r[0x4A]),v_scale=GeState::float24(r[0x49]),v_offset=GeState::float24(r[0x4B]);
        const double u_mult=static_cast<double>(1u<<(r[0xB8]&15u)),v_mult=static_cast<double>(1u<<((r[0xB8]>>8u)&15u));
        const bool uv_params_finite=NativeGeometry::all_finite_f64(u_scale,u_offset,v_scale,v_offset);
        const unsigned constant_color=(r[0x55]&0xFFFFFFu)|((r[0x58]&255u)<<24u);
        // Lighting is ambient-only: the per-channel products depend solely on
        // the material, so keep the ambient/emission factors out of the loop.
        unsigned ambient_factor[4]{},emission[4]{};
        const bool lit_vertex=lighting && color_type && (r[0x53]&1u);
        if(lighting){
            const unsigned ambient=(r[0x5C]&0xFFFFFFu)|((r[0x5D]&255u)<<24u);
            for(unsigned k=0;k<4;++k){ambient_factor[k]=(((ambient>>(k*8u))&255u)*2u+1u);emission[k]=k==3?0u:(r[0x54]>>(k*8u))&255u;}
        }
        const auto lit=[&](unsigned material){
            unsigned out=0;
            for(unsigned k=0;k<4;++k){const unsigned product=(((material>>(k*8u))&255u)*2u+1u)*ambient_factor[k]>>10u;out|=std::min(product+emission[k],255u)<<(k*8u);}
            return out;
        };
        unsigned color_mode=0,const_color=constant_color;
        if(lighting){
            if(lit_vertex)color_mode=color_type==7?4:color_type==4?1:color_type==5?2:3;
            else const_color=lit(constant_color);
        }else if(color_type)color_mode=color_type==7?4:color_type==4?1:color_type==5?2:3;
        const std::array<double,4> const_color_d{double(const_color&255u),double((const_color>>8u)&255u),double((const_color>>16u)&255u),double(const_color>>24u)};
        if(raw){
            auto fetch=[&]<bool ThroughMode,unsigned ColorMode,unsigned UvMode>(){
                // Copy per-draw invariants into locals so the loop does not reload
                // captured references through memory after every vector write.
                const unsigned base_address=state.vertex_address,stride=vertex_stride,count_local=count;
                const unsigned col_offset=color_offset,pos_offset=position_offset,uv_off=uv_offset;
                const unsigned wc=weight_count,wt=weight_type;
                const double us=u_scale,uo=u_offset,vs=v_scale,vo=v_offset,um=u_mult,vm=v_mult;
                const bool lv=lit_vertex;
                const unsigned af[4]{ambient_factor[0],ambient_factor[1],ambient_factor[2],ambient_factor[3]};
                const unsigned em[4]{emission[0],emission[1],emission[2],emission[3]};
                const std::uint8_t* rp=raw;
                const NativeGeometry::DrawTransform* xf=matrices?&*matrices:nullptr;
                auto& out=vertices;
                // Float weights may contain infinities or NaNs even with finite positions.
                bool clips_finite=wc==0 || wt!=3;
                for(unsigned n=0;n<count_local;++n){
                    const auto address=base_address+n*stride;
                    const auto o=static_cast<std::size_t>(address-base_address);
                    Vertex& vertex=out.emplace_back();
                    if constexpr(ColorMode==0)vertex.color=const_color_d;
                    else {
                        const unsigned raw_color=ColorMode==4?read32(rp,o+col_offset):NativeTexture::decode_color(read16(rp,o+col_offset),ColorMode-1u);
                        unsigned color=raw_color;
                        if(lv){
                            unsigned lit=0;
                            for(unsigned k=0;k<4;++k){const unsigned product=(((raw_color>>(k*8u))&255u)*2u+1u)*af[k]>>10u;lit|=std::min(product+em[k],255u)<<(k*8u);}
                            color=lit;
                        }
                        for(unsigned i=0;i<4;++i)vertex.color[i]=(color>>(i*8u))&255u;
                    }
                    if constexpr(ThroughMode){
                        vertex.x=static_cast<std::int16_t>(read16(rp,o+pos_offset))*16;
                        vertex.y=static_cast<std::int16_t>(read16(rp,o+pos_offset+2u))*16;
                        vertex.z=read16(rp,o+pos_offset+4u);
                    }else{
                        const std::uint32_t px=read32(rp,o+pos_offset),py=read32(rp,o+pos_offset+4u),pz=read32(rp,o+pos_offset+8u);
                        const bool input_finite=NativeGeometry::all_finite_f32_bits(px,py,pz);
                        clips_finite=clips_finite & input_finite;
                        std::array<double,4> position{std::bit_cast<float>(px),std::bit_cast<float>(py),std::bit_cast<float>(pz),0.0};
                        if(wc){
                            std::array<double,8> weights;
                            if(wt==1)for(unsigned k=0;k<wc;++k)weights[k]=read8(rp,o+k)/128.0;
                            else if(wt==2)for(unsigned k=0;k<wc;++k)weights[k]=read16(rp,o+k*2u)/32768.0;
                            else for(unsigned k=0;k<wc;++k)weights[k]=std::bit_cast<float>(read32(rp,o+k*4u));
                            const auto weight_span=std::span(weights).first(wc);
                            position=wt==3?xf->skin(position,weight_span):xf->skin_finite(position,weight_span);
                            vertex.clip=xf->transform(position);
                        }else if(input_finite){
                            vertex.clip=xf->transform_finite(position);
                        }else{
                            vertex.clip=xf->transform_fallback(position);
                        }
                    }
                    double u=0.0,v=0.0;std::uint32_t ub=0,vb=0;
                    if constexpr(UvMode==1){u=read8(rp,o+uv_off);v=read8(rp,o+uv_off+1u);}
                    else if constexpr(UvMode==2){u=read16(rp,o+uv_off);v=read16(rp,o+uv_off+2u);}
                    else if constexpr(UvMode==3){
                        ub=read32(rp,o+uv_off);vb=read32(rp,o+uv_off+4u);
                        u=std::bit_cast<float>(ub);v=std::bit_cast<float>(vb);
                        if(!NativeGeometry::all_finite_f32_bits(ub,vb)){
                            if constexpr(!ThroughMode){u=(u*us+uo)*um;v=(v*vs+vo)*vm;}
                            vertex.u=u;vertex.v=v;
                            throw std::runtime_error("Nonfinite GE texture coordinate");
                        }
                    }
                    if constexpr(!ThroughMode){
                        if constexpr(UvMode==1){u/=128.0;v/=128.0;}
                        else if constexpr(UvMode==2){u/=32768.0;v/=32768.0;}
                        u=(u*us+uo)*um;v=(v*vs+vo)*vm;
                        vertex.u=u;vertex.v=v;
                        if(!uv_params_finite && !NativeGeometry::all_finite_f64(u,v))throw std::runtime_error("Nonfinite GE texture coordinate");
#if defined(__ANDROID__) && defined(__aarch64__)
                        if constexpr(UvMode!=0){
                            if(!(std::abs(u)<=1000000.0 && std::abs(v)<=1000000.0))uv_bounded=false;
                        }
#endif
                    }else{
                        vertex.u=u;vertex.v=v;
                        if constexpr(UvMode==3){
                            bounded_through_uv=bounded_through_uv && std::abs(u)<100000.0 && std::abs(v)<100000.0;
                        }
                    }
                }
                if constexpr(!ThroughMode)all_clips_finite=clips_finite;
            };
            const auto with_uv=[&]<bool ThroughMode,unsigned ColorMode>(){
                switch(uv_type){case 0:fetch.template operator()<ThroughMode,ColorMode,0>();break;case 1:fetch.template operator()<ThroughMode,ColorMode,1>();break;case 2:fetch.template operator()<ThroughMode,ColorMode,2>();break;default:fetch.template operator()<ThroughMode,ColorMode,3>();break;}
            };
            const auto with_color=[&]<bool ThroughMode>(){
                switch(color_mode){case 0:with_uv.template operator()<ThroughMode,0>();break;case 1:with_uv.template operator()<ThroughMode,1>();break;case 2:with_uv.template operator()<ThroughMode,2>();break;case 3:with_uv.template operator()<ThroughMode,3>();break;default:with_uv.template operator()<ThroughMode,4>();break;}
            };
            if(through)with_color.template operator()<true>();else with_color.template operator()<false>();
        }else{
            // Checked NativeMemoryView fallback (diagnostic direct_vertex_reads=false).
            all_clips_finite=false;
#if defined(__ANDROID__) && defined(__aarch64__)
            uv_bounded=false;
#endif
            const auto checked8=[&](std::size_t o){return vertex_data->load8(o);};
            const auto checked16=[&](std::size_t o){return vertex_data->load16(o);};
            const auto checked32=[&](std::size_t o){return vertex_data->load32(o);};
            for(unsigned n=0;n<count;++n){
                const auto address=state.vertex_address+n*vertex_stride;
                const auto o=static_cast<std::size_t>(address-state.vertex_address);
                Vertex& vertex=vertices.emplace_back();
                if(color_mode==0)vertex.color=const_color_d;
                else{
                    const unsigned raw_color=color_mode==4?checked32(o+color_offset):NativeTexture::decode_color(checked16(o+color_offset),color_mode-1u);
                    const unsigned color=lit_vertex?lit(raw_color):raw_color;
                    for(unsigned i=0;i<4;++i)vertex.color[i]=(color>>(i*8u))&255u;
                }
                if(through){
                    vertex.x=static_cast<std::int16_t>(checked16(o+position_offset))*16;
                    vertex.y=static_cast<std::int16_t>(checked16(o+position_offset+2u))*16;
                    vertex.z=checked16(o+position_offset+4u);
                }else{
                    std::array<double,4> position{std::bit_cast<float>(checked32(o+position_offset)),std::bit_cast<float>(checked32(o+position_offset+4u)),std::bit_cast<float>(checked32(o+position_offset+8u)),0.0};
                    if(weight_count){
                        std::array<double,8> weights;
                        if(weight_type==1)for(unsigned k=0;k<weight_count;++k)weights[k]=checked8(o+k)/128.0;
                        else if(weight_type==2)for(unsigned k=0;k<weight_count;++k)weights[k]=checked16(o+k*2u)/32768.0;
                        else for(unsigned k=0;k<weight_count;++k)weights[k]=std::bit_cast<float>(checked32(o+k*4u));
                        const auto weight_span=std::span(weights).first(weight_count);
                        position=weight_type==3?matrices->skin(position,weight_span):matrices->skin_finite(position,weight_span);
                    }
                    vertex.clip=matrices->transform(position);
                }
                double u=0.0,v=0.0;
                if(uv_type==1){u=checked8(o+uv_offset);v=checked8(o+uv_offset+1u);}
                else if(uv_type==2){u=checked16(o+uv_offset);v=checked16(o+uv_offset+2u);}
                else if(uv_type==3){u=std::bit_cast<float>(checked32(o+uv_offset));v=std::bit_cast<float>(checked32(o+uv_offset+4u));}
                if(!through){
                    if(uv_type==1){u/=128.0;v/=128.0;}else if(uv_type==2){u/=32768.0;v/=32768.0;}
                    u=(u*u_scale+u_offset)*u_mult;v=(v*v_scale+v_offset)*v_mult;
                }
                vertex.u=u;vertex.v=v;
                if(!NativeGeometry::all_finite_f64(u,v))throw std::runtime_error("Nonfinite GE texture coordinate");
                if(through)bounded_through_uv=bounded_through_uv && std::abs(u)<100000.0 && std::abs(v)<100000.0;
            }
        }
        build_flat_indexed(state,vertices,through,kind,count,geo,all_clips_finite && (!matrices || matrices->matrices_finite()));
        geo.vertex_stride=vertex_stride;geo.bounded_through_uv=bounded_through_uv;geo.ok=true;
        if(!gpu_jobs){geo.expand();return;}
        // GPU jobs: the same triangle setup as the CPU path's prepare_triangle,
        // without its fixed-point form (the backend derives it from each job).
#if defined(__ANDROID__) && defined(__aarch64__)
        build_flat_jobs(state,vertices,geo.indexed,through,textured,geo,uv_bounded);
#else
        build_flat_jobs(state,vertices,geo.indexed,through,textured,geo);
#endif
        return;
    }
    bool draw_flat_triangles(GeState& state,unsigned kind,unsigned count,FlatGeometry* prebuilt=nullptr){
        if(!prebuilt)build_flat_geometry(state,kind,count,gpu_raster_ || frame_stream_,sync_geometry_);
        FlatGeometry& geo=prebuilt?*prebuilt:sync_geometry_;
        if(geo.error)std::rethrow_exception(geo.error);
        if(!geo.ok)return false;
        vertex_projection_evaluations+=geo.projections;nonfinite_triangles+=geo.nonfinite;
        // Every triangle culled or off the scissor: the CPU path applies the
        // same tests, so nothing can be drawn.
        if(geo.jobs_ready && geo.jobs.empty()){state.vertex_address+=count*geo.vertex_stride;++draw_primitives;return true;}
        const auto& r=state.registers;const auto type=r[0x12]&0xFFFFFFu;const bool through=type&0x800000u;
        const bool textured=r[0x1E]&1u,blend=r[0x21]&1u,depth_test_state=r[0x23]&1u;
        const unsigned vertex_stride=geo.vertex_stride;const bool bounded_through_uv=geo.bounded_through_uv;
        using Vertex=GeometryVertex;auto& raster_triangles=geo.triangles;
        const auto alpha_test=r[0xDB]&0xFFFFFFu;
        std::optional<NativeTexture> texture;if(textured)texture.emplace(memory_,state);
        const unsigned format=r[0xD2]&3u,bytes=format==3?4u:2u,stride=r[0x9D]&0x7FCu,zstride=r[0x9F]&0x7FCu;
        const auto frame=0x04000000u|(r[0x9C]&0x1FFFF0u),depth=0x04000000u|(r[0x9E]&0x1FFFF0u);
        const int left=std::max(r[0xD4]&1023u,r[0x15]&1023u),top=std::max((r[0xD4]>>10u)&1023u,(r[0x15]>>10u)&1023u);
        const int right=std::min(r[0xD5]&1023u,r[0x16]&1023u)+1,bottom=std::min((r[0xD5]>>10u)&1023u,(r[0x16]>>10u)&1023u)+1;
        const bool zwrite=depth_test_state && !(r[0xE7]&1u);
        // ALWAYS without writing depth cannot reject or change anything.
        const bool depth_test=depth_test_state && !(!zwrite && (r[0xDE]&7u)==1u);
        const bool early_depth=depth_test && !(r[0x22]&1u);
        if(!stride || right>static_cast<int>(stride) || !memory_.contains(frame,(static_cast<std::size_t>(bottom-1)*stride+right)*bytes))throw std::runtime_error("GE triangle framebuffer outside mapped memory");
        if(depth_test && (!zstride || right>static_cast<int>(zstride) || !memory_.contains(depth,(static_cast<std::size_t>(bottom-1)*zstride+right)*2u)))throw std::runtime_error("GE triangle depth outside mapped memory");
        NativeMemoryView color_buffer(memory_,frame,(static_cast<std::size_t>(bottom-1)*stride+right)*bytes,true);
        NativeMemoryView depth_buffer(memory_,depth,depth_test?(static_cast<std::size_t>(bottom-1)*zstride+right)*2u:0u,true);
        const bool parallel_safe=color_buffer.direct() && (!depth_test || depth_buffer.direct()) && !color_buffer.overlaps(depth_buffer) && (!texture || texture->parallel_safe(color_buffer,depth_buffer));
        if(!gpu_raster_ || !parallel_safe || native_write_watch_enabled())geo.expand();
        if(gpu_batch_open_ && !parallel_safe)flush_gpu_batch(2);
        if(frame_stream_ && !parallel_safe)frame_stream_->reject(frame,"Draw requires direct VRAM feedback or alias semantics");
        const unsigned rgbmask=format==0?0xFFFFu:format==1?0x7FFFu:format==2?0x0FFFu:0xFFFFFFu;
        const unsigned allmask=format==3?0xFFFFFFFFu:0xFFFFu,keep=(allmask^rgbmask)|(pack(r[0xE8]&0xFFFFFFu,format)&rgbmask);
        const auto edge=[](const Vertex& a,const Vertex& b,int x,int y){return static_cast<std::int64_t>(b.x-a.x)*(y-a.y)-static_cast<std::int64_t>(b.y-a.y)*(x-a.x);};
        const auto inclusive=[](const Vertex& a,const Vertex& b){return b.y<a.y || (b.y==a.y && b.x>a.x);};
        // Exact GPU subset: flat constant colors, no sampling/blending/depth.
        // Preserve CPU clipping/projection/culling and commit only on success.
        if(gpu_triangles_ && !gpu_raster_ && !texture && !blend && !depth_test && color_buffer.direct() &&
           !native_write_watch_enabled() && left<right && top<bottom){
            auto& jobs=gpu_triangle_scratch_;jobs.clear();bool eligible=true;
            unsigned roi_left=right,roi_top=bottom,roi_right=left,roi_bottom=top;
            for(auto triangle:raster_triangles){
                auto a=triangle[0],b=triangle[1],c=triangle[2];auto area=edge(a,b,c.x,c.y);
                if(!area || ((r[0x1D]&1u) && ((area>0)!=((r[0x9B]&1u)!=0))))continue;
                if(area<0)std::swap(b,c);
                if(a.color!=b.color || b.color!=c.color){eligible=false;break;}
                for(auto v:{a.x,a.y,b.x,b.y,c.x,c.y})if(v< -8192 || v>8191)eligible=false;
                if(!eligible)break;
                const int x0=std::max(left,static_cast<int>(std::floor(std::min({a.x,b.x,c.x})/16.0))),x1=std::min(right,static_cast<int>(std::ceil(std::max({a.x,b.x,c.x})/16.0)));
                const int y0=std::max(top,static_cast<int>(std::floor(std::min({a.y,b.y,c.y})/16.0))),y1=std::min(bottom,static_cast<int>(std::ceil(std::max({a.y,b.y,c.y})/16.0)));
                if(x0>=x1 || y0>=y1)continue;
                std::uint32_t color=0;for(unsigned i=0;i<4;++i)color|=static_cast<unsigned>(a.color[i])<<(i*8u);
                const auto alpha=color>>24u;
                const bool pass=!(r[0x22]&1u) || compare(alpha_test,alpha&((alpha_test>>16u)&255u),(alpha_test>>8u)&255u);
                jobs.push_back({{a.x,a.y,b.x,b.y,c.x,c.y},pack(color,format),unsigned(inclusive(a,b))|(unsigned(inclusive(b,c))<<1u)|(unsigned(inclusive(c,a))<<2u),unsigned(pass),unsigned(x0),unsigned(y0),unsigned(x1),unsigned(y1),{}});
                roi_left=std::min(roi_left,unsigned(x0));roi_top=std::min(roi_top,unsigned(y0));roi_right=std::max(roi_right,unsigned(x1));roi_bottom=std::max(roi_bottom,unsigned(y1));
            }
            const auto words=static_cast<std::size_t>(bottom-1)*stride+right;
            if(eligible && !jobs.empty() && words*3ull+jobs.size()*16ull<=NativeGpuTriangles::capacity_words){
                if(pending_vram_overlaps(frame,color_buffer.size()))materialize_pending_words_now();
                gpu_color_scratch_.resize(words);color_buffer.read_words(gpu_color_scratch_,bytes);
                const auto result=gpu_triangles_->triangles(gpu_color_scratch_,stride,jobs,roi_left,roi_top,roi_right,roi_bottom,allmask^keep);
                color_buffer.write_words(gpu_color_scratch_,bytes);
                draw_covered_pixels+=result.covered;alpha_rejected_pixels+=result.alpha_rejected;draw_pixels+=result.covered-result.alpha_rejected;
                ++gpu_triangle_primitives;gpu_triangle_pixels+=result.covered-result.alpha_rejected;
                state.vertex_address+=count*vertex_stride;++draw_primitives;return true;
            }
        }
        // Only CPU workers need row bounds. The GPU already has the bounds
        // from the builder and returns after submitting a nonempty job list.
        const bool gpu_jobs=(gpu_raster_ || frame_stream_) && parallel_safe && !native_write_watch_enabled();
        std::uint64_t work_area=0;int work_top=bottom,work_bottom=top;
        if(!(gpu_jobs && gpu_raster_ && !geo.jobs.empty()) && parallel_safe && raster_pool_.lanes()>1 && bottom-top>=32){
            for(const auto& t:raster_triangles){
                const int x0=std::max(left,static_cast<int>(std::floor(std::min({t[0].x,t[1].x,t[2].x})/16.0)));
                const int x1=std::min(right,static_cast<int>(std::ceil(std::max({t[0].x,t[1].x,t[2].x})/16.0)));
                const int y0=std::max(top,static_cast<int>(std::floor(std::min({t[0].y,t[1].y,t[2].y})/16.0)));
                const int y1=std::min(bottom,static_cast<int>(std::ceil(std::max({t[0].y,t[1].y,t[2].y})/16.0)));
                if(x1>x0 && y1>y0){work_area+=static_cast<std::uint64_t>(x1-x0)*(y1-y0);work_top=std::min(work_top,y0);work_bottom=std::max(work_bottom,y1);}
            }
        }
        if(!gpu_raster_ && texture_cache_enabled_ && texture && parallel_safe && work_area>=texture->decoded_texel_count()){
            if(persistent_texture_cache_enabled_){if(texture->prepare_cache(decoded_texture_cache_))++texture_cache_preparations;else ++texture_cache_hits;}
            else {texture->prepare_cache(decoded_texture_scratch_);++texture_cache_preparations;}
        }
        // The GPU path rebuilds the fixed-point form from the job (backend), so it skips it here.
        const auto prepare_triangle=[&](const std::array<Vertex,3>& triangle,PreparedTriangle& prepared,bool cpu_fixed=true){
            auto& a=prepared.vertices[0];auto& b=prepared.vertices[1];auto& c=prepared.vertices[2];prepared.vertices=triangle;
            auto area=edge(a,b,c.x,c.y);if(!area)return false;
            if((r[0x1D]&1u) && ((area>0)!=((r[0x9B]&1u)!=0)))return false;
            if(area<0){std::swap(b,c);area=-area;}prepared.area=area;
            prepared.constant_color=a.color==b.color && b.color==c.color;prepared.constant_depth=a.z==b.z && b.z==c.z;
            prepared.flat_color=0;for(unsigned i=0;i<4;++i)prepared.flat_color|=static_cast<unsigned>(a.color[i])<<(i*8u);
            prepared.linear=false;
            if(textured){
                const double determinant=area/16.0;
                const auto dx=[&](double au,double bu,double cu){return ((bu-au)*(c.y-a.y)-(cu-au)*(b.y-a.y))/determinant;};
                const auto dy=[&](double au,double bu,double cu){return ((b.x-a.x)*(cu-au)-(c.x-a.x)*(bu-au))/determinant;};
                const auto scale=std::max({std::abs(dx(a.u,b.u,c.u)),std::abs(dy(a.u,b.u,c.u)),std::abs(dx(a.v,b.v,c.v)),std::abs(dy(a.v,b.v,c.v))});
                prepared.linear=scale>1.0?(r[0xC6]&1u)!=0:(r[0xC6]&0x100u)!=0;
            }
            prepared.left=std::max(left,static_cast<int>(std::floor(std::min({a.x,b.x,c.x})/16.0)));prepared.right=std::min(right,static_cast<int>(std::ceil(std::max({a.x,b.x,c.x})/16.0)));
            prepared.top=std::max(top,static_cast<int>(std::floor(std::min({a.y,b.y,c.y})/16.0)));prepared.bottom=std::min(bottom,static_cast<int>(std::ceil(std::max({a.y,b.y,c.y})/16.0)));
            prepared.step_a=-static_cast<std::int64_t>(b.y-a.y)*16;prepared.step_b=-static_cast<std::int64_t>(c.y-b.y)*16;prepared.step_c=-static_cast<std::int64_t>(a.y-c.y)*16;
            prepared.include_a=inclusive(a,b);prepared.include_b=inclusive(b,c);prepared.include_c=inclusive(c,a);
            if(prepared.left>=prepared.right || prepared.top>=prepared.bottom)return false;
            if(cpu_fixed){
            std::array<double,24> attributes{};for(unsigned v=0;v<3;++v){const auto& s=prepared.vertices[v];for(unsigned i=0;i<4;++i)attributes[v*8+i]=s.color[i];attributes[v*8+4]=s.u;attributes[v*8+5]=s.v;attributes[v*8+6]=s.q;attributes[v*8+7]=s.z;}
            if(textured)validate_fixed_texture(attributes);
            prepared.fixed=make_fixed_triangle(area,attributes,textured && !through);
            }
            return true;
        };
        if(gpu_jobs){
            if(!geo.jobs_ready)throw std::logic_error("GPU jobs were not built for this draw");
            auto& jobs=geo.jobs;const int x0=geo.x0,y0=geo.y0,x1=geo.x1,y1=geo.y1;
            if(!jobs.empty()){
                const std::array<unsigned,5> identity{stride,zstride,format,frame,depth};
                if(gpu_batch_open_ && gpu_batch_has_draws_ && identity!=gpu_batch_identity_){
                    if(gpu_batch_only_clears_ && !gpu_batch_depth_bytes_ &&
                       identity[0]==gpu_batch_identity_[0] && identity[2]==gpu_batch_identity_[2] && identity[3]==gpu_batch_identity_[3]){
                        gpu_batch_identity_[1]=identity[1];gpu_batch_identity_[4]=identity[4];
                    }else flush_gpu_batch(3);
                }
                if(gpu_raster_){
                    ensure_pending_room(frame,stride);
                    if(!gpu_batch_open_ && (pending_vram_overlaps(frame,color_buffer.size()) || (depth_test && pending_vram_overlaps(depth,depth_buffer.size())))){
                        if(depth_test && pending_vram_overlaps_depth(depth,depth_buffer.size()))lazy_depth_access_seen_.store(true,std::memory_order_relaxed);
                        materialize_pending_words_now();
                    }
                }
                gpu_color_scratch_.resize(color_buffer.size()/bytes);gpu_depth_scratch_.resize(depth_test?depth_buffer.size()/2:0);
                // The open batch (same identity, flushed above otherwise) holds
                // the destination prefix it uploaded and uses only newly
                // extended words. Guest writes into that prefix publish first.
                const bool resident=gpu_raster_ && gpu_batch_open_ && gpu_batch_has_draws_;
                const std::size_t known_colors=resident?gpu_batch_colors_bytes_/bytes:0,known_depths=resident?gpu_batch_depth_bytes_/2u:0;
                color_buffer.read_words(gpu_color_scratch_,bytes,known_colors);
                if(depth_test)depth_buffer.read_words(gpu_depth_scratch_,2,known_depths);
                gpu_resident_words_reused+=std::min(known_colors,gpu_color_scratch_.size())+std::min(known_depths,gpu_depth_scratch_.size());
                gpu_texture_scratch_.clear();std::span<const std::uint32_t> gpu_texels;
                std::uint32_t texture_token=0;
                if(texture && recording_slot_ && recording_slot_->texture_ready){gpu_texels=recording_slot_->texels;texture_token=recording_slot_->token;}
                else if(texture){gpu_texels=texture->decoded_pixels();if(gpu_texels.empty()){std::lock_guard lock(texture_mutex_);if(texture->prepare_cache(gpu_decoded_texture_cache_))++texture_cache_preparations;else ++texture_cache_hits;gpu_texels=texture->decoded_pixels();}texture_token=texture->decoded_token();}
                std::array<std::uint32_t,32> params{};params[7]=stride;params[8]=zstride;params[9]=format;params[10]=keep;
                params[11]=unsigned(textured)|(unsigned(through)<<1)|(unsigned(blend)<<2)|(unsigned(depth_test)<<3)|(unsigned(zwrite)<<4)|(unsigned(early_depth&&depth_test)<<5)|((r[0x22]&1u)<<6);
                params[12]=alpha_test;params[13]=r[0xDE];params[14]=r[0xDF];params[15]=r[0xE0];params[16]=r[0xE1];params[17]=r[0xC9];
                params[18]=texture?texture->width():0;params[19]=texture?texture->height():0;params[20]=r[0xC7];params[21]=x0;params[22]=y0;params[23]=x1;params[24]=y1;params[27]=r[0xCA];params[28]=frame;params[29]=depth;params[30]=texture_token;
                if(frame_stream_)frame_stream_->raster(params,gpu_texels,jobs);
                if(gpu_raster_){
                NativeGpuRasterStats result;
                // 2D draws at internal resolution sample an enlarged copy of their
                // texture once the background upscaler has made it (native_upscale.hpp).
                std::shared_ptr<const std::vector<std::uint32_t>> hires;unsigned hires_factor=0;
                if(textured && texture_token && texture && !gpu_texels.empty()){
                    if(const auto scale=gpu_raster_?gpu_raster_->internal_scale():1u;scale>1u){
                        const auto key=recording_slot_ && recording_slot_->texture_ready?recording_slot_->pack_key:texture->pack_key();
                        if(key.id)hires=TextureMods::instance().enlarged(key,texture->width(),texture->height(),hires_factor);
                        if(!hires && through){
                            hires_factor=scale>=3u?4u:2u;
                            hires=TextureUpscaler::instance().find(texture_token,gpu_texels,texture->width(),texture->height(),hires_factor);
                        }
                    }
                }
                {static const bool trace=std::getenv("KON_UPSCALE_TRACE")!=nullptr; // diagnostic: 2D draws and enlarged-texture use
                 if(trace && textured){static std::uint64_t n[4]{};++n[0];if(through)++n[1];if(through && !texture_token)++n[2];if(hires)++n[3];
                  {static std::set<std::uint64_t> pairs;const auto tex=(r[0xA0]&0xFFFFF0u)|((r[0xA8]<<8u)&0x0F000000u);
                   if(pairs.size()<64 && pairs.insert((std::uint64_t(frame)<<32)|tex).second)std::cout<<"upscale_pair frame="<<std::hex<<frame<<" texture="<<tex<<std::dec<<" size="<<texture->width()<<"x"<<texture->height()<<" through="<<through<<" hires="<<bool(hires)<<'\n';}
                  if(n[0]%5000==0)std::cout<<"upscale_trace textured="<<n[0]<<" through="<<n[1]<<" untokened="<<n[2]<<" hires="<<n[3]<<" scale="<<(gpu_raster_?gpu_raster_->internal_scale():0u)<<'\n';}}
                const auto hand_over=[&]{if(geo.encoded.size()==jobs.size()*kFixedJobWords)gpu_raster_->set_encoded_jobs(geo.encoded);
                    if(hires)gpu_raster_->set_hires_texture(*hires,hires_factor,texture_token);};
#if defined(__ANDROID__) && defined(__aarch64__)
                const auto submit_jobs=[&]{
                    hand_over();
                    return gpu_raster_->raster(gpu_color_scratch_,gpu_depth_scratch_,gpu_texels,jobs,params,&geo.jobs,geo.jobs_prevalidated);
                };
                try{result=submit_jobs();}
#else
                try{hand_over();result=gpu_raster_->raster(gpu_color_scratch_,gpu_depth_scratch_,gpu_texels,jobs,params);}
#endif
                catch(const NativeGpuBatchFull&){
                    // Capacity is known before recording the new draw. Publish
                    // the earlier ordered group, then refresh the starting VRAM
                    // before retrying once; real GPU errors remain fatal.
                    flush_gpu_batch(4);color_buffer.read_words(gpu_color_scratch_,bytes);
                    if(depth_test)depth_buffer.read_words(gpu_depth_scratch_,2);
#if defined(__ANDROID__) && defined(__aarch64__)
                    result=submit_jobs();
#else
                    hand_over();result=gpu_raster_->raster(gpu_color_scratch_,gpu_depth_scratch_,gpu_texels,jobs,params);
#endif
                }
                if(result.deferred){gpu_batch_identity_=identity;gpu_batch_has_draws_=true;gpu_batch_only_clears_=false;
                    if(zwrite){auto& z=gpu_batch_zrect_;z={std::min(z[0],x0),std::min(z[1],y0),std::max(z[2],x1),std::max(z[3],y1)};}gpu_batch_colors_bytes_=std::max(gpu_batch_colors_bytes_,color_buffer.size());gpu_batch_depth_bytes_=std::max(gpu_batch_depth_bytes_,depth_buffer.size());++draw_primitives;state.vertex_address+=count*vertex_stride;return true;}
                color_buffer.write_words(gpu_color_scratch_,bytes);
                depth_buffer.write_words(gpu_depth_scratch_,2);
                draw_covered_pixels+=result.covered;alpha_rejected_pixels+=result.alpha;depth_rejected_pixels+=result.depth;draw_pixels+=result.drawn;
                ++gpu_raster_primitives;gpu_raster_pixels+=result.drawn;++draw_primitives;state.vertex_address+=count*vertex_stride;return true;
                }
            }
        }
        if(pending_vram_overlaps(frame,color_buffer.size()) || (depth_test && pending_vram_overlaps(depth,depth_buffer.size()))){
            if(depth_test && pending_vram_overlaps_depth(depth,depth_buffer.size()))lazy_depth_access_seen_.store(true,std::memory_order_relaxed);
            materialize_pending_words_now();
        }
        struct alignas(64) Stats {std::uint64_t covered=0,alpha=0,depth=0,drawn=0;};std::array<Stats,16> stats{};
        const bool parallel_draw=work_area>=parallel_threshold_;
        const bool use_prepared=prepared_raster_enabled_ || (parallel_draw && raster_triangles.size()>=2u);
        if(use_prepared){
            auto& prepared=prepared_triangle_scratch_;prepared.clear();prepared.reserve(raster_triangles.size());
            for(const auto& triangle:raster_triangles){prepared.emplace_back();if(!prepare_triangle(triangle,prepared.back()))prepared.pop_back();}
        }
        const auto rasterize=[&]<bool FastShading,bool BoundedThroughUV>(const PreparedTriangle& prepared,int strip_top,int strip_bottom,Stats& result){
            const auto& a=prepared.vertices[0];const auto& b=prepared.vertices[1];const auto& c=prepared.vertices[2];
            const auto area=prepared.area;const auto constant_color=prepared.constant_color,constant_depth=prepared.constant_depth,linear=prepared.linear;
            const auto flat_color=prepared.flat_color;const auto& fixed=prepared.fixed;const int x0=prepared.left,x1=prepared.right,y0=std::max(strip_top,prepared.top),y1=std::min(strip_bottom,prepared.bottom);
            const auto step_a=prepared.step_a,step_b=prepared.step_b,step_c=prepared.step_c;const bool include_a=prepared.include_a,include_b=prepared.include_b,include_c=prepared.include_c;
            for(int y=y0;y<y1;++y){
                auto ea=edge(a,b,16*x0+8,16*y+8),eb=edge(b,c,16*x0+8,16*y+8),ec=edge(c,a,16*x0+8,16*y+8);
                // Integer edge increments preserve the exact coverage and weights;
                // shader arithmetic and texture quantization remain unchanged.
                for(int x=x0;x<x1;++x,ea+=step_a,eb+=step_b,ec+=step_c){
                if(ea<0 || eb<0 || ec<0 || (!ea&&!include_a) || (!eb&&!include_b) || (!ec&&!include_c))continue;
                ++result.covered;
                // Integer interpolation shared bit-for-bit with the GPU shader.
                const auto weights=fixed_weights(eb,ec,fixed.inverse);
                const auto z=static_cast<std::uint16_t>(constant_depth?fixed.z0:fixed_depth(fixed,weights));
                const auto zoffset=(static_cast<unsigned>(y)*zstride+x)*2u;
                // With alpha testing disabled, rejected depth cannot affect
                // color/stencil/depth or diagnostics. Avoid its texture work.
                if(early_depth && !compare(r[0xDE],z,depth_buffer.load16(zoffset))){++result.depth;continue;}
                std::uint32_t color=flat_color;if(!constant_color)color=fixed_color(fixed,weights);
                if(texture){int ux,vy;fixed_uv(fixed,weights,!through,ux,vy);color=texture->template combine<FastShading>(color,texture->sample_fixed(ux,vy,linear));}
                const auto alpha=color>>24u;
                if((r[0x22]&1u) && !compare(alpha_test,alpha&((alpha_test>>16u)&255u),(alpha_test>>8u)&255u)){++result.alpha;continue;}
                if(depth_test && !early_depth && !compare(r[0xDE],z,depth_buffer.load16(zoffset))){++result.depth;continue;}
                const auto offset=(static_cast<unsigned>(y)*stride+x)*bytes;const auto old=bytes==4?color_buffer.load32(offset):color_buffer.load16(offset);
                if(blend){if constexpr(FastShading)color=NativeBlend::apply(r[0xDF]&0xFFFFFFu,color,unpack(old,format),r[0xE0],r[0xE1]);else color=NativeBlend::apply_generic(r[0xDF]&0xFFFFFFu,color,unpack(old,format),r[0xE0],r[0xE1]);}
                const auto value=(old&keep)|(pack(color,format)&~keep);
                if(bytes==4)color_buffer.store32(offset,value);else color_buffer.store16(offset,static_cast<std::uint16_t>(value));
                if(zwrite)depth_buffer.store16(zoffset,z);++result.drawn;
                }
            }
        };
        // Through-mode attributes are finite and bounded before drawing. Their
        // covered barycentric interpolation is convex with Q=1, so the checked
        // texture-coordinate range cannot be exceeded. Projected/extreme UV
        // draws retain per-sample diagnostics.
        const auto raster_one=[&](const PreparedTriangle& triangle,int strip_top,int strip_bottom,Stats& result){
            if(fast_blend_enabled_){
                if(through && bounded_through_uv)rasterize.template operator()<true,true>(triangle,strip_top,strip_bottom,result);
                else rasterize.template operator()<true,false>(triangle,strip_top,strip_bottom,result);
            }else rasterize.template operator()<false,false>(triangle,strip_top,strip_bottom,result);
        };
        const auto draw_rows=[&](int strip_top,int strip_bottom,Stats& result){
            if(use_prepared){for(const auto& triangle:prepared_triangle_scratch_)if(triangle.top<strip_bottom && triangle.bottom>strip_top)raster_one(triangle,strip_top,strip_bottom,result);}
            else {for(const auto& triangle:raster_triangles){PreparedTriangle prepared;if(prepare_triangle(triangle,prepared))raster_one(prepared,strip_top,strip_bottom,result);}}
        };
        if(parallel_draw){
            const auto lanes=raster_pool_.lanes();
            const auto first_row=balanced_rows_?work_top:top,last_row=balanced_rows_?work_bottom:bottom;
            // Partition only rows intersecting the validated geometry. Workers
            // still shade disjoint rows in original primitive order; the old
            // screen-wide partition remains available for exact A/B tests.
            raster_pool_.run([&](unsigned id){draw_rows(first_row+(last_row-first_row)*id/lanes,first_row+(last_row-first_row)*(id+1)/lanes,stats[id]);});
        }else draw_rows(top,bottom,stats[0]);
        for(const auto& result:stats){draw_covered_pixels+=result.covered;alpha_rejected_pixels+=result.alpha;depth_rejected_pixels+=result.depth;draw_pixels+=result.drawn;}
        state.vertex_address+=count*vertex_stride;++draw_primitives;return true;
    }
    static std::uint32_t pack(std::uint32_t color,unsigned format){
        const auto r=color&255u,g=(color>>8u)&255u,b=(color>>16u)&255u,a=color>>24u;
        if(format==0)return (r>>3u)|((g>>2u)<<5u)|((b>>3u)<<11u);
        if(format==1)return (r>>3u)|((g>>3u)<<5u)|((b>>3u)<<10u)|((a>>7u)<<15u);
        if(format==2)return (r>>4u)|((g>>4u)<<4u)|((b>>4u)<<8u)|((a>>4u)<<12u);
        return color;
    }
};
}

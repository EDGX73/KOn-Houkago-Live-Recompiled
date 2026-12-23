#include "platform/library.hpp"
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include "native_vulkan_clear.hpp"
#include "native_vulkan_storage.hpp"
#include "native_bytes.hpp"
#include "native_gpu_selection.hpp"
#include "native_fixed_raster.hpp"
#include "native_gpu_clear_shader.hpp"
#include "native_gpu_triangle_shader.hpp"
#include "native_gpu_raster_shader.hpp"
#include "native_vulkan_graphics.hpp"
#include <algorithm>
#include <atomic>
#include <optional>
#include <unordered_map>
#include <cmath>
#include <iostream>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>
#include <limits>
#ifdef __ANDROID__
#include <android/log.h>
#endif
namespace kon {
namespace {
std::filesystem::path& vk_pipeline_cache_file(){static std::filesystem::path p;return p;}
void checked(VkResult result,const char* operation){
    if(result!=VK_SUCCESS)throw std::runtime_error(std::string(operation)+" VkResult="+std::to_string(result));
}
}
struct NativeVulkanClear::Impl {
    // Storage is persistent, but host data is copied before every submission:
    // compiled game code can write VRAM directly between native draw calls.
    // The device-local buffer ends at the planes. The presentation kernel
    // writes directly to a separate range of the coherent host buffer.
    using Layout=vulkan_storage::Layout;
#ifdef __ANDROID__
    static constexpr Layout layout{true};
#else
    static constexpr Layout layout{false};
#endif
    static constexpr unsigned kSlotWords=Layout::slot_words,kTextureBase=Layout::texture_base,kTextureWords=layout.texture_words;
    static constexpr unsigned kMaxScale=Layout::max_scale,kPlaneWords=Layout::plane_words,kPlanes=Layout::planes,kPlaneBase=layout.plane_base;
    static constexpr unsigned kImages=Layout::images,kBgraBase=layout.raster_words,capacity=layout.host_words;
    static constexpr unsigned kBindings=3;
    struct Plane {std::uint32_t key=0;unsigned stride=0,width=0,rows=0,shown=kImages;std::vector<std::uint32_t> snapshot;std::uint64_t used=0;bool valid=false;
        // The frame to show: host samples in `shown` (when `sampled`), a GPU image, or both.
        bool sampled=false;NativePresentImage direct;
        // Lazy resolve.comp state: original words are still only in the GPU image.
        bool words_pending=false,depth_discarded=false;
        std::uint32_t pending_addr=0;unsigned pending_stride=0,pending_zstride=0,pending_format=0,pending_partner=0;
        std::size_t pending_words_count=0;std::array<unsigned,4> pending_rect{};};
    std::array<Plane,kPlanes> planes{};std::array<std::atomic<int>,kImages> plane_readers{};std::uint64_t plane_clock=0;unsigned scale=1;
    unsigned free_image()const{
        // Never time out and overwrite a deferred presentation. If all slots
        // are held, this batch can still publish its original framebuffer.
        std::array<bool,kImages> reserved{};
        for(const auto& plane:planes)if(plane.valid && plane.shown<kImages)reserved[plane.shown]=true;
        if(batch_inflight && flight.color_plane>=0 && flight.image<kImages)reserved[flight.image]=true;
        for(unsigned i=0;i<kImages;++i)if(!reserved[i] && !plane_readers[i].load(std::memory_order_acquire))return i;
        return kImages;
    }
    std::array<std::atomic<std::uint32_t>,2> display_addresses{};std::atomic<unsigned> display_next{0};
    static unsigned plane_base(unsigned plane){return kPlaneBase+plane*kPlaneWords;}
    bool displayed(std::uint32_t address)const{const auto a=address&0x1FFFFFF0u;for(const auto& d:display_addresses)if((d.load(std::memory_order_relaxed)&0x1FFFFFF0u)==a && a)return true;return false;}
    unsigned acquire_plane(std::uint32_t key,unsigned stride){
        for(unsigned n=0;n<kPlanes;++n)if(planes[n].key==key && planes[n].stride==stride){planes[n].used=++plane_clock;return n;}
        int oldest=-1;
        for(unsigned n=0;n<kPlanes;++n){
            if(batch_inflight && (int(n)==flight.color_plane || int(n)==flight.depth_plane))continue;
            if(planes[n].words_pending)continue;
            if(oldest<0 || planes[n].used<planes[unsigned(oldest)].used)oldest=int(n);
        }
        const unsigned chosen=oldest>=0?unsigned(oldest):0u;
        auto& p=planes[chosen];p.key=key;p.stride=stride;p.width=p.rows=0;p.shown=kImages;p.snapshot.clear();p.valid=p.sampled=false;p.direct={};
        p.words_pending=p.depth_discarded=false;p.pending_addr=0;p.pending_stride=p.pending_zstride=p.pending_format=p.pending_partner=0;p.pending_words_count=0;p.pending_rect={};
        p.used=++plane_clock;return chosen;
    }
    platform::DynamicLibrary loader;
    VkInstance instance=nullptr;VkDevice device=nullptr;VkQueue queue=nullptr;
#if defined(__ANDROID__) || defined(_WIN32)
    NativeVulkanShare window_share;std::mutex queue_mutex; // the window presenter uses the same queue
    VkResult submit_queue(const VkSubmitInfo& submit,VkFence done){std::lock_guard lock(queue_mutex);return vkQueueSubmit(queue,1,&submit,done);}
#else
    VkResult submit_queue(const VkSubmitInfo& submit,VkFence done){return vkQueueSubmit(queue,1,&submit,done);}
#endif
    VkBuffer buffer=nullptr,raster_buffer=nullptr;VkDeviceMemory memory=nullptr,raster_memory=nullptr;
    VkCommandPool pool=nullptr;VkCommandBuffer command=nullptr;VkFence fence=nullptr;
    VkShaderModule raster_shader=nullptr,raster_fast_shader=nullptr;
    VkPipeline raster_pipeline=nullptr,raster_blocks_pipeline=nullptr,raster_samples_pipeline=nullptr,raster_blocks3_pipeline=nullptr;
    std::array<VkPipeline,14> fast_pipelines{};
    VkPipelineCache pipeline_cache=VK_NULL_HANDLE;
    std::uint64_t completed_raster=0;bool precise_raster=false,fast_raster=false,uma_shared=false;
    VkShaderModule triangle_shader=nullptr;VkPipeline triangle_pipeline=nullptr;std::uint64_t completed_triangles=0;
    VkShaderModule shader=nullptr;VkDescriptorSetLayout descriptor_layout=nullptr;
    VkPipelineLayout pipeline_layout=nullptr;VkPipeline pipeline=nullptr;
    VkDescriptorPool descriptor_pool=nullptr;VkDescriptorSet descriptor_set=nullptr,raster_set=nullptr;
    bool batch_active=false,batch_recording=false;std::span<const std::uint32_t> encoded_jobs;
    std::span<const std::uint32_t> hires_texels;unsigned hires_scale=0;std::uint32_t hires_token=0; // next raster() only
    // Two batch slots split the staging and device buffers: the next batch is
    // recorded into one while the GPU still shades the previous one.
    unsigned batch_slot=0,batch_color=64,batch_depth=1024u*1024u+64,batch_start=2u*1024u*1024u+64,batch_end=kSlotWords;
    void use_slot(unsigned slot){const unsigned base=slot*kSlotWords;batch_slot=slot;batch_color=base+64;batch_depth=base+1024u*1024u+64;batch_start=base+2u*1024u*1024u+64;batch_end=base+kSlotWords;}
    std::array<VkCommandPool,2> batch_pools{};std::array<VkCommandBuffer,2> batch_commands{};std::array<VkFence,2> batch_fences{};
    unsigned batch_cursor=2u*1024u*1024u+64,batch_colors=0,batch_depths=0;
    bool batch_color_upload_skipped=false,batch_depth_upload_skipped=false;
    unsigned batch_color_skip_begin=0,batch_color_skip_end=0,batch_depth_skip_begin=0,batch_depth_skip_end=0;
    std::uint32_t batch_color_fill_word=0,batch_depth_fill_word=0;
    void reset_skip_uploads(){
        batch_color_upload_skipped=batch_depth_upload_skipped=false;
        batch_color_skip_begin=batch_color_skip_end=batch_depth_skip_begin=batch_depth_skip_end=0;
        batch_color_fill_word=batch_depth_fill_word=0;
    }
    void materialize_skipped_color(){
        if(!batch_color_upload_skipped)return;
        if(batch_color_skip_end>batch_color_skip_begin){
            std::fill_n(static_cast<std::uint32_t*>(mapped)+batch_color+batch_color_skip_begin,
                        batch_color_skip_end-batch_color_skip_begin,batch_color_fill_word);
        }
        batch_color_upload_skipped=false;batch_color_skip_begin=batch_color_skip_end=0;
    }
    void materialize_skipped_depth(){
        if(!batch_depth_upload_skipped)return;
        if(batch_depth_skip_end>batch_depth_skip_begin){
            std::fill_n(static_cast<std::uint32_t*>(mapped)+batch_depth+batch_depth_skip_begin,
                        batch_depth_skip_end-batch_depth_skip_begin,batch_depth_fill_word);
        }
        batch_depth_upload_skipped=false;batch_depth_skip_begin=batch_depth_skip_end=0;
    }
    struct BatchPacket {unsigned header,stats;};std::vector<BatchPacket> batch_packets;
    // Persistent GPU textures, keyed by decode token (equal tokens mean equal
    // pixels). A texture is uploaded once and later batches only reference it.
    // A ring allocator never reuses words that the batch being recorded or the
    // one in flight may still read (or whose upload is still pending).
    // Its words stay in staging as long as its entry. Only compute batches
    // read them on the device: the first one that uses a texture copies it
    // there (on_device), hardware batches never do.
    struct TextureEntry {unsigned offset=0,size=0;std::uint64_t used=0;bool on_device=false;};
    std::unordered_map<std::uint32_t,TextureEntry> texture_cache;unsigned texture_head=0;
    struct TextureUse {std::uint32_t token=0,offset=0;std::uint64_t previous=0;};
    std::vector<TextureUse> texture_uses; // cache hits of the draw being recorded
    void rollback_texture_uses(){
        for(auto it=texture_uses.rbegin();it!=texture_uses.rend();++it){
            if(const auto found=texture_cache.find(it->token);found!=texture_cache.end() && found->second.offset==it->offset && found->second.used==recording_generation)
                found->second.used=it->previous;
        }
        texture_uses.clear();
    }
    std::uint64_t batch_generation=0,recording_generation=0;
    std::uint64_t texture_cache_hits=0,texture_cache_uploads=0;
    unsigned cached_texture(std::span<const std::uint32_t> texture,std::uint32_t token){
        if(!token || texture.empty() || texture.size()>kTextureWords/4u)return 0;
        if(const auto found=texture_cache.find(token);found!=texture_cache.end() && found->second.size==texture.size()){
            if(found->second.used!=recording_generation){texture_uses.push_back({token,found->second.offset,found->second.used});found->second.used=recording_generation;}
            ++texture_cache_hits;return found->second.offset;}
        const auto busy=[&](const TextureEntry& e){return e.used==recording_generation || (batch_inflight && e.used==flight.generation);};
        const unsigned size=static_cast<unsigned>((texture.size()+1u)&~std::size_t(1));
        // A busy allocation at the cursor used to block every later texture
        // until that same allocation became idle, even with ample room left.
        // Skip live intervals, wrap once and keep both generations protected.
        if(const auto old=texture_cache.find(token);old!=texture_cache.end() && busy(old->second))return 0;
        unsigned first=kTextureBase+texture_head;
        bool wrapped=false;
        for(;;){
            if(first+size>kTextureBase+kTextureWords){
                if(wrapped)return 0;
                first=kTextureBase;wrapped=true;
            }
            unsigned next=first;
            for(const auto& [key,e]:texture_cache)
                if(e.offset<first+size && first<e.offset+e.size && busy(e))
                    next=std::max(next,(e.offset+e.size+1u)&~1u);
            if(next==first)break;
            first=next;
        }
        texture_head=first-kTextureBase;
        const unsigned last=first+size;
        std::erase_if(texture_cache,[&](const auto& item){const auto& e=item.second;return e.offset<last && first<e.offset+e.size;});
        texture_cache.erase(token);
        std::memcpy(static_cast<std::uint32_t*>(mapped)+first,texture.data(),texture.size_bytes());
        texture_cache[token]={first,static_cast<unsigned>(texture.size()),recording_generation};texture_head+=size;++texture_cache_uploads;
        return first;
    }
    struct Flight {std::uint64_t generation=0,touched=0;unsigned samples=1,scale=1,image=0,slot=0,color=0,depth=0,colors=0,depths=0;int color_plane=-1,depth_plane=-1;std::vector<BatchPacket> packets;std::array<std::uint32_t,32> parameters{};bool sampled=false;NativePresentImage direct;
        bool words_pending=false,depth_discarded=false,color_dirty=true,depth_dirty=true,color_cleared=false,depth_cleared=false,color_upload_skipped=false,depth_upload_skipped=false;std::array<unsigned,4> rect{};} flight;
    NativeVulkanClear* owner=nullptr;
    std::uint64_t resolve_materialized_count=0;
    struct BatchTexture {unsigned offset,size;std::uintptr_t source;std::uint32_t token;};std::vector<BatchTexture> batch_textures;
    std::vector<unsigned> bin_fill,bin_bounds,bin_indices; // reused per-draw tile lists
    // Whole-batch tile entries: absolute tile, draw header, job word offset.
    static constexpr unsigned kBatchColumns=128;
    // Before each batch's tile table (4x): original color base and stride,
    // depth base and stride, then one bit per absolute 16x16 tile (up to 64
    // tile rows) for color and for depth that the guest or the CPU changed.
    static constexpr unsigned kDirtyBits=kBatchColumns*64u/32u,kDirtyWords=4u+2u*kDirtyBits;
    static constexpr unsigned kMaxSegments=16u,kTableWordsMax=2u*kBatchColumns*64u;
    struct BatchEntry {unsigned tile,header,job,segment;};
    std::vector<BatchEntry> batch_entries;std::size_t batch_entry_count=0;
    // Draws given to the hardware rasterizer: their packets and tile entries
    // are made only if the batch ends up in the compute path (bin_batch).
#if defined(__ANDROID__) && defined(__aarch64__)
    // Owned draws keep their jobs in deferred_pool[DeferredDraw index];
    // clears and calls without an owner still copy into deferred_jobs.
    struct DeferredDraw {unsigned header,segment;std::size_t first,count;bool owned=false;};
    std::vector<DeferredDraw> deferred_draws;std::vector<NativeGpuRasterTriangle> deferred_jobs;
    // Recycled per-DeferredDraw job buffers. Swapping returns an empty
    // recycled vector to the renderer so its next geometry build reuses the
    // capacity; retained capacity between batches is bounded by the budget.
    static constexpr std::size_t kDeferredPoolBudget=8u*1024u*1024u,kDeferredPoolSlots=4096u;
    // Small owners (PendingDraw::local) keep the copy instead of receiving a
    // much larger recycled slot capacity that would then escape the budget.
    static constexpr std::size_t kDeferredSmallOwnerJobs=8u,kDeferredSmallOwnerSlack=16u;
    std::vector<std::vector<NativeGpuRasterTriangle>> deferred_pool;
    void trim_deferred_pool(){
        std::size_t remaining=kDeferredPoolBudget;
        for(auto& slot:deferred_pool){
            slot.clear();
            const auto bytes=slot.capacity()*sizeof(NativeGpuRasterTriangle);
            if(bytes>remaining)std::vector<NativeGpuRasterTriangle>().swap(slot);
            else remaining-=bytes;
        }
        while(!deferred_pool.empty() && deferred_pool.back().capacity()==0)deferred_pool.pop_back();
    }
    void reset_deferred(){
        if(deferred_draws.empty())return;
        deferred_draws.clear();deferred_jobs.clear();
        trim_deferred_pool();
    }
#else
    struct DeferredDraw {unsigned header,segment;std::size_t first,count;};
    std::vector<DeferredDraw> deferred_draws;std::vector<NativeGpuRasterTriangle> deferred_jobs;
#endif
    std::atomic<bool> hardware_draws{false};
    std::array<unsigned,kMaxSegments> segment_class{};std::array<std::array<unsigned,4>,kMaxSegments> segment_rect{};
    unsigned batch_segments=0,current_segment=0,batch_jobs_total=0;bool batch_segments_capped=false;
    unsigned batch_left=0,batch_top=0,batch_right=0,batch_bottom=0;
    // Draw classes for the fast 4x pass: 0 = through 2D, 1 = projected 3D,
    // 2 = projected 3D with late depth test + alpha test + depth write and a
    // hires texture (blend 0x32), 3 = generic fallback, 4 = like 2 with blend
    // 0xA2 (the additive 3D layers in songs), 5 = like 0 with blend 0xA2,
    // 6 = like 2 with fixed-factor blend 0xAA (the stacked layers in songs),
    // 8 = projected additive 0xA2, 9 = untextured through 2D blend 0x32.
    static unsigned classify_raster(const std::array<std::uint32_t,32>& in){
        const unsigned rf=in[11],blend=in[14]&0xFFFFFFu;
        if(in[9]!=0u || in[10]!=0u || (in[17]&0x1FFFFu)!=0x100u)return 3u;
        if((rf&4u)==0u)return 3u;
        const bool textured=(rf&1u)!=0u;
        const bool through=(rf&2u)!=0u;
        const bool depth_enabled=(rf&8u)!=0u;
        const bool depth_always=!depth_enabled || ((in[13]&7u)==1u);
        if(!textured){
            if(blend==0x32u && through && depth_always)return 9u; // untextured 2D through
            return 3u;
        }
        if(in[26]==0u)return 3u; // optimized kernels require the enlarged/supplied texture path
        if(blend==0xA2u){
            if(rf==0x5du)return 4u;
            if(through && depth_always)return 5u; // 2D through additive
            if(!through && depth_always)return 8u; // projected additive
            return 3u;
        }
        if(blend==0xAAu){
            if(rf==0x5du)return 6u;
            return 3u;
        }
        if(blend!=0x32u)return 3u;
        if(rf==0x5du)return 2u;
        if(through && depth_always)return 0u; // 2D through (depth ALWAYS or disabled)
        if(!through)return 1u; // projected 3D
        return 3u;
    }
    std::uint64_t raster_dispatches=0,raster_barriers=0;bool batch_inflight=false;
    // Per-batch GPU timestamps: upload, shading and readback (nanoseconds).
    std::array<std::uint64_t,3> split_ns{};std::uint64_t split_batches=0;
    // Optional profiling of individual enlarged dispatches. Only read stamps
    // actually written: clipped segments do not emit a dispatch or a query.
    const bool profile_modes=std::getenv("KON_GPU_MODES")!=nullptr;
    unsigned query_stride()const{return 6u+(profile_modes?kMaxSegments:0u);}
    std::array<unsigned,kMaxSegments> flight_modes{};
    unsigned flight_mode_count=0,mode_batches=0;
    std::array<std::uint64_t,14> mode_ns{},mode_calls{};
    VkQueryPool raster_queries=nullptr;std::uint64_t tile_job_pixels=0,raster_upload_ns=0,raster_shade_ns=0,raster_readback_ns=0;
    std::array<std::uint32_t,32> batch_parameters{};
    std::vector<std::uint32_t> cached_raster_colors,cached_raster_depths,cached_raster_texture;
    unsigned cached_depth_offset=0,cached_texture_offset=0;bool colors_valid=false,depths_valid=false,texture_valid=false;
    void* mapped=nullptr;std::string name,selector;std::uint64_t completed=0;
    bool measure=false,prefer_cached_reads=true;Timings times;VkQueryPool query_pool=nullptr;
    unsigned timestamp_bits=0,allocation_flags=0;float timestamp_period=0;
#define FN(n) PFN_##n n=nullptr
    FN(vkDestroyInstance);FN(vkDestroyDevice);FN(vkDeviceWaitIdle);
    FN(vkDestroyBuffer);FN(vkFreeMemory);FN(vkDestroyCommandPool);
    FN(vkDestroyFence);FN(vkUnmapMemory);FN(vkDestroyShaderModule);
    FN(vkDestroyDescriptorSetLayout);FN(vkDestroyPipelineLayout);
    FN(vkDestroyPipeline);FN(vkDestroyDescriptorPool);
    FN(vkCreateShaderModule);FN(vkCreateComputePipelines);
    FN(vkCreatePipelineCache);FN(vkDestroyPipelineCache);FN(vkGetPipelineCacheData);
    FN(vkResetCommandPool);FN(vkResetFences);FN(vkBeginCommandBuffer);
    FN(vkCmdPipelineBarrier);FN(vkCmdBindPipeline);FN(vkCmdBindDescriptorSets);
    FN(vkCmdCopyBuffer);FN(vkCmdPushConstants);FN(vkCmdDispatch);FN(vkEndCommandBuffer);
    FN(vkQueueSubmit);FN(vkWaitForFences);FN(vkGetFenceStatus);
    FN(vkCreateQueryPool);FN(vkDestroyQueryPool);FN(vkCmdResetQueryPool);FN(vkCmdWriteTimestamp);FN(vkGetQueryPoolResults);
#undef FN
    ~Impl(){
        if(device){
            if(vkDeviceWaitIdle)vkDeviceWaitIdle(device);
            save_new_pipelines();graphics.reset();
            // A frame still held somewhere keeps its pool, but not the images.
            for(const auto& held:present_pools)if(const auto images=held.lock())images->close();
            if(query_pool && vkDestroyQueryPool)vkDestroyQueryPool(device,query_pool,nullptr);
            if(raster_queries && vkDestroyQueryPool)vkDestroyQueryPool(device,raster_queries,nullptr);
            if(mapped && vkUnmapMemory)vkUnmapMemory(device,memory);
            if(fence && vkDestroyFence)vkDestroyFence(device,fence,nullptr);
            for(auto f:batch_fences)if(f && vkDestroyFence)vkDestroyFence(device,f,nullptr);
            for(auto p:batch_pools)if(p && vkDestroyCommandPool)vkDestroyCommandPool(device,p,nullptr);
            if(pool && vkDestroyCommandPool)vkDestroyCommandPool(device,pool,nullptr);
            if(descriptor_pool && vkDestroyDescriptorPool)vkDestroyDescriptorPool(device,descriptor_pool,nullptr);
            if(raster_pipeline && vkDestroyPipeline)vkDestroyPipeline(device,raster_pipeline,nullptr);
            if(raster_blocks_pipeline && vkDestroyPipeline)vkDestroyPipeline(device,raster_blocks_pipeline,nullptr);
            if(raster_samples_pipeline && vkDestroyPipeline)vkDestroyPipeline(device,raster_samples_pipeline,nullptr);
            if(raster_blocks3_pipeline && vkDestroyPipeline)vkDestroyPipeline(device,raster_blocks3_pipeline,nullptr);
            for(auto p:fast_pipelines)if(p && vkDestroyPipeline)vkDestroyPipeline(device,p,nullptr);
            if(raster_shader && vkDestroyShaderModule)vkDestroyShaderModule(device,raster_shader,nullptr);
            if(raster_fast_shader && vkDestroyShaderModule)vkDestroyShaderModule(device,raster_fast_shader,nullptr);
            if(triangle_pipeline && vkDestroyPipeline)vkDestroyPipeline(device,triangle_pipeline,nullptr);
            if(triangle_shader && vkDestroyShaderModule)vkDestroyShaderModule(device,triangle_shader,nullptr);
            if(pipeline && vkDestroyPipeline)vkDestroyPipeline(device,pipeline,nullptr);
            if(pipeline_cache && vkDestroyPipelineCache)vkDestroyPipelineCache(device,pipeline_cache,nullptr);
            if(pipeline_layout && vkDestroyPipelineLayout)vkDestroyPipelineLayout(device,pipeline_layout,nullptr);
            if(descriptor_layout && vkDestroyDescriptorSetLayout)vkDestroyDescriptorSetLayout(device,descriptor_layout,nullptr);
            if(shader && vkDestroyShaderModule)vkDestroyShaderModule(device,shader,nullptr);
            if(raster_buffer && raster_buffer!=buffer && vkDestroyBuffer)vkDestroyBuffer(device,raster_buffer,nullptr);
            if(raster_memory && vkFreeMemory)vkFreeMemory(device,raster_memory,nullptr);
            if(buffer && vkDestroyBuffer)vkDestroyBuffer(device,buffer,nullptr);
            if(memory && vkFreeMemory)vkFreeMemory(device,memory,nullptr);
            if(vkDestroyDevice)vkDestroyDevice(device,nullptr);
        }
        if(instance && vkDestroyInstance)vkDestroyInstance(instance,nullptr);
        loader.close();
    }
    void load_pipeline_cache(){
        if(!vkCreatePipelineCache)return;
        std::vector<char> bytes;
        const auto& path=vk_pipeline_cache_file();
        if(!path.empty()){
            std::ifstream in(path,std::ios::binary|std::ios::ate);
            if(in){
                const auto size=in.tellg();
                if(size>0 && size<(32ll<<20)){bytes.resize(static_cast<std::size_t>(size));in.seekg(0);if(!in.read(bytes.data(),size))bytes.clear();}
            }
        }
        VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        info.initialDataSize=bytes.size();info.pInitialData=bytes.empty()?nullptr:bytes.data();
        if(vkCreatePipelineCache(device,&info,nullptr,&pipeline_cache)!=VK_SUCCESS)pipeline_cache=VK_NULL_HANDLE;
    }
    void save_pipeline_cache(){
        if(!pipeline_cache || !vkGetPipelineCacheData)return;
        const auto& path=vk_pipeline_cache_file();
        if(path.empty())return;
        std::size_t size=0;
        if(vkGetPipelineCacheData(device,pipeline_cache,&size,nullptr)!=VK_SUCCESS || !size || size>(32u<<20))return;
        std::vector<char> bytes(size);
        if(vkGetPipelineCacheData(device,pipeline_cache,&size,bytes.data())!=VK_SUCCESS || !size)return;
        std::error_code ec;
        if(!path.parent_path().empty())std::filesystem::create_directories(path.parent_path(),ec);
        auto tmp=path;tmp+=".tmp";
        {std::ofstream out(tmp,std::ios::binary|std::ios::trunc);if(!out)return;out.write(bytes.data(),static_cast<std::streamsize>(size));out.flush();if(!out)return;}
        std::filesystem::rename(tmp,path,ec);
    }
    VkPipeline create_compute(VkShaderModule module,const std::uint32_t* spec_value,const char* what){
        const auto t0=std::chrono::steady_clock::now();
        VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        info.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        info.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;info.stage.module=module;info.stage.pName="main";
        info.layout=pipeline_layout;
        const VkSpecializationMapEntry entry_map{0,0,4};
        VkSpecializationInfo special{1,&entry_map,4,spec_value};
        if(spec_value)info.stage.pSpecializationInfo=&special;
        VkPipeline created=VK_NULL_HANDLE;
        checked(vkCreateComputePipelines(device,pipeline_cache,1,&info,nullptr,&created),what);
        save_pipeline_cache();
#ifdef __ANDROID__
        const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count();
        __android_log_print(ANDROID_LOG_INFO,"kon","vk_pipeline %s compiled in %lld ms",what,static_cast<long long>(ms));
#else
        (void)t0;
#endif
        return created;
    }
    VkPipeline ensure_clear_pipeline(){
        if(pipeline)return pipeline;
        if(!shader){VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};info.codeSize=sizeof(native_clear_shader);info.pCode=native_clear_shader;checked(vkCreateShaderModule(device,&info,nullptr,&shader),"Create embedded own clear shader");}
        pipeline=create_compute(shader,nullptr,"Compile persistent GPU clear pipeline");
        return pipeline;
    }
    VkPipeline ensure_triangle_pipeline(){
        if(triangle_pipeline)return triangle_pipeline;
        if(!triangle_shader){VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};info.codeSize=sizeof(native_triangle_shader);info.pCode=native_triangle_shader;checked(vkCreateShaderModule(device,&info,nullptr,&triangle_shader),"Create own flat triangle shader");}
        triangle_pipeline=create_compute(triangle_shader,nullptr,"Compile native flat triangle pipeline");
        return triangle_pipeline;
    }
    VkPipeline ensure_raster_exact_pipeline(unsigned variant=0){
        if(!precise_raster)throw std::runtime_error("Exact native raster needs Vulkan shaderInt64 support");
        if(!raster_shader){VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};info.codeSize=sizeof(native_raster_shader);info.pCode=native_raster_shader;checked(vkCreateShaderModule(device,&info,nullptr,&raster_shader),"Create embedded own raster shader");}
        if(variant==0){if(!raster_pipeline)raster_pipeline=create_compute(raster_shader,nullptr,"Create exact ordered raster pipeline");return raster_pipeline;}
        if(variant==1){if(!raster_blocks_pipeline){const std::uint32_t v=1;raster_blocks_pipeline=create_compute(raster_shader,&v,"Create 4x block raster pipeline");}return raster_blocks_pipeline;}
        if(variant==2){if(!raster_samples_pipeline){const std::uint32_t v=2;raster_samples_pipeline=create_compute(raster_shader,&v,"Create per-sample enlarged raster pipeline");}return raster_samples_pipeline;}
        if(!raster_blocks3_pipeline){const std::uint32_t v=3;raster_blocks3_pipeline=create_compute(raster_shader,&v,"Create 3x block raster pipeline");}
        return raster_blocks3_pipeline;
    }
    VkPipeline ensure_raster_fast_pipeline(unsigned mode){
        if(fast_pipelines[mode])return fast_pipelines[mode];
        if(!raster_fast_shader){VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};info.codeSize=sizeof(native_raster_fast_shader);info.pCode=native_raster_fast_shader;checked(vkCreateShaderModule(device,&info,nullptr,&raster_fast_shader),"Create embedded fast raster shader");}
        static constexpr const char* kNames[14]={"fast_1x","fast_hires","fast_blocks4","fast_blocks3","fast_util","fast_blocks2","fast_blocks4_2d","fast_blocks4_3d","fast_blocks4_3d_late","fast_blocks4_3d_late_a2","fast_blocks4_2d_a2","fast_blocks4_3d_late_aa","fast_blocks4_3d_a2","fast_blocks4_2d_flat"};
        const std::uint32_t v=mode;
        fast_pipelines[mode]=create_compute(raster_fast_shader,&v,kNames[mode]);
        return fast_pipelines[mode];
    }
    void initialize(){
        loader=platform::open_vulkan_loader();
        if(!loader)throw std::runtime_error("System Vulkan loader is unavailable for --vulkan-clear");
        const auto get_instance=loader.symbol<PFN_vkGetInstanceProcAddr>("vkGetInstanceProcAddr");
        if(!get_instance)throw std::runtime_error("Missing Vulkan loader entry point");
        const auto entry=[&](const char* symbol){auto result=get_instance(instance,symbol);if(!result)throw std::runtime_error(std::string("Missing Vulkan entry ")+symbol);return result;};
        const auto create_instance=reinterpret_cast<PFN_vkCreateInstance>(entry("vkCreateInstance"));
        VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};application.pApplicationName="K-On native clear backend";
        // Ask for 1.1 only when the loader has it: Properties2 is core there. On
        // 1.0 the driver entry behind the loader trampoline is null (SIGSEGV).
        std::uint32_t instance_api=VK_API_VERSION_1_0;
        if(auto enumerate_version=reinterpret_cast<PFN_vkEnumerateInstanceVersion>(get_instance(nullptr,"vkEnumerateInstanceVersion"))){std::uint32_t available=VK_API_VERSION_1_0;if(enumerate_version(&available)==VK_SUCCESS && available>=VK_API_VERSION_1_1)instance_api=VK_API_VERSION_1_1;}
        application.apiVersion=instance_api;
        VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};instance_info.pApplicationInfo=&application;
#if defined(__ANDROID__) || defined(_WIN32)
        // For a presenter on this device (share()); all else works without them.
#ifdef __ANDROID__
        const std::array<const char*,2> window_extensions{"VK_KHR_surface","VK_KHR_android_surface"};bool window_support=false;
#else
        const std::array<const char*,2> window_extensions{"VK_KHR_surface","VK_KHR_win32_surface"};bool window_support=false;
#endif
        {
            const auto list=reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(entry("vkEnumerateInstanceExtensionProperties"));
            std::uint32_t n=0;list(nullptr,&n,nullptr);std::vector<VkExtensionProperties> found(n);list(nullptr,&n,found.data());
            window_support=std::all_of(window_extensions.begin(),window_extensions.end(),[&](const char* wanted){return std::any_of(found.begin(),found.end(),[&](const auto& e){return !std::strcmp(e.extensionName,wanted);});});
            if(window_support){instance_info.enabledExtensionCount=window_extensions.size();instance_info.ppEnabledExtensionNames=window_extensions.data();}
        }
#endif
        checked(create_instance(&instance_info,nullptr,&instance),"Create native clear instance");
        vkDestroyInstance=reinterpret_cast<PFN_vkDestroyInstance>(entry("vkDestroyInstance"));
        const auto enumerate=reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(entry("vkEnumeratePhysicalDevices"));
        const auto properties=reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(entry("vkGetPhysicalDeviceProperties"));
        const auto families=reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(entry("vkGetPhysicalDeviceQueueFamilyProperties"));
        unsigned count=0;checked(enumerate(instance,&count,nullptr),"Enumerate clear adapters");
        std::vector<VkPhysicalDevice> physical(count);if(!count)throw std::runtime_error("No Vulkan adapter");
        checked(enumerate(instance,&count,physical.data()),"Read clear adapters");
        bool graphics_queue=false;unsigned selected=~0u,queue_family=~0u;VkPhysicalDeviceProperties selected_properties{};
        for(unsigned n=0;n<count;++n){
            VkPhysicalDeviceProperties props{};properties(physical[n],&props);
            if(!native_gpu_matches(n,props.vendorID,props.deviceType,props.deviceName,selector))continue;
            unsigned queue_count=0;families(physical[n],&queue_count,nullptr);
            std::vector<VkQueueFamilyProperties> queues(queue_count);families(physical[n],&queue_count,queues.data());
            for(unsigned q=0;q<queue_count;++q)if(queues[q].queueCount && (queues[q].queueFlags&VK_QUEUE_COMPUTE_BIT)){
                if(selected==~0u || (props.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU && selected_properties.deviceType!=VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)){
                    selected=n;queue_family=q;selected_properties=props;timestamp_bits=queues[q].timestampValidBits;graphics_queue=(queues[q].queueFlags&VK_QUEUE_GRAPHICS_BIT)!=0;
                }
                break;
            }
        }
        if(selected==~0u)throw std::runtime_error("No Vulkan compute adapter matches requested selector: "+selector);
        const auto& limits=selected_properties.limits;
        const std::uint64_t host_offset=std::uint64_t(kBgraBase)*4u;
        std::uint64_t max_allocation=0;std::string allocation_source="unavailable";
        auto get2=(instance_api>=VK_API_VERSION_1_1 && selected_properties.apiVersion>=VK_API_VERSION_1_1)?reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(get_instance(instance,"vkGetPhysicalDeviceProperties2")):nullptr;
        if(get2){
            VkPhysicalDeviceMaintenance3Properties maintenance{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES};
            VkPhysicalDeviceProperties2 properties2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};properties2.pNext=&maintenance;
            get2(physical[selected],&properties2);max_allocation=maintenance.maxMemoryAllocationSize;allocation_source="maintenance3";
        }else allocation_source="unavailable";
        const bool host_aligned=limits.minStorageBufferOffsetAlignment==0u || host_offset%limits.minStorageBufferOffsetAlignment==0u;
        const bool allocation_ok=max_allocation==0u || max_allocation>=std::uint64_t(capacity)*4u;
        const bool fits=host_aligned && allocation_ok
            && limits.maxStorageBufferRange>=kon::vulkan_storage::kChunkBytes
            && limits.maxPerStageDescriptorStorageBuffers>=kBindings
            && limits.maxComputeWorkGroupInvocations>=64u
            && limits.maxComputeWorkGroupSize[0]>=64u
            && limits.maxComputeWorkGroupCount[0]>=(1024u*1024u+63u)/64u
            && limits.maxPushConstantsSize>=48u;
        std::cout<<"native_vulkan_limits fit="<<(fits?1:0)<<" instance_api="<<VK_VERSION_MAJOR(instance_api)<<"."<<VK_VERSION_MINOR(instance_api)<<" device_api="<<VK_VERSION_MAJOR(selected_properties.apiVersion)<<"."<<VK_VERSION_MINOR(selected_properties.apiVersion)
                 <<" storage_bytes="<<std::uint64_t(capacity)*4u<<" chunk_bytes="<<kon::vulkan_storage::kChunkBytes
                 <<" maxStorageBufferRange="<<limits.maxStorageBufferRange
                 <<" storage_buffers="<<kBindings<<" maxPerStageDescriptorStorageBuffers="<<limits.maxPerStageDescriptorStorageBuffers
                 <<" host_offset="<<host_offset<<" minStorageBufferOffsetAlignment="<<limits.minStorageBufferOffsetAlignment<<" host_aligned="<<(host_aligned?1:0)
                 <<" maxMemoryAllocationSize="<<max_allocation<<" allocation_source="<<allocation_source<<" allocation_ok="<<(allocation_ok?1:0)
                 <<" maxComputeWorkGroupInvocations="<<limits.maxComputeWorkGroupInvocations<<" maxComputeWorkGroupSize0="<<limits.maxComputeWorkGroupSize[0]
                 <<" maxComputeWorkGroupCount0="<<limits.maxComputeWorkGroupCount[0]<<" maxPushConstantsSize="<<limits.maxPushConstantsSize<<'\n'<<std::flush;
        if(!fits)throw std::runtime_error("Vulkan adapter cannot support bounded clear kernel: chunk "+std::to_string(kon::vulkan_storage::kChunkBytes)+" B maxStorageBufferRange "+std::to_string(limits.maxStorageBufferRange)+", storage buffers "+std::to_string(kBindings)+" max "+std::to_string(limits.maxPerStageDescriptorStorageBuffers)+", host offset "+std::to_string(host_offset)+" alignment "+std::to_string(limits.minStorageBufferOffsetAlignment)+", maxMemoryAllocationSize "+std::to_string(max_allocation)+" ("+allocation_source+"), storage "+std::to_string(std::uint64_t(capacity)*4u)+" B");
        name=selected_properties.deviceName;timestamp_period=selected_properties.limits.timestampPeriod;
        const float priority=1;VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};queue_info.queueFamilyIndex=queue_family;queue_info.queueCount=1;queue_info.pQueuePriorities=&priority;
        VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};device_info.queueCreateInfoCount=1;device_info.pQueueCreateInfos=&queue_info;
        VkPhysicalDeviceFeatures available{},enabled{};
        reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures>(entry("vkGetPhysicalDeviceFeatures"))(physical[selected],&available);
        precise_raster=available.shaderInt64; // integer interpolation: no Float64 needed
        if(precise_raster)enabled.shaderInt64=VK_TRUE;
        device_info.pEnabledFeatures=&enabled;
        // Diagnostic (KON_SHADER_INFO): the AMD driver's register and scratch use of the raster shader.
        const char* amd_info_name=VK_AMD_SHADER_INFO_EXTENSION_NAME;bool amd_info=false;
        if(std::getenv("KON_SHADER_INFO")){
            const auto enumerate=reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(entry("vkEnumerateDeviceExtensionProperties"));
            std::uint32_t count=0;enumerate(physical[selected],nullptr,&count,nullptr);std::vector<VkExtensionProperties> extensions(count);enumerate(physical[selected],nullptr,&count,extensions.data());
            for(const auto& e:extensions)if(std::string(e.extensionName)==amd_info_name)amd_info=true;
            if(amd_info){device_info.enabledExtensionCount=1;device_info.ppEnabledExtensionNames=&amd_info_name;}else std::cout<<"shader_info unavailable"<<std::endl;
        }
#if defined(__ANDROID__) || defined(_WIN32)
        const char* const swapchain_name=VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        if(window_support && graphics_queue && !amd_info){
            const auto list=reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(entry("vkEnumerateDeviceExtensionProperties"));
            std::uint32_t n=0;list(physical[selected],nullptr,&n,nullptr);std::vector<VkExtensionProperties> found(n);list(physical[selected],nullptr,&n,found.data());
            window_support=std::any_of(found.begin(),found.end(),[&](const auto& e){return !std::strcmp(e.extensionName,swapchain_name);});
            if(window_support){device_info.enabledExtensionCount=1;device_info.ppEnabledExtensionNames=&swapchain_name;}
        }else window_support=false;
#endif
        const auto create_device=reinterpret_cast<PFN_vkCreateDevice>(entry("vkCreateDevice"));
        checked(create_device(physical[selected],&device_info,nullptr,&device),"Create persistent clear device");
        const auto get_device=reinterpret_cast<PFN_vkGetDeviceProcAddr>(entry("vkGetDeviceProcAddr"));
        const auto device_entry=[&](const char* symbol){auto result=get_device(device,symbol);if(!result)throw std::runtime_error(std::string("Missing Vulkan device entry ")+symbol);return result;};
#define LOAD(n) n=reinterpret_cast<PFN_##n>(device_entry(#n))
        LOAD(vkDestroyDevice);LOAD(vkDeviceWaitIdle);LOAD(vkDestroyBuffer);LOAD(vkFreeMemory);LOAD(vkDestroyCommandPool);LOAD(vkDestroyFence);LOAD(vkUnmapMemory);LOAD(vkDestroyShaderModule);LOAD(vkDestroyDescriptorSetLayout);LOAD(vkDestroyPipelineLayout);LOAD(vkDestroyPipeline);LOAD(vkDestroyDescriptorPool);
        LOAD(vkCreateShaderModule);LOAD(vkCreateComputePipelines);
        LOAD(vkCreatePipelineCache);LOAD(vkDestroyPipelineCache);LOAD(vkGetPipelineCacheData);
        LOAD(vkResetCommandPool);LOAD(vkResetFences);LOAD(vkBeginCommandBuffer);LOAD(vkCmdPipelineBarrier);LOAD(vkCmdBindPipeline);LOAD(vkCmdBindDescriptorSets);LOAD(vkCmdCopyBuffer);LOAD(vkCmdPushConstants);LOAD(vkCmdDispatch);LOAD(vkEndCommandBuffer);LOAD(vkQueueSubmit);LOAD(vkWaitForFences);LOAD(vkGetFenceStatus);
        LOAD(vkCreateQueryPool);LOAD(vkDestroyQueryPool);LOAD(vkCmdResetQueryPool);LOAD(vkCmdWriteTimestamp);LOAD(vkGetQueryPoolResults);
#undef LOAD
#define LOCAL(n) const auto n=reinterpret_cast<PFN_##n>(device_entry(#n))
        LOCAL(vkGetDeviceQueue);LOCAL(vkCreateBuffer);LOCAL(vkGetBufferMemoryRequirements);LOCAL(vkAllocateMemory);LOCAL(vkBindBufferMemory);LOCAL(vkCreateDescriptorSetLayout);LOCAL(vkCreatePipelineLayout);LOCAL(vkCreateDescriptorPool);LOCAL(vkAllocateDescriptorSets);LOCAL(vkUpdateDescriptorSets);LOCAL(vkCreateCommandPool);LOCAL(vkAllocateCommandBuffers);LOCAL(vkCreateFence);LOCAL(vkMapMemory);
#undef LOCAL
        vkGetDeviceQueue(device,queue_family,0,&queue);
#if defined(__ANDROID__) || defined(_WIN32)
        if(window_support)window_share={instance,physical[selected],device,queue,nullptr,nullptr,queue_family,reinterpret_cast<void*>(get_instance),&queue_mutex,nullptr};
#endif
        VkBufferCreateInfo buffer_info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};buffer_info.size=capacity*4u;buffer_info.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;buffer_info.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        checked(vkCreateBuffer(device,&buffer_info,nullptr,&buffer),"Create persistent clear storage");
        VkMemoryRequirements requirements{};vkGetBufferMemoryRequirements(device,buffer,&requirements);
        VkPhysicalDeviceMemoryProperties memory_properties{};reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(entry("vkGetPhysicalDeviceMemoryProperties"))(physical[selected],&memory_properties);
        unsigned memory_type=~0u;
        for(unsigned n=0;n<memory_properties.memoryTypeCount;++n){
            const auto flags=memory_properties.memoryTypes[n].propertyFlags;
            if(!(requirements.memoryTypeBits&(1u<<n)) || (flags&(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))!=(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))continue;
            // Both upload and completed readback use this mapping. An uncached
            // CPU read can dominate the native draw even when GPU work is fast.
            const bool preferred=((flags&VK_MEMORY_PROPERTY_HOST_CACHED_BIT)!=0)==prefer_cached_reads;
            const bool selected_preferred=memory_type!=~0u && (((memory_properties.memoryTypes[memory_type].propertyFlags&VK_MEMORY_PROPERTY_HOST_CACHED_BIT)!=0)==prefer_cached_reads);
            if(memory_type==~0u || (preferred && !selected_preferred))memory_type=n;
        }
        if(memory_type==~0u)throw std::runtime_error("No coherent clear buffer memory");
        allocation_flags=memory_properties.memoryTypes[memory_type].propertyFlags;
#ifdef __ANDROID__
        {
            std::string mtypes;
            for(unsigned n=0;n<memory_properties.memoryTypeCount;++n){
                char buf[32];std::snprintf(buf,sizeof(buf),"%u:0x%x ",n,memory_properties.memoryTypes[n].propertyFlags);
                mtypes+=buf;
            }
            __android_log_print(ANDROID_LOG_INFO,"kon","vk_init adapter=%s api=%u.%u int64=%d maxSBO=%u tsBits=%u chosenMem=%u(0x%x) types=[%s]",
                name.c_str(),VK_VERSION_MAJOR(selected_properties.apiVersion),VK_VERSION_MINOR(selected_properties.apiVersion),
                precise_raster?1:0,limits.maxStorageBufferRange,timestamp_bits,memory_type,allocation_flags,mtypes.c_str());
        }
#endif
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=requirements.size;allocation.memoryTypeIndex=memory_type;
        checked(vkAllocateMemory(device,&allocation,nullptr,&memory),"Allocate persistent clear storage");checked(vkBindBufferMemory(device,buffer,memory,0),"Bind persistent clear storage");
#ifdef __ANDROID__
        // Prefer pure DEVICE_LOCAL (0x1) for GPU raster/planes/textures on mobile
        // SoCs like Adreno so 2x planes (>L2) avoid coherent CPU-bus snooping.
        const bool prefer_uma=((allocation_flags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)!=0) && std::getenv("KON_UMA_ZERO_COPY")!=nullptr;
#else
        const bool prefer_uma=false;
#endif
        uma_shared=prefer_uma;
        unsigned chosen_gpu_type=~0u;
        if(uma_shared){
            raster_buffer=buffer;
            chosen_gpu_type=memory_type;
        }else{
            buffer_info.size=VkDeviceSize(layout.raster_words)*4u;
            checked(vkCreateBuffer(device,&buffer_info,nullptr,&raster_buffer),"Create device-local raster storage");
            VkMemoryRequirements gpu_requirements{};vkGetBufferMemoryRequirements(device,raster_buffer,&gpu_requirements);
            // Prefer pure DEVICE_LOCAL (without HOST_VISIBLE) so the GPU uses full device caching.
            unsigned gpu_type=~0u;
            for(unsigned n=0;n<memory_properties.memoryTypeCount;++n){
                const auto f=memory_properties.memoryTypes[n].propertyFlags;
                if((gpu_requirements.memoryTypeBits&(1u<<n)) && (f&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)){
                    if(gpu_type==~0u || ((f&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)==0 && (memory_properties.memoryTypes[gpu_type].propertyFlags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)!=0))
                        gpu_type=n;
                }
            }
            if(gpu_type==~0u)throw std::runtime_error("No device-local raster memory");
            VkMemoryAllocateInfo gpu_allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};gpu_allocation.allocationSize=gpu_requirements.size;gpu_allocation.memoryTypeIndex=gpu_type;
            const VkResult alloc_res=vkAllocateMemory(device,&gpu_allocation,nullptr,&raster_memory);
            if(alloc_res!=VK_SUCCESS && (allocation_flags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)){
                vkDestroyBuffer(device,raster_buffer,nullptr);
                raster_buffer=buffer;raster_memory=nullptr;uma_shared=true;chosen_gpu_type=memory_type;
            }else{
                checked(alloc_res,"Allocate device-local raster memory");
                checked(vkBindBufferMemory(device,raster_buffer,raster_memory,0),"Bind device-local raster storage");
                chosen_gpu_type=gpu_type;
            }
        }
#ifdef __ANDROID__
        __android_log_print(ANDROID_LOG_INFO,"kon","vk_mem uma=%d stageMem=%u(0x%x) gpuMem=%u(0x%x)",
            uma_shared?1:0,memory_type,allocation_flags,chosen_gpu_type,
            chosen_gpu_type<memory_properties.memoryTypeCount?memory_properties.memoryTypes[chosen_gpu_type].propertyFlags:0u);
#endif
        graphics_context.physical=physical[selected];graphics_context.device=device;graphics_context.host=buffer;graphics_context.planes=raster_buffer;
        graphics_context.memory=memory_properties;graphics_context.limits=limits;graphics_context.plane_base=kPlaneBase;graphics_context.scanout_base=kBgraBase;graphics_context.get_device=get_device;
        graphics_context.format_properties=reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties>(entry("vkGetPhysicalDeviceFormatProperties"));
        graphics_unsupported=NativeVulkanGraphics::unsupported(graphics_context,graphics_queue);
        if(graphics_unsupported)std::cout<<"native_vulkan_graphics unsupported="<<graphics_unsupported<<'\n';
        std::cout<<"native_vulkan_storage host_bytes="<<VkDeviceSize(capacity)*4u
                 <<" device_bytes="<<(uma_shared?0:VkDeviceSize(layout.raster_words)*4u)<<" images="<<kImages<<'\n';
        std::array<VkDescriptorSetLayoutBinding,kBindings> bindings{};for(unsigned n=0;n<kBindings;++n){bindings[n].binding=n;bindings[n].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;bindings[n].descriptorCount=1;bindings[n].stageFlags=VK_SHADER_STAGE_COMPUTE_BIT;}
        VkDescriptorSetLayoutCreateInfo descriptor_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};descriptor_info.bindingCount=kBindings;descriptor_info.pBindings=bindings.data();
        checked(vkCreateDescriptorSetLayout(device,&descriptor_info,nullptr,&descriptor_layout),"Create clear binding layout");
        VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT,0,48};VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};layout_info.setLayoutCount=1;layout_info.pSetLayouts=&descriptor_layout;layout_info.pushConstantRangeCount=1;layout_info.pPushConstantRanges=&push;
        checked(vkCreatePipelineLayout(device,&layout_info,nullptr,&pipeline_layout),"Create clear parameter layout");
        load_pipeline_cache();
        if(!precise_raster)fast_raster=true;
        if(amd_info && precise_raster){
            const auto p0=ensure_raster_exact_pipeline(0),p1=ensure_raster_exact_pipeline(1);
            const auto info=reinterpret_cast<PFN_vkGetShaderInfoAMD>(device_entry("vkGetShaderInfoAMD"));
            for(const auto pipe:{p0,p1}){VkShaderStatisticsInfoAMD stats{};std::size_t size=sizeof(stats);
                if(info(device,pipe,VK_SHADER_STAGE_COMPUTE_BIT,VK_SHADER_INFO_TYPE_STATISTICS_AMD,&size,&stats)==VK_SUCCESS)
                    std::cout<<(pipe==p0?"shader_info raster vgprs=":"shader_info blocks vgprs=")<<stats.resourceUsage.numUsedVgprs<<"/"<<stats.numAvailableVgprs<<" sgprs="<<stats.resourceUsage.numUsedSgprs<<"/"<<stats.numAvailableSgprs<<" lds="<<stats.resourceUsage.ldsUsageSizeInBytes<<" scratch="<<stats.resourceUsage.scratchMemUsageInBytes<<" physical_vgprs="<<stats.numPhysicalVgprs<<std::endl;}
        }
        constexpr unsigned descriptor_sets=2;
        VkDescriptorPoolSize descriptor_size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            static_cast<std::uint32_t>(bindings.size())*descriptor_sets};
        VkDescriptorPoolCreateInfo descriptor_pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};descriptor_pool_info.maxSets=descriptor_sets;descriptor_pool_info.poolSizeCount=1;descriptor_pool_info.pPoolSizes=&descriptor_size;
        checked(vkCreateDescriptorPool(device,&descriptor_pool_info,nullptr,&descriptor_pool),"Create persistent clear descriptor pool");
        VkDescriptorSetAllocateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};set_info.descriptorPool=descriptor_pool;set_info.descriptorSetCount=1;set_info.pSetLayouts=&descriptor_layout;
        checked(vkAllocateDescriptorSets(device,&set_info,&descriptor_set),"Allocate persistent clear descriptor");
        const auto bind=[&](VkDescriptorSet set,VkBuffer working){
            const std::array<VkDescriptorBufferInfo,kBindings> buffers{{
                {working,0,vulkan_storage::kChunkBytes},
                {working,vulkan_storage::kChunkBytes,VkDeviceSize(vulkan_storage::chunk_words(layout.raster_words,1))*4u},
                {buffer,VkDeviceSize(kBgraBase)*4u,VkDeviceSize(Layout::scanout_words)*4u}}};
            std::array<VkWriteDescriptorSet,kBindings> writes{};
            for(unsigned n=0;n<kBindings;++n){writes[n]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};writes[n].dstSet=set;writes[n].dstBinding=n;writes[n].descriptorCount=1;writes[n].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;writes[n].pBufferInfo=&buffers[n];}
            vkUpdateDescriptorSets(device,kBindings,writes.data(),0,nullptr);
        };
        bind(descriptor_set,buffer);
        checked(vkAllocateDescriptorSets(device,&set_info,&raster_set),"Allocate raster descriptor");
        bind(raster_set,raster_buffer);
        VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pool_info.queueFamilyIndex=queue_family;
        checked(vkCreateCommandPool(device,&pool_info,nullptr,&pool),"Create persistent clear command pool");
        VkCommandBufferAllocateInfo command_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};command_info.commandPool=pool;command_info.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;command_info.commandBufferCount=1;
        checked(vkAllocateCommandBuffers(device,&command_info,&command),"Allocate persistent clear command");
        VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};checked(vkCreateFence(device,&fence_info,nullptr,&fence),"Create persistent clear fence");
        for(unsigned slot=0;slot<2;++slot){
            checked(vkCreateCommandPool(device,&pool_info,nullptr,&batch_pools[slot]),"Create raster batch command pool");
            command_info.commandPool=batch_pools[slot];checked(vkAllocateCommandBuffers(device,&command_info,&batch_commands[slot]),"Allocate raster batch command");
            checked(vkCreateFence(device,&fence_info,nullptr,&batch_fences[slot]),"Create raster batch fence");
        }
        checked(vkMapMemory(device,memory,0,capacity*4u,0,&mapped),"Map persistent coherent clear storage");
        if(measure && timestamp_bits){
            VkQueryPoolCreateInfo query_info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};query_info.queryType=VK_QUERY_TYPE_TIMESTAMP;query_info.queryCount=2;
            checked(vkCreateQueryPool(device,&query_info,nullptr,&query_pool),"Create diagnostic GPU timestamps");
        }
        if(timestamp_bits){
            VkQueryPoolCreateInfo query_info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};query_info.queryType=VK_QUERY_TYPE_TIMESTAMP;query_info.queryCount=2*query_stride();
            checked(vkCreateQueryPool(device,&query_info,nullptr,&raster_queries),"Create raster batch GPU timestamps");
        }
    }
    void clear(std::span<std::uint32_t> pixels,unsigned stride,std::span<const NativeGpuClearRectangle> rectangles){
        if(pixels.empty() || pixels.size()>vulkan_storage::kChunkWords || !stride || stride>2044u)throw std::runtime_error("Invalid GPU clear storage range");
        for(const auto& r:rectangles){
            if(r.left>r.right || r.top>r.bottom || r.right>stride || r.bottom>1024u || (r.left<r.right && r.top<r.bottom && (static_cast<std::uint64_t>(r.bottom-1u)*stride+r.right)>pixels.size()))throw std::runtime_error("GPU clear rectangle exceeds validated storage");
        }
        if(rectangles.empty())return;
        if(batch_inflight)throw std::runtime_error("GPU staging is owned by a submitted batch");
        checked(vkResetCommandPool(device,pool,0),"Reset completed clear commands");
        checked(vkResetFences(device,1,&fence),"Reset completed clear fence");
        auto point=measure?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
        const auto account=[&](std::uint64_t& total){if(measure){const auto now=std::chrono::steady_clock::now();total+=std::chrono::duration_cast<std::chrono::nanoseconds>(now-point).count();point=now;}};
        const auto bytes=pixels.size_bytes();std::memcpy(mapped,pixels.data(),bytes);account(times.upload_ns);
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        checked(vkBeginCommandBuffer(command,&begin),"Begin persistent GPU clear");
        if(query_pool){vkCmdResetQueryPool(command,query_pool,0,2);vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,query_pool,0);}
        VkMemoryBarrier upload{VK_STRUCTURE_TYPE_MEMORY_BARRIER};upload.srcAccessMask=VK_ACCESS_HOST_WRITE_BIT;upload.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&upload,0,nullptr,0,nullptr);
        vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,ensure_clear_pipeline());vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline_layout,0,1,&descriptor_set,0,nullptr);
        for(const auto& r:rectangles){
            const std::array<unsigned,8> parameters{static_cast<unsigned>(pixels.size()),stride,r.left,r.top,r.right,r.bottom,r.color,r.mask};
            vkCmdPushConstants(command,pipeline_layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(parameters),parameters.data());vkCmdDispatch(command,(r.right-r.left+63u)/64u,r.bottom-r.top,1);
            VkMemoryBarrier order{VK_STRUCTURE_TYPE_MEMORY_BARRIER};order.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;order.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&order,0,nullptr,0,nullptr);
        }
        VkMemoryBarrier readback{VK_STRUCTURE_TYPE_MEMORY_BARRIER};readback.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;readback.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&readback,0,nullptr,0,nullptr);
        if(query_pool)vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,query_pool,1);
        checked(vkEndCommandBuffer(command),"Finish persistent GPU clear");account(times.record_ns);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        checked(submit_queue(submit,fence),"Submit persistent GPU clear");account(times.submit_ns);
        checked(vkWaitForFences(device,1,&fence,VK_TRUE,5000000000ull),"Wait persistent GPU clear completion");account(times.wait_ns);
        std::memcpy(pixels.data(),mapped,bytes);account(times.download_ns);++completed;
        if(query_pool){
            std::array<std::uint64_t,2> values{};checked(vkGetQueryPoolResults(device,query_pool,0,2,sizeof(values),values.data(),sizeof(std::uint64_t),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT),"Read completed GPU timestamp queries");
            const auto wrap=timestamp_bits==64?~std::uint64_t{}:((std::uint64_t{1}<<timestamp_bits)-1u);
            times.gpu_elapsed_ns+=static_cast<std::uint64_t>(static_cast<double>((values[1]-values[0])&wrap)*timestamp_period);++times.timestamp_samples;
        }
    }

    void begin_batch(){if(batch_active || batch_recording)throw std::runtime_error("Nested GPU raster batch");use_slot(batch_inflight?1u-flight.slot:0u);recording_generation=++batch_generation;
        if(owner)(void)owner->take_clear_hint();
        texture_uses.clear();reset_skip_uploads();batch_active=true;batch_entry_count=0;
#if defined(__ANDROID__) && defined(__aarch64__)
        reset_deferred();
#else
        deferred_draws.clear();deferred_jobs.clear();
#endif
        batch_cursor=batch_start;batch_colors=batch_depths=0;batch_jobs_total=0;batch_packets.clear();batch_textures.clear();batch_entries.clear();batch_segments=0;current_segment=0;batch_segments_capped=false;segment_class.fill(3u);for(auto& r:segment_rect)r={1024u,1024u,0u,0u};if(auto* g=graphics_backend())g->begin(batch_slot);else if(graphics)graphics->reject("switching");}
    void add_tile_entries(std::span<const NativeGpuRasterTriangle> jobs,unsigned header,unsigned first_job,unsigned segment){
        static const bool clip_tiles=std::getenv("KON_CLIP_TILES")!=nullptr;
        for(unsigned n=0;n<jobs.size();++n){
            const auto& b=jobs[n].state;const unsigned job=first_job+n*kFixedJobWords;
            const auto& xy=jobs[n].xy;
            const auto first=batch_entries.size();
            for(unsigned ty=b[1]/16;ty<=(b[3]-1)/16;++ty)for(unsigned tx=b[0]/16;tx<=(b[2]-1)/16;++tx){
                // The maximum of a linear edge equation is at a corner.
                // Expand by a pixel for floating-point edge setup and keep
                // one entry even for clipped triangles (dirty-plane setup).
                if(clip_tiles && scale==4 && batch_entries.size()!=first){
                    bool outside=false;
                    for(unsigned i=0;i<6;i+=2){
                        const unsigned j=(i+2)%6;
                        const std::int64_t dx=xy[j]-xy[i],dy=xy[j+1]-xy[i+1];
                        const int x=int(tx)*256+(dy<0?272:-16);
                        const int y=int(ty)*256+(dx>0?272:-16);
                        if(dx*(y-xy[i+1])<dy*(x-xy[i])){outside=true;break;}
                    }
                    if(outside)continue;
                }
                batch_entries.push_back({ty*kBatchColumns+tx,header,job,segment});
            }
        }
    }
    void materialize_deferred(){
        auto* words=static_cast<std::uint32_t*>(mapped);
#if defined(__ANDROID__) && defined(__aarch64__)
        for(std::size_t i=0;i<deferred_draws.size();++i){
            const auto& draw=deferred_draws[i];
            const auto* p=words+draw.header;const bool textured=p[11]&1u,perspective=textured && !(p[11]&2u);
            const std::span<const NativeGpuRasterTriangle> jobs=draw.owned
                ?std::span<const NativeGpuRasterTriangle>(deferred_pool[i].data(),draw.count)
                :std::span<const NativeGpuRasterTriangle>(deferred_jobs.data()+draw.first,draw.count);
#else
        for(const auto& draw:deferred_draws){
            const auto* p=words+draw.header;const bool textured=p[11]&1u,perspective=textured && !(p[11]&2u);
            const std::span<const NativeGpuRasterTriangle> jobs(deferred_jobs.data()+draw.first,draw.count);
#endif
            for(std::size_t n=0;n<jobs.size();++n){validate_raster_job(jobs[n],textured,p[21],p[22],p[23],p[24]);write_fixed_job(words+p[3]+n*kFixedJobWords,jobs[n],perspective);}
            add_tile_entries(jobs,draw.header,p[3],draw.segment);
        }
#if defined(__ANDROID__) && defined(__aarch64__)
        reset_deferred();
#else
        deferred_draws.clear();deferred_jobs.clear();
#endif
    }
    NativeGpuRasterStats record_raster(std::span<std::uint32_t> colors,std::span<std::uint32_t> depths,
        std::span<const std::uint32_t> texture,std::span<const NativeGpuRasterTriangle> jobs,
        const std::array<std::uint32_t,32>& input,const std::vector<unsigned>& bounds,const std::vector<unsigned>& indices,unsigned tiles,std::span<const std::uint32_t> encoded,unsigned hires_offset=0,unsigned hires_factor=0,
        bool skip_color_upload=false,std::size_t color_need=0,std::uint32_t skip_color_word=0,
        bool skip_depth_upload=false,std::size_t depth_need=0,std::uint32_t skip_depth_word=0
#if defined(__ANDROID__) && defined(__aarch64__)
        ,std::vector<NativeGpuRasterTriangle>* jobs_owner=nullptr
#endif
        ){
        const std::size_t effective_colors=skip_color_upload?color_need:colors.size();
        const std::size_t effective_depths=skip_depth_upload?depth_need:depths.size();
        if(effective_colors>1024u*1024u-64 || effective_depths>1024u*1024u)throw std::runtime_error("GPU batch output exceeds fixed region");
        if(batch_recording){
            if(batch_depths==0 && effective_depths){batch_parameters[8]=input[8];batch_parameters[29]=input[29];}
            for(unsigned tag:{7u,8u,9u,28u,29u}){
                if((tag==8u || tag==29u) && batch_depths==0 && !effective_depths)continue;
                if(batch_parameters[tag]!=input[tag])throw std::runtime_error("GPU batch changed framebuffer identity");
            }
        }
        auto* words=static_cast<std::uint32_t*>(mapped);
        unsigned shared_texture=cached_texture(texture,input[30]);
        // A nonzero decode token (input[30]) identifies immutable decoded
        // pixels exactly, so equal tokens reuse a packet without comparing.
        // Otherwise the address is only a hint and every byte is compared.
        if(!shared_texture && !texture.empty() && input[30])for(auto it=batch_textures.rbegin();it!=batch_textures.rend();++it)
            if(it->token==input[30] && it->size==texture.size()){shared_texture=it->offset;break;}
        // A tokened texture missing from the batch is a new decode: sharing by
        // content would only save staging space, and comparing it with every
        // same-sized texture cost several percent of each frame.
        if(!shared_texture && !texture.empty() && !input[30])for(auto it=batch_textures.rbegin();it!=batch_textures.rend();++it){
            if(it->source==reinterpret_cast<std::uintptr_t>(texture.data()) && it->size==texture.size() &&
               kon::bytes_equal(words+it->offset,texture.data(),texture.size_bytes())){shared_texture=it->offset;break;}
        }
        if(!shared_texture && !texture.empty() && !input[30])for(auto it=batch_textures.rbegin();it!=batch_textures.rend();++it){
            if(it->size==texture.size() && words[it->offset]==texture.front() && words[it->offset+it->size-1]==texture.back() &&
               kon::bytes_equal(words+it->offset,texture.data(),texture.size_bytes())){shared_texture=it->offset;break;}
        }
        auto p=input;const auto header=batch_cursor;std::size_t cursor=header+32;
        p[0]=batch_color;p[1]=batch_depth;p[2]=shared_texture?shared_texture:static_cast<unsigned>(cursor);
        if(!shared_texture)cursor+=texture.size();if(cursor&1)++cursor;
        p[3]=static_cast<unsigned>(cursor);cursor+=jobs.size()*kFixedJobWords;p[4]=static_cast<unsigned>(cursor);cursor+=8;
        p[5]=static_cast<unsigned>(cursor);cursor+=bounds.size();p[6]=static_cast<unsigned>(cursor);cursor+=indices.size();p[25]=tiles;
        p[31]=0;
        // Enlarged texture (2x or 4x): its word offset, with log2 of the factor in bits 28-29; 0 = none.
        p[26]=hires_offset && hires_offset<(1u<<28)?hires_offset|((hires_factor==4u?2u:1u)<<28):0u;
        // A log2 factor of zero addresses the original texture. Interpolate
        // UVs per output sample even for projected UI and cache misses.
        static const bool full_samples=!std::getenv("KON_COARSE_TEXTURES");
        if(full_samples && scale>1 && !p[26] && (p[11]&1u) && !texture.empty())p[26]=p[2];
        const bool defer=graphics && graphics->scale()==scale;
        // En hardware Vulkan no se binea por tiles: omitir el conteo `added`
        // (bin_batch() vuelve a verificar batch_end si cae a compute).
        std::size_t added=0;
        if(!defer){
            for(const auto& job:jobs){const auto& b=job.state;added+=std::size_t((b[2]-1)/16-b[0]/16+1)*((b[3]-1)/16-b[1]/16+1);}
        }
        if(input[23]>kBatchColumns*16 || cursor+2*(batch_entry_count+added)+std::size_t(kMaxSegments)*kTableWordsMax+kDirtyWords>batch_end)throw NativeGpuBatchFull();
        if(!batch_recording){batch_recording=true;batch_parameters=input;colors_valid=depths_valid=texture_valid=false;batch_entries.clear();batch_entry_count=0;
#if defined(__ANDROID__) && defined(__aarch64__)
        reset_deferred();
#else
        deferred_draws.clear();deferred_jobs.clear();
#endif
    }
        hardware_draws.store(defer,std::memory_order_relaxed);
        batch_entry_count+=added;
        static const bool no_segments=std::getenv("KON_NO_SEGMENTS")!=nullptr;
        const unsigned cls=(scale==4 && fast_raster && !no_segments)?classify_raster(p):3u;
        static const bool class_trace=std::getenv("KON_CLASS_TRACE")!=nullptr;
        if(class_trace){
            static std::vector<std::uint64_t> seen;
            const std::uint64_t sig=(std::uint64_t(input[9])<<56)|(std::uint64_t(input[10])<<48)|(std::uint64_t(input[11]&127u)<<40)|(std::uint64_t(input[13]&7u)<<36)|(std::uint64_t(input[14]&0xFFFu)<<24)|(std::uint64_t(input[17]&0x1FFFFu)<<4)|(std::uint64_t(input[20]&15u));
            if(std::find(seen.begin(),seen.end(),sig)==seen.end() && seen.size()<128){
                seen.push_back(sig);
                std::cout<<"class_trace cls="<<cls<<" fmt="<<input[9]<<" mask="<<input[10]<<" rf="<<(input[11]&127u)<<" df="<<(input[13]&7u)<<" blend="<<std::hex<<(input[14]&0xFFFFFFu)<<std::dec<<" texfunc="<<std::hex<<(input[17]&0x1FFFFu)<<std::dec<<" wrap="<<input[20]<<" tex="<<(p[26]!=0)<<" tw="<<input[18]<<" th="<<input[19]<<'\n';
            }
        }
        batch_jobs_total+=static_cast<unsigned>(jobs.size());
        if(batch_packets.empty()){
            batch_segments=1;current_segment=0;segment_class[0]=cls;segment_rect[0]={p[21],p[22],p[23],p[24]};
        }else{
            if(cls!=segment_class[current_segment] && !batch_segments_capped){
                if(current_segment+1u<kMaxSegments){++current_segment;segment_class[current_segment]=cls;segment_rect[current_segment]={p[21],p[22],p[23],p[24]};batch_segments=current_segment+1u;}
                else{segment_class[current_segment]=3u;batch_segments_capped=true;}
            }
            auto& sr=segment_rect[current_segment];
            if(sr[0]>=sr[2])sr={p[21],p[22],p[23],p[24]};
            else{sr[0]=std::min(sr[0],p[21]);sr[1]=std::min(sr[1],p[22]);sr[2]=std::max(sr[2],p[23]);sr[3]=std::max(sr[3],p[24]);}
        }
        std::memcpy(words+header,p.data(),sizeof(p));
        if(skip_color_upload){
            if(color_need>batch_colors){
                if(!batch_color_upload_skipped){batch_color_skip_begin=batch_colors;batch_color_skip_end=static_cast<unsigned>(color_need);}
                else batch_color_skip_end=std::max(batch_color_skip_end,static_cast<unsigned>(color_need));
                batch_color_upload_skipped=true;batch_color_fill_word=skip_color_word;
            }
        }else if(colors.size()>batch_colors)std::memcpy(words+batch_color+batch_colors,colors.data()+batch_colors,(colors.size()-batch_colors)*4);
        if(skip_depth_upload){
            if(depth_need>batch_depths){
                if(!batch_depth_upload_skipped){batch_depth_skip_begin=batch_depths;batch_depth_skip_end=static_cast<unsigned>(depth_need);}
                else batch_depth_skip_end=std::max(batch_depth_skip_end,static_cast<unsigned>(depth_need));
                batch_depth_upload_skipped=true;batch_depth_fill_word=skip_depth_word;
            }
        }else if(depths.size()>batch_depths)std::memcpy(words+batch_depth+batch_depths,depths.data()+batch_depths,(depths.size()-batch_depths)*4);
        if(!texture.empty() && !shared_texture){std::memcpy(words+p[2],texture.data(),texture.size_bytes());batch_textures.push_back({p[2],unsigned(texture.size()),reinterpret_cast<std::uintptr_t>(texture.data()),input[30]});}
#if defined(__ANDROID__) && defined(__aarch64__)
        std::size_t owned_index=static_cast<std::size_t>(-1);
        if(defer){
            const bool owns=jobs_owner && jobs_owner->data()==jobs.data() && jobs_owner->size()==jobs.size();
            const auto index=deferred_draws.size();
            const bool disproportionate=index<deferred_pool.size() &&
                deferred_pool[index].capacity()>2u*jobs.size()+kDeferredSmallOwnerSlack;
            if(owns && index<kDeferredPoolSlots && !(jobs.size()<=kDeferredSmallOwnerJobs && disproportionate)){
                if(deferred_pool.size()<=index)deferred_pool.resize(index+1);
                deferred_draws.push_back({header,current_segment,0,jobs.size(),true});
                owned_index=index;
            }else{
                deferred_draws.push_back({header,current_segment,deferred_jobs.size(),jobs.size(),false});
                deferred_jobs.insert(deferred_jobs.end(),jobs.begin(),jobs.end());
            }
        }
#else
        if(defer){deferred_draws.push_back({header,current_segment,deferred_jobs.size(),jobs.size()});deferred_jobs.insert(deferred_jobs.end(),jobs.begin(),jobs.end());}
#endif
        else if(!encoded.empty())std::memcpy(words+p[3],encoded.data(),encoded.size_bytes());
        else for(std::size_t n=0;n<jobs.size();++n)write_fixed_job(words+p[3]+n*kFixedJobWords,jobs[n],(input[11]&1) && !(input[11]&2));
        std::memset(words+p[4],0,32);
        std::memcpy(words+p[5],bounds.data(),bounds.size()*4);std::memcpy(words+p[6],indices.data(),indices.size()*4);
        {static const bool trace=std::getenv("KON_COPY_TRACE")!=nullptr; // diagnostic: staging bytes by kind
         if(trace){static std::array<std::uint64_t,5> bytes{};static std::uint64_t draws=0;
          bytes[0]+=(!skip_color_upload && colors.size()>batch_colors)?(colors.size()-batch_colors)*4:0;bytes[1]+=(!skip_depth_upload && depths.size()>batch_depths)?(depths.size()-batch_depths)*4:0;
          bytes[2]+=(!texture.empty() && !shared_texture)?texture.size_bytes():0;bytes[3]+=jobs.size()*kFixedJobWords*4;bytes[4]+=shared_texture?1:0;
          if(++draws%20000==0)std::cout<<"copy_trace draws="<<draws<<" color_MB="<<bytes[0]/1e6<<" depth_MB="<<bytes[1]/1e6<<" texture_MB="<<bytes[2]/1e6<<" jobs_MB="<<bytes[3]/1e6<<" shared_textures="<<bytes[4]<<"\n";}}
        // Commands are recorded at end_batch: fresh packets and extended
        // destination tails are disjoint from every prior dispatch, so one
        // upload precedes all shading. Guest accesses flush before mutation.
        if(!defer)add_tile_entries(jobs,header,p[3],current_segment);
        if(batch_packets.empty()){batch_left=p[21];batch_top=p[22];batch_right=p[23];batch_bottom=p[24];}
        else{batch_left=std::min(batch_left,p[21]);batch_top=std::min(batch_top,p[22]);batch_right=std::max(batch_right,p[23]);batch_bottom=std::max(batch_bottom,p[24]);}
        batch_cursor=static_cast<unsigned>((cursor+1)&~std::size_t(1));batch_colors=std::max(batch_colors,unsigned(effective_colors));batch_depths=std::max(batch_depths,unsigned(effective_depths));batch_packets.push_back({header,p[4]});
#if defined(__ANDROID__) && defined(__aarch64__)
        if(owned_index!=static_cast<std::size_t>(-1)){
            // Last step: capacity validation and every allocation have already
            // succeeded, so a NativeGpuBatchFull retry never sees a moved
            // vector. The span stays valid: the buffer moves to the pool slot.
            auto& slot=deferred_pool[owned_index];
            slot.clear();
            slot.swap(*jobs_owner);
        }
#endif
        return {0,0,0,0,true};
    }
    // Internal resolution: planes this batch shades at `scale` and the
    // original rectangles whose words changed since the plane's last batch
    // (written by the guest or the CPU renderer). The GPU expands them first.
    // Hardware rasterization of enlarged batches (native_vulkan_graphics.hpp).
    // Created on first use; any failure leaves the compute path in charge.
    NativeVulkanGraphics::Context graphics_context;std::unique_ptr<NativeVulkanGraphics> graphics;
    const char* graphics_unsupported="unavailable";bool graphics_failed=false;
    std::unordered_map<std::string,std::uint64_t> graphics_rejections;std::uint64_t graphics_batches=0,compute_batches=0;
    static bool graphics_wanted(){
        // Default on both platforms since 0.8.1 (on the Radeon 780M at 4x the
        // compute path fell to 95-106 FPS in songs; this one holds 120).
        // KON_COMPUTE_RASTER keeps the compute path, for comparisons.
        static const bool wanted=!std::getenv("KON_COMPUTE_RASTER");
        return wanted;
    }
    NativeVulkanGraphics* graphics_backend(){
        if(scale<2 || graphics_unsupported || graphics_failed || !graphics_wanted())return nullptr;
        if(graphics && graphics->scale()==scale)return graphics.get();
        // The batch in flight still uses the old images; its results are in staging.
        if(batch_inflight)checked(vkWaitForFences(device,1,&batch_fences[flight.slot],VK_TRUE,5000000000ull),"Wait before changing the graphics scale");
        save_new_pipelines();graphics.reset();graphics_context.scale=scale;graphics_context.cache=pipeline_cache;
        try{
            graphics=std::make_unique<NativeVulkanGraphics>(graphics_context);save_new_pipelines();
            std::cout<<"native_vulkan_graphics scale="<<scale<<std::endl;
        }catch(const std::exception& e){graphics_failed=true;std::cout<<"native_vulkan_graphics unavailable: "<<e.what()<<std::endl;}
        return graphics.get();
    }
    // Direct presentation (set_direct_present): batches leave the frame in a
    // GPU image and skip the conversion to host samples. A frame the guest
    // also wrote on needs those: it is converted when shown, and the next
    // kDirectHoldoff batches make them at once, as such writes tend to go on.
    static constexpr unsigned kDirectHoldoff=120;
#ifdef __ANDROID__
    static constexpr bool kPresentRgba=true;
#else
    static constexpr bool kPresentRgba=false;
#endif
    std::atomic<bool> direct_present{false};unsigned direct_holdoff=0;std::vector<std::weak_ptr<NativeVulkanGraphics::PresentPool>> present_pools;
    const std::uint32_t* host_samples(const Plane& plane)const{return static_cast<const std::uint32_t*>(mapped)+kBgraBase+plane.shown*kPlaneWords;}
    const std::uint32_t* read_presented(unsigned index){
        direct_holdoff=kDirectHoldoff;auto& plane=planes[index];
        if(!plane.valid || plane.shown>=kImages)return nullptr;
        if(plane.sampled)return host_samples(plane);
        if(!plane.direct || !graphics || graphics->scale()!=scale)return nullptr;
        // The synchronous command buffer: nothing else uses it meanwhile, and
        // the host image is this plane's own.
        checked(vkResetCommandPool(device,pool,0),"Reset scanout commands");checked(vkResetFences(device,1,&fence),"Reset scanout fence");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;checked(vkBeginCommandBuffer(command,&begin),"Begin scanout conversion");
        graphics->convert_present(command,plane.direct,plane.shown,plane.stride,kPresentRgba);
        VkMemoryBarrier readback{VK_STRUCTURE_TYPE_MEMORY_BARRIER};readback.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;readback.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&readback,0,nullptr,0,nullptr);
        checked(vkEndCommandBuffer(command),"Finish scanout conversion");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        checked(submit_queue(submit,fence),"Submit scanout conversion");checked(vkWaitForFences(device,1,&fence,VK_TRUE,5000000000ull),"Wait scanout conversion");
        plane.sampled=true;return host_samples(plane);
    }
    // Compute pipelines save the cache when made; graphics ones wait for a pause.
    void save_new_pipelines(){if(graphics && graphics->take_new_pipelines())save_pipeline_cache();}
    void note_graphics(bool used,const char* why){
        static const bool trace=std::getenv("KON_GRAPHICS_TRACE")!=nullptr;
        if(!trace)return;
        if(used)++graphics_batches;else{++compute_batches;++graphics_rejections[why];}
        if((graphics_batches+compute_batches)%600)return;
        std::cout<<"graphics_trace hardware="<<graphics_batches<<" compute="<<compute_batches<<" uploads="<<graphics->upload_count<<" upload_MB="<<graphics->upload_bytes/1000000u<<" direct="<<graphics->direct_count<<" scanout="<<graphics->scanout_count
                 <<" resolve_skipped="<<graphics->resolve_skipped_count<<" resolve_materialized="<<resolve_materialized_count
                 <<" load_clear="<<graphics->load_clear_count<<" depth_dont_care="<<graphics->depth_dont_care_count;
        for(const auto& [reason,count]:graphics_rejections)std::cout<<' '<<reason<<'='<<count;
        std::cout<<std::endl;
    }
    bool has_pending_vram()const{
        for(const auto& p:planes)if(p.words_pending)return true;
        return false;
    }
    void notify_depth_needed(){
        if(graphics)graphics->disable_depth_dont_care();
    }
    NativeGpuRasterBatch materialize_vram(){
        NativeGpuRasterBatch out;
        if(!graphics || graphics->scale()!=scale){
            for(auto& p:planes){p.words_pending=false;p.pending_words_count=0;p.pending_rect={};}
            return out;
        }
        if(batch_inflight)throw std::runtime_error("materialize_vram called while a GPU batch is in flight");
        int chosen=-1;
        for(unsigned n=0;n<kPlanes;++n)if(planes[n].words_pending){chosen=int(n);break;}
        if(chosen<0)return out;
        auto& plane=planes[unsigned(chosen)];
        const bool is_depth=(plane.key&0x80000000u)!=0u;
        const auto& r=plane.pending_rect;
        if(r[0]>=r[2] || r[1]>=r[3] || !plane.pending_words_count || !plane.valid || (is_depth && plane.depth_discarded)){
            plane.words_pending=false;plane.pending_words_count=0;plane.pending_rect={};
            return out;
        }
        // Never overwrite an open batch's staging slot.
        const unsigned scratch_slot=(batch_active || batch_recording)?(1u-batch_slot):0u;
        checked(vkResetCommandPool(device,pool,0),"Reset materialize commands");
        checked(vkResetFences(device,1,&fence),"Reset materialize fence");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        checked(vkBeginCommandBuffer(command,&begin),"Begin materialize resolve");
        graphics->resolve_plane(command,scratch_slot,unsigned(chosen),plane.pending_partner,is_depth,r,plane.pending_stride,plane.pending_zstride);
        VkMemoryBarrier readback{VK_STRUCTURE_TYPE_MEMORY_BARRIER};readback.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;readback.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&readback,0,nullptr,0,nullptr);
        checked(vkEndCommandBuffer(command),"Finish materialize resolve");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        checked(submit_queue(submit,fence),"Submit materialize resolve");
        checked(vkWaitForFences(device,1,&fence,VK_TRUE,5000000000ull),"Wait materialize resolve");
        auto* words=static_cast<std::uint32_t*>(mapped);
        const unsigned base=scratch_slot*kSlotWords+(is_depth?(1024u*1024u+64u):64u);
        const unsigned pitch=is_depth?plane.pending_zstride:plane.pending_stride;
        const std::size_t need=std::size_t(r[3]-1u)*pitch+r[2];
        if(plane.snapshot.size()<need)plane.snapshot.resize(need,0u);
        for(unsigned y=r[1];y<r[3];++y){
            const std::size_t off=std::size_t(y)*pitch+r[0];
            std::memcpy(plane.snapshot.data()+off,words+base+off,std::size_t(r[2]-r[0])*4u);
        }
        out.parameters[7]=plane.pending_stride;out.parameters[8]=plane.pending_zstride;out.parameters[9]=plane.pending_format;
        out.parameters[28]=is_depth?0u:plane.pending_addr;out.parameters[29]=is_depth?plane.pending_addr:0u;
        out.draws=1;out.has_dirty_rect=true;out.dirty_rect=r;out.depth_discarded=!is_depth;
        if(is_depth)out.depth_words={words+base,plane.pending_words_count};
        else out.color_words={words+base,plane.pending_words_count};
        plane.words_pending=false;plane.pending_words_count=0;plane.pending_rect={};
        ++resolve_materialized_count;
        return out;
    }
    struct HiresPlan {
        int color=-1,depth=-1;unsigned rows=0,image=kImages;
        bool color_sync_skipped=false,depth_sync_skipped=false;
        unsigned color_prev_width=0,color_prev_rows=0,depth_prev_width=0,depth_prev_rows=0;
        std::vector<std::array<unsigned,4>> color_rects,depth_rects;
    };
    static bool plane_extent(unsigned stride,unsigned count,unsigned& width,unsigned& rows){
        if(!count || !stride)return false;
        rows=std::min(272u,(count+stride-1)/stride);width=std::min(stride,count-(rows-1)*stride);
        return true;
    }
    bool can_skip_sync(bool want_clear)const{
        static const bool exact_displayed=std::getenv("KON_EXACT_DISPLAYED")!=nullptr;
        return want_clear && graphics && graphics->scale()==scale && graphics->ready() &&
               !(owner && owner->batch_options().disable_load_op_clear) && !exact_displayed;
    }
    void sync_plane(unsigned index,const std::uint32_t* original,unsigned count,std::vector<std::array<unsigned,4>>& rects){
        auto& plane=planes[index];const unsigned stride=plane.stride;if(!count || !stride)return;
        const unsigned rows=std::min(272u,(count+stride-1)/stride),width=std::min(stride,count-(rows-1)*stride);
        if(!plane.valid || plane.width!=width || plane.rows!=rows || plane.snapshot.size()<std::size_t(rows-1)*stride+width)rects.push_back({0,0,width,rows});
        else for(unsigned ty=0;ty<rows;ty+=16){unsigned run=~0u;
            // Unchanged 16-row bands (most of them) cost one bulk comparison.
            static const bool no_band=std::getenv("KON_NO_BAND_CMP")!=nullptr;
            if(!no_band){const std::size_t first=std::size_t(ty)*stride,last=std::size_t(std::min(rows,ty+16)-1)*stride+width;
             if(bytes_equal(original+first,plane.snapshot.data()+first,(last-first)*4u))continue;}
            for(unsigned tx=0;tx<width+16;tx+=16){
                bool dirty=false;
                if(tx<width){const unsigned w=std::min(16u,width-tx)*4u;for(unsigned y=ty;y<std::min(rows,ty+16) && !dirty;++y)dirty=!bytes_equal(original+std::size_t(y)*stride+tx,plane.snapshot.data()+std::size_t(y)*stride+tx,w);}
                if(dirty && run==~0u)run=tx;
                if(!dirty && run!=~0u){rects.push_back({run,ty,std::min(tx,width),std::min(rows,ty+16)});run=~0u;}
            }
        }
        plane.width=width;plane.rows=rows;
    }
    // The plan in two parts: color (planes, image, color changes) and depth
    // changes; the color part can run before the batch in flight is collected.
    HiresPlan plan_hires(){HiresPlan plan;plan_color(plan);plan_depth(plan);return plan;}
    void plan_depth(HiresPlan& plan){
        if(plan.color<0 || !batch_depths)return;
        const auto t2=std::chrono::steady_clock::now();
        auto& dp=planes[unsigned(plan.depth)];unsigned width=0,rows=0;
        if(can_skip_sync(graphics && graphics->will_clear_depth()) &&
           plane_extent(dp.stride,batch_depths,width,rows) &&
           width<=NativeVulkanGraphics::kWidth && rows<=NativeVulkanGraphics::kHeight){
            plan.depth_prev_width=dp.width;plan.depth_prev_rows=dp.rows;
            dp.width=width;dp.rows=rows;plan.depth_sync_skipped=true;
        }else{
            materialize_skipped_depth();
            sync_plane(unsigned(plan.depth),static_cast<std::uint32_t*>(mapped)+batch_depth,batch_depths,plan.depth_rects);
        }
        plan_split_ns[2]+=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-t2).count());plan_split_ns[3]+=plan.depth_rects.size();
    }
    void plan_color(HiresPlan& plan){
        const auto& bp=batch_parameters;const unsigned stride=bp[7],zstride=bp[8]?bp[8]:bp[7];
        if(scale<2 || !displayed(bp[28]) || !stride || stride>512 || zstride>512)return;
        auto* words=static_cast<std::uint32_t*>(mapped);
        plan.color=int(acquire_plane(bp[28]&0x1FFFFFF0u,stride));plan.depth=int(acquire_plane(0x80000000u|(bp[29]&0x1FFFFFF0u),zstride));
        const auto t0=std::chrono::steady_clock::now();
        plan.image=free_image();
        const auto t1=std::chrono::steady_clock::now();
        auto& cp=planes[unsigned(plan.color)];unsigned width=0,rows=0;
        if(can_skip_sync(graphics && graphics->will_clear_color()) &&
           plane_extent(cp.stride,batch_colors,width,rows) &&
           width<=NativeVulkanGraphics::kWidth && rows<=NativeVulkanGraphics::kHeight){
            plan.color_prev_width=cp.width;plan.color_prev_rows=cp.rows;
            cp.width=width;cp.rows=rows;plan.color_sync_skipped=true;
        }else{
            materialize_skipped_color();
            sync_plane(unsigned(plan.color),words+batch_color,batch_colors,plan.color_rects);
        }
        plan_split_ns[0]+=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(t1-t0).count());plan_split_ns[1]+=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-t1).count());plan_split_ns[3]+=plan.color_rects.size();
        plan.rows=cp.rows;
    }
    NativeGpuRasterBatch end_batch(){submit_batch();return collect_batch();}
    // Record and submit without waiting. Staging, command buffer and fence
    // stay owned by the GPU until collect_batch.
    // Diagnostic (KON_SUBMIT_SPLIT): host time of submit_batch by stage.
    std::array<std::uint64_t,5> submit_split_ns{};std::array<std::uint64_t,4> plan_split_ns{};std::uint64_t submit_split_batches=0,submit_split_hardware=0;
    void note_submit(bool hardware){
        submit_split_hardware+=hardware;if(++submit_split_batches%500)return;
        std::cout<<"submit_split batches=500 bin_us="<<submit_split_ns[0]/500000<<" plan_hires_us="<<submit_split_ns[1]/500000<<" record_us="<<submit_split_ns[2]/500000<<" queue_submit_us="<<submit_split_ns[3]/500000<<" plan_wait_us="<<plan_split_ns[0]/500000<<" sync_color_us="<<plan_split_ns[1]/500000<<" sync_depth_us="<<plan_split_ns[2]/500000<<" rects_per_batch="<<plan_split_ns[3]/500<<" hardware="<<submit_split_hardware<<std::endl;
        submit_split_ns={};plan_split_ns={};submit_split_hardware=0;
    }
    // Batch preparation that needs no GPU result (command buffer start, tile
    // binning and, when independent of the batch in flight, the plane plan)
    // runs before waiting for the batch in flight, while the GPU still works.
    struct SegmentPlan {unsigned cls=2,left=0,top=0,right=0,bottom=0,dirty=0,table=0,entries=0,total=0;};
    struct Prepared {bool ready=false,planned=false,binned=false;VkCommandPool pool=nullptr;VkCommandBuffer command=nullptr;VkFence fence=nullptr;unsigned q=0,tiles=0,end=0,total=0,segment_count=0,jobs=0;std::array<SegmentPlan,kMaxSegments> segments{};HiresPlan plan;} prepared;
    bool plan_independent_of_flight(){
        const auto& bp=batch_parameters;
        if(flight.color_plane<0 && flight.depth_plane<0)return true;
        const std::uint32_t color_key=bp[28]&0x1FFFFFF0u,depth_key=0x80000000u|(bp[29]&0x1FFFFFF0u);
        const unsigned zstride=bp[8]?bp[8]:bp[7];
        if(flight.color_plane>=0 && (planes[unsigned(flight.color_plane)].key==color_key || planes[unsigned(flight.color_plane)].key==depth_key))return false;
        if(flight.depth_plane>=0 && (planes[unsigned(flight.depth_plane)].key==color_key || (planes[unsigned(flight.depth_plane)].key==depth_key && planes[unsigned(flight.depth_plane)].stride!=zstride)))return false; // depth changes are planned after the collect
        return true;
    }
    void bin_batch(Prepared& next){
        // Stable counting sort of (tile, header, job) entries into the
        // absolute 16x16 tile grid, with one table per draw-class segment so
        // adjacent 2D/3D draws can use specialized kernels in original order.
        materialize_deferred();
        auto* words=static_cast<std::uint32_t*>(mapped);
        const unsigned rows=(batch_bottom+15)/16,tiles=rows*kBatchColumns,seg_count=std::max(1u,batch_segments);
        std::array<unsigned,kMaxSegments> seg_entries{};
        for(const auto& entry:batch_entries)++seg_entries[entry.segment];
        auto& fill=bin_fill;fill.assign(std::size_t(tiles)*seg_count,0);
        for(const auto& entry:batch_entries)++fill[std::size_t(entry.segment)*tiles+entry.tile];
        next.tiles=tiles;next.segment_count=seg_count;next.jobs=batch_jobs_total;next.binned=true;
        unsigned cursor=batch_cursor,total=0;
        for(unsigned s=0;s<seg_count;++s){
            auto& sp=next.segments[s];sp.cls=segment_class[s];
            const auto& r=segment_rect[s];sp.left=r[0];sp.top=r[1];sp.right=r[2];sp.bottom=r[3];
            if(sp.left>=sp.right || sp.top>=sp.bottom){sp.left=sp.top=sp.right=sp.bottom=0;}
            if(s==0){sp.dirty=cursor;cursor+=kDirtyWords;}else sp.dirty=0;
            sp.table=cursor;cursor+=tiles*2u;
            sp.entries=cursor;sp.total=seg_entries[s];cursor+=sp.total*2u;
            if(sp.entries>batch_end || cursor>batch_end)throw std::runtime_error("GPU batch staging overflow");
            total+=sp.total;
            unsigned run=0;for(unsigned tile=0;tile<tiles;++tile){const unsigned count=fill[std::size_t(s)*tiles+tile];words[sp.table+tile*2u]=run;words[sp.table+tile*2u+1u]=count;fill[std::size_t(s)*tiles+tile]=run;run+=count;}
            if(run!=sp.total)throw std::runtime_error("GPU batch segment entry count mismatch");
        }
        // One segment covers the whole batch rectangle so dirty tiles between
        // disjoint draw bounds are still expanded before the derived pass.
        if(next.segments[0].total){
            next.segments[0].left=batch_left;next.segments[0].top=batch_top;
            next.segments[0].right=batch_right;next.segments[0].bottom=batch_bottom;
        }
        if(cursor>batch_end)throw std::runtime_error("GPU batch staging overflow");
        for(const auto& entry:batch_entries){auto& pos=fill[std::size_t(entry.segment)*tiles+entry.tile];const auto at=next.segments[entry.segment].entries+2u*pos++;words[at]=entry.header;words[at+1]=entry.job;}
        next.end=cursor;next.total=total;
    }
    void prepare_batch_now(){
        static const bool submit_split=std::getenv("KON_SUBMIT_SPLIT")!=nullptr;
        auto mark=std::chrono::steady_clock::now();
        const auto stage=[&](unsigned n){if(!submit_split)return;const auto now=std::chrono::steady_clock::now();submit_split_ns[n]+=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now-mark).count());mark=now;};
        if(!batch_recording || prepared.ready)return;
        const auto pool=batch_pools[batch_slot];const auto command=batch_commands[batch_slot];const auto fence=batch_fences[batch_slot];const unsigned q=batch_slot*query_stride();
        checked(vkResetCommandPool(device,pool,0),"Reset raster batch");checked(vkResetFences(device,1,&fence),"Reset raster batch fence");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;checked(vkBeginCommandBuffer(command,&begin),"Begin raster batch");
        // All coherent staging writes finished before this submit; no mapped
        // byte changes while the GPU owns it.
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};host.srcAccessMask=VK_ACCESS_HOST_WRITE_BIT;
        host.dstAccessMask=uma_shared?(VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT):VK_ACCESS_TRANSFER_READ_BIT;
        if(graphics)host.dstAccessMask|=VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_HOST_BIT,uma_shared?VkPipelineStageFlags(graphics?VK_PIPELINE_STAGE_ALL_COMMANDS_BIT:VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT):VkPipelineStageFlags(VK_PIPELINE_STAGE_TRANSFER_BIT|(graphics?VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:0)),0,1,&host,0,nullptr,0,nullptr);
        if(raster_queries){vkCmdResetQueryPool(command,raster_queries,q,query_stride());vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,raster_queries,q);}
        Prepared next;next.ready=true;next.pool=pool;next.command=command;next.fence=fence;next.q=q;
        // The hardware rasterizer needs no tiles; submit_batch makes them if
        // this batch ends up in the compute path after all.
        if(!graphics || !graphics->ready())bin_batch(next);
        prepared=std::move(next);stage(0);
        // The enlarged-plane plan reads plane snapshots the batch in flight
        // updates when collected; it is made now only when that batch cannot
        // change them (the color part, when the color plane is another one).
        static const bool no_early=std::getenv("KON_NO_EARLY_PLAN")!=nullptr;
        if(batch_inflight && !no_early && plan_independent_of_flight()){plan_color(prepared.plan);prepared.planned=true;stage(1);}
    }
    void submit_batch(){
        static const bool submit_split=std::getenv("KON_SUBMIT_SPLIT")!=nullptr;
        auto mark=std::chrono::steady_clock::now();
        const auto stage=[&](unsigned n){if(!submit_split)return;const auto now=std::chrono::steady_clock::now();submit_split_ns[n]+=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now-mark).count());mark=now;};
        batch_active=false;if(!batch_recording)return;
        if(batch_inflight)throw std::runtime_error("GPU batch submitted while another is in flight");
        if(!prepared.ready)prepare_batch_now();
        batch_recording=false;
        auto* words=static_cast<std::uint32_t*>(mapped);
        const auto command=prepared.command;const auto fence=prepared.fence;const unsigned q=prepared.q;(void)prepared.pool;
        HiresPlan hires;if(prepared.planned){hires=std::move(prepared.plan);plan_depth(hires);}else hires=plan_hires();stage(1);
        const unsigned n=scale,hires_bottom=hires.color>=0?std::min(batch_bottom,hires.rows):0;
        // Only a derived batch leaves the original words untouched until
        // the enlarged pass. Otherwise snapshot dirty rectangles before
        // the 1x pass can blend into them or overwrite their depth.
        static const bool exact_displayed=std::getenv("KON_EXACT_DISPLAYED")!=nullptr;
        const bool derived=!exact_displayed && hires.color>=0 && batch_top<hires_bottom && batch_bottom<=hires_bottom && batch_right<=planes[unsigned(hires.color)].width;
        if(graphics && graphics->scale()==scale && hires.color>=0){
            const auto color=unsigned(hires.color),depth=unsigned(hires.depth);
            // A plane given to another buffer, or never drawn, holds nothing.
            if(!planes[color].valid)graphics->invalidate(color);
            if(!planes[depth].valid)graphics->invalidate(depth);
            const auto& cp=planes[color];const auto& dp=planes[depth];
            const bool hardware=derived && graphics->ready() && cp.width<=NativeVulkanGraphics::kWidth && cp.rows<=NativeVulkanGraphics::kHeight && (!batch_depths || (dp.width<=NativeVulkanGraphics::kWidth && dp.width>=batch_right && dp.rows>=batch_bottom));
            note_graphics(hardware,graphics->ready()?"bounds":graphics->rejection());
            if(hardware){
                const auto opts=owner?owner->batch_options():NativeGpuBatchOptions{};
                NativeVulkanGraphics::Pass pass;pass.slot=batch_slot;pass.color=color;pass.depth=depth;pass.image=hires.image;
                pass.has_depth=batch_depths!=0;pass.present=hires.image<kImages;
                pass.width=cp.width;pass.rows=cp.rows;pass.depth_width=dp.width;pass.depth_rows=dp.rows;pass.stride=cp.stride;pass.zstride=dp.stride;
                pass.rect={batch_left,batch_top,batch_right,batch_bottom};pass.color_rects=&hires.color_rects;pass.depth_rects=&hires.depth_rects;
                pass.color_in_words=cp.valid;pass.depth_in_words=dp.valid;
                static const bool edges=std::getenv("KON_NO_EDGE_AA")==nullptr;pass.edges=edges;
                pass.rgba=kPresentRgba;
                pass.direct_image=direct_present.load(std::memory_order_relaxed) && !direct_holdoff;if(direct_holdoff)--direct_holdoff;
                pass.disable_load_op_clear=opts.disable_load_op_clear || exact_displayed;
                pass.lazy_resolve=opts.allow_lazy_resolve && !exact_displayed && pass.present && cp.width>=NativeVulkanGraphics::kWidth && cp.rows>=NativeVulkanGraphics::kHeight;
                pass.allow_depth_dont_care=opts.allow_depth_dont_care && pass.lazy_resolve && !exact_displayed;
                // Presentations of this plane wait for this batch: from here
                // its previous image is only the window's, if still in use.
                planes[color].direct={};planes[color].sampled=false;
                prepared=Prepared{};flight_mode_count=0;
                const auto stamp=[&](unsigned at){if(raster_queries)vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,raster_queries,q+at);};
                stamp(1);stamp(4);graphics->render(command,pass);stamp(5);auto shown=graphics->output(command,pass);stamp(2);
                raster_dispatches+=(pass.lazy_resolve?0u:1u)+(pass.present && !shown?1u:0u);
                if(shown && (present_pools.empty() || present_pools.back().lock()!=graphics->presents())){
                    std::erase_if(present_pools,[](const auto& held){return held.expired();});present_pools.push_back(graphics->presents());
                }
                if(!pass.lazy_resolve || (pass.present && !shown)){
                    VkMemoryBarrier readback{VK_STRUCTURE_TYPE_MEMORY_BARRIER};readback.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;readback.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
                    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&readback,0,nullptr,0,nullptr);
                }
                stamp(3);
                const bool color_dirty=!cp.valid || hires.color_sync_skipped || !hires.color_rects.empty();
                const bool depth_dirty=!dp.valid || hires.depth_sync_skipped || !hires.depth_rects.empty();
                if(!pass.lazy_resolve){materialize_skipped_color();materialize_skipped_depth();}
                const bool color_skipped=batch_color_upload_skipped,depth_skipped=batch_depth_upload_skipped;
                stage(2);finish_submission(hires,command,fence,n*n);stage(3);
                flight.touched=std::uint64_t(batch_right-batch_left)*(batch_bottom-batch_top);
                flight.sampled=pass.present && !shown;flight.direct=std::move(shown);
                flight.words_pending=pass.lazy_resolve;
                flight.depth_discarded=graphics->depth_discarded();
                flight.color_dirty=color_dirty;flight.depth_dirty=depth_dirty;
                flight.color_cleared=false;
                flight.depth_cleared=graphics->depth_cleared();
                flight.color_upload_skipped=color_skipped;flight.depth_upload_skipped=depth_skipped;
                flight.rect={batch_left,batch_top,batch_right,batch_bottom};
                if(submit_split)note_submit(true);
#if defined(__ANDROID__) && defined(__aarch64__)
                reset_deferred();
#endif
                return;
            }
            // Compute fallback: materialize any skipped clear upload and run
            // any sync_plane deferred for LOAD_OP_CLEAR, then materialize lazy
            // words held in this plane's GPU image into c.host before compute.
            materialize_skipped_color();materialize_skipped_depth();
            if(hires.color_sync_skipped){
                planes[color].width=hires.color_prev_width;planes[color].rows=hires.color_prev_rows;
                sync_plane(color,words+batch_color,batch_colors,hires.color_rects);
                hires.color_sync_skipped=false;
            }
            if(hires.depth_sync_skipped && batch_depths){
                planes[depth].width=hires.depth_prev_width;planes[depth].rows=hires.depth_prev_rows;
                sync_plane(depth,words+batch_depth,batch_depths,hires.depth_rects);
                hires.depth_sync_skipped=false;
            }
            bool resolved_before_compute=false;
            if(planes[color].words_pending && cp.valid){
                const auto& r=planes[color].pending_rect;
                if(r[0]<r[2] && r[1]<r[3]){
                    batch_colors=std::max(batch_colors,unsigned(planes[color].pending_words_count));
                    graphics->resolve_plane(command,batch_slot,color,depth,false,r,cp.stride,dp.stride);
                    resolved_before_compute=true;++resolve_materialized_count;
                }
                planes[color].words_pending=false;planes[color].pending_words_count=0;planes[color].pending_rect={};
            }
            if(batch_depths && planes[depth].words_pending && !planes[depth].depth_discarded && dp.valid){
                const auto& r=planes[depth].pending_rect;
                if(r[0]<r[2] && r[1]<r[3]){
                    batch_depths=std::max(batch_depths,unsigned(planes[depth].pending_words_count));
                    graphics->resolve_plane(command,batch_slot,depth,color,true,r,cp.stride,dp.stride);
                    resolved_before_compute=true;++resolve_materialized_count;
                }
                planes[depth].words_pending=false;planes[depth].pending_words_count=0;planes[depth].pending_rect={};
            }
            if(resolved_before_compute){
                VkMemoryBarrier resolved{VK_STRUCTURE_TYPE_MEMORY_BARRIER};resolved.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
                resolved.dstAccessMask=uma_shared?(VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT):VK_ACCESS_TRANSFER_READ_BIT;
                vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,uma_shared?VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT:VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&resolved,0,nullptr,0,nullptr);
            }
            graphics->discard_uploads();
            graphics->export_planes(command,batch_slot,color,depth,cp.stride,dp.stride);
        }else if(graphics)graphics->discard_uploads();
        materialize_skipped_color();materialize_skipped_depth();
        if(!prepared.binned)bin_batch(prepared);
        const unsigned tiles=prepared.tiles,end=prepared.end,total=prepared.total,seg_count=prepared.segment_count,jobs=prepared.jobs;const auto segs=prepared.segments;prepared=Prepared{};
        if(std::getenv("KON_GPU_BATCH_TRACE")){std::cout<<"gpu_batch draws="<<batch_packets.size()<<" jobs="<<jobs<<" segments="<<seg_count<<" union="<<batch_left<<","<<batch_top<<"-"<<batch_right<<","<<batch_bottom<<" tiles="<<tiles<<" entries="<<total<<" end="<<end<<" capacity="<<capacity<<" color="<<batch_color<<"+"<<batch_colors<<" depth="<<batch_depth<<"+"<<batch_depths<<" start="<<batch_start<<" segs=";if(std::getenv("KON_SEGMENT_TRACE"))for(unsigned s=0;s<seg_count;++s){const auto& sp=segs[s];std::cout<<(s?",":"")<<sp.cls<<":"<<sp.total<<":"<<sp.left<<","<<sp.top<<"-"<<sp.right<<","<<sp.bottom;}std::cout<<'\n';}
        if(uma_shared){
            if(raster_queries)vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,raster_queries,q+1);
        }else{
            std::vector<VkBufferCopy> uploads{{VkDeviceSize(batch_start)*4,VkDeviceSize(batch_start)*4,VkDeviceSize(end-batch_start)*4},{VkDeviceSize(batch_color)*4,VkDeviceSize(batch_color)*4,VkDeviceSize(batch_colors)*4}};
            // Every cached texture of this batch that no compute batch copied yet.
            for(const auto& [token,e]:texture_cache)if(e.used==recording_generation && !e.on_device)uploads.push_back({VkDeviceSize(e.offset)*4,VkDeviceSize(e.offset)*4,VkDeviceSize(e.size)*4});
            if(batch_depths)uploads.push_back({VkDeviceSize(batch_depth)*4,VkDeviceSize(batch_depth)*4,VkDeviceSize(batch_depths)*4});
            vkCmdCopyBuffer(command,buffer,raster_buffer,uploads.size(),uploads.data());
            VkMemoryBarrier uploaded{VK_STRUCTURE_TYPE_MEMORY_BARRIER};uploaded.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;uploaded.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&uploaded,0,nullptr,0,nullptr);
            if(raster_queries)vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_TRANSFER_BIT,raster_queries,q+1);
        }
        const bool use_fast=fast_raster || !precise_raster;
        vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline_layout,0,1,&raster_set,0,nullptr);
        // The enlarged pass reads tiles the guest or the CPU changed
        // (cleared, usually: the whole screen every frame) from the original
        // words itself; only changes outside the batch are enlarged first.
        std::array<std::uint32_t,kDirtyWords> dirty_words{};
        {const unsigned zstride=batch_parameters[8]?batch_parameters[8]:batch_parameters[7];
         dirty_words[0]=batch_color;dirty_words[1]=batch_parameters[7];dirty_words[2]=batch_depth;dirty_words[3]=zstride;}
        std::array<std::vector<std::array<unsigned,4>>,2> enlarge;
        if(hires.color>=0)for(unsigned kind=0;kind<2;++kind)for(const auto& r:(kind?hires.depth_rects:hires.color_rects)){
            if(derived && n>1 && r[0]>=batch_left && r[1]>=batch_top && r[2]<=batch_right && r[3]<=hires_bottom && r[0]%16==0 && r[1]%16==0 && r[2]%16==0 && (r[3]%16==0 || r[3]==hires_bottom)){
                for(unsigned ty=r[1]/16;ty<(r[3]+15)/16;++ty)for(unsigned tx=r[0]/16;tx<(r[2]+15)/16;++tx){const unsigned tile=ty*kBatchColumns+tx;dirty_words[4u+kind*kDirtyBits+tile/32u]|=1u<<(tile%32u);}
            }else enlarge[kind].push_back(r);
        }
        // Only the first (full-batch) segment expands the original pixels that
        // changed since the last batch. Later segments have no dirty block and
        // read the enriched plane so they preserve what earlier segments drew.
        if(seg_count)std::memcpy(words+segs[0].dirty,dirty_words.data(),kDirtyWords*4u);
        if(hires.color>=0 && (!enlarge[0].empty() || !enlarge[1].empty())){
            // Enlarge what changed outside batches before either pass shades.
            vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,use_fast?ensure_raster_fast_pipeline(4):ensure_raster_exact_pipeline(0));
            const unsigned zstride=batch_parameters[8]?batch_parameters[8]:batch_parameters[7];
            for(unsigned kind=0;kind<2;++kind)for(const auto& r:enlarge[kind]){
                const std::array<unsigned,12> up{0xFFFFFFFEu,batch_color,batch_depth,batch_parameters[7],zstride,r[0],r[1],r[2],n,plane_base(unsigned(hires.color)),plane_base(unsigned(hires.depth)),r[3]|(kind?0x20000u:0x10000u)};
                vkCmdPushConstants(command,pipeline_layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(up),up.data());vkCmdDispatch(command,((r[2]-r[0])*n+7)/8,((r[3]-r[1])*n+7)/8,1);
            }
            VkMemoryBarrier enlarged{VK_STRUCTURE_TYPE_MEMORY_BARRIER};enlarged.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;enlarged.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&enlarged,0,nullptr,0,nullptr);++raster_barriers;
        }
        // A batch wholly inside an enlarged plane takes its original pixels from
        // the enlarged result (one sample each) instead of shading them again:
        // at internal resolution the shown buffer's words are no longer exact
        // (KON_EXACT_DISPLAYED keeps the exact pass, for comparisons).
        const unsigned stats_index=batch_packets.front().stats;
        const auto order_barrier=[&]{
            VkMemoryBarrier order{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            order.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;order.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&order,0,nullptr,0,nullptr);
            ++raster_barriers;
        };
        if(!derived){
            // Shade each draw-class segment in original order; consecutive
            // segments share the color/depth planes and need memory barriers.
            if(use_fast){
                vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,ensure_raster_fast_pipeline(0));
                bool emitted=false;
                for(unsigned s=0;s<seg_count;++s){
                    const auto& sp=segs[s];
                    if(sp.left>=sp.right || sp.top>=sp.bottom || !sp.total)continue;
                    if(emitted)order_barrier();
                    const std::array<unsigned,12> push{0xFFFFFFFFu,sp.table,sp.entries,kBatchColumns,stats_index,sp.left,sp.top,sp.bottom,1u,sp.right,0u,0u};
                    vkCmdPushConstants(command,pipeline_layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(push),push.data());
                    vkCmdDispatch(command,(sp.right-(sp.left&~7u)+7u)/8u,(sp.bottom-(sp.top&~7u)+7u)/8u,1);
                    emitted=true;++raster_dispatches;
                }
            }else{
                vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,ensure_raster_exact_pipeline(0));
                const auto& sp=segs[0];
                const std::array<unsigned,12> push{0xFFFFFFFFu,sp.table,sp.entries,kBatchColumns,stats_index,batch_left,batch_top,batch_bottom,1u,0u,0u,0u};
                vkCmdPushConstants(command,pipeline_layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(push),push.data());
                vkCmdDispatch(command,(batch_right-batch_left+7)/8,(batch_bottom-batch_top+7)/8,1);
                ++raster_dispatches;
            }
        }
        if(!derived)order_barrier();
        flight_mode_count=0;
        if(raster_queries)vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,raster_queries,q+4);
        if(hires.color>=0 && batch_top<hires_bottom){
            // The same entries again on the enlarged planes (writes disjoint
            // from the original pass, which keeps the statistics).
            static const bool samples3=std::getenv("KON_SAMPLES_3X")!=nullptr;
            static const bool blocks2=std::getenv("KON_BLOCKS_2X")!=nullptr;
            static const bool per_sample=std::getenv("KON_PER_SAMPLE")!=nullptr;
            const bool blocks=!per_sample && (n==4 || (n==3 && !samples3) || (use_fast && n==2 && blocks2));
            bool emitted=false;
            for(unsigned s=0;s<seg_count;++s){
                const auto& sp=segs[s];
                const unsigned sb=std::min(sp.bottom,hires_bottom);
                if(sp.left>=sp.right || sp.top>=sb || !sp.total)continue;
                unsigned fast_mode=11u; // exact pipeline
                if(use_fast){
                    fast_mode=1u;
                    if(blocks){
                        fast_mode=n==4?(sp.cls==8u?12u:(sp.cls==9u?13u:(sp.cls==0?6u:(sp.cls==1?7u:(sp.cls==2?8u:(sp.cls==4?9u:(sp.cls==5?10u:(sp.cls==6?11u:2u)))))))):(n==3?3u:5u);
                    }
                    if(per_sample)fast_mode=1u;
                    vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,ensure_raster_fast_pipeline(fast_mode));
                }else{
                    vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,ensure_raster_exact_pipeline(blocks?(n==4?1u:3u):2u));
                }
                if(emitted)order_barrier();
                const std::array<unsigned,12> high{use_fast?(sp.right|(s==0?0u:0x80000000u)):0xFFFFFFFFu,sp.table,sp.entries,kBatchColumns,derived?stats_index:0u,sp.left,sp.top,sb,n,plane_base(unsigned(hires.color)),plane_base(unsigned(hires.depth)),hires.rows*n};
                vkCmdPushConstants(command,pipeline_layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(high),high.data());
                if(blocks){
                    vkCmdDispatch(command,(sp.right*n-((sp.left*n)&~15u)+15)/16,(sb*n-((sp.top*n)&~15u)+15)/16,1);
                }else{
                    vkCmdDispatch(command,(sp.right*n-((sp.left*n)&~7u)+7)/8,(sb*n-((sp.top*n)&~7u)+7)/8,1);
                }
                if(profile_modes && raster_queries){
                    vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,raster_queries,q+6+flight_mode_count);
                    flight_modes[flight_mode_count++]=fast_mode;
                }
                emitted=true;++raster_dispatches;
            }
        }
        if(derived){
            VkMemoryBarrier shaded{VK_STRUCTURE_TYPE_MEMORY_BARRIER};shaded.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;shaded.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&shaded,0,nullptr,0,nullptr);++raster_barriers;
            vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,use_fast?ensure_raster_fast_pipeline(4):ensure_raster_exact_pipeline(0));
            const unsigned zstride=batch_parameters[8]?batch_parameters[8]:batch_parameters[7];
            const std::array<unsigned,12> down{0xFFFFFFFCu,plane_base(unsigned(hires.color)),batch_color,batch_parameters[7],plane_base(unsigned(hires.depth)),batch_left,batch_top,batch_right,batch_bottom,n,batch_depths?batch_depth:0u,zstride};
            vkCmdPushConstants(command,pipeline_layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(down),down.data());
            vkCmdDispatch(command,(batch_right-batch_left+7)/8,(batch_bottom-batch_top+7)/8,1);++raster_dispatches;
        }
        if(raster_queries)vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,raster_queries,q+5);
        // Original rectangle whose enlarged samples changed (shaded or copied
        // from the original buffer): converted to BGRA for presentation.
        std::optional<std::array<unsigned,4>> present;
        if(hires.color>=0 && hires.image<kImages){
            const auto grow=[&](unsigned l,unsigned t,unsigned r,unsigned b){if(l>=r || t>=b)return;if(!present)present=std::array<unsigned,4>{l,t,r,b};else{auto& p=*present;p={std::min(p[0],l),std::min(p[1],t),std::max(p[2],r),std::max(p[3],b)};}};
            // The whole plane: the image being filled lacks the previous batch's changes.
            const auto& plane=planes[unsigned(hires.color)];grow(0,0,plane.width,plane.rows);
        }
        if(present){
            if(!derived){
                VkMemoryBarrier shaded{VK_STRUCTURE_TYPE_MEMORY_BARRIER};shaded.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;shaded.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
                vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&shaded,0,nullptr,0,nullptr);++raster_barriers;
            }
            vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,use_fast?ensure_raster_fast_pipeline(4):ensure_raster_exact_pipeline(0));
            const auto& r=*present;
            static const unsigned edge_aa=std::getenv("KON_NO_EDGE_AA")?0u:1u;
#ifdef __ANDROID__
            constexpr unsigned output_rgba=1u;
#else
            constexpr unsigned output_rgba=0u;
#endif
            const std::array<unsigned,12> convert{0xFFFFFFFDu,plane_base(unsigned(hires.color)),hires.image*kPlaneWords,batch_parameters[7]*n,batch_parameters[9],r[0]*n,r[1]*n,r[2]*n,r[3]*n,edge_aa,output_rgba,0u};
            vkCmdPushConstants(command,pipeline_layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(convert),convert.data());
            vkCmdDispatch(command,((r[2]-r[0])*n+7)/8,((r[3]-r[1])*n+7)/8,1);++raster_dispatches;
        }
        if(uma_shared){
            if(raster_queries)vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,raster_queries,q+2);
            VkMemoryBarrier readback{VK_STRUCTURE_TYPE_MEMORY_BARRIER};readback.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;readback.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&readback,0,nullptr,0,nullptr);
            if(raster_queries)vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,raster_queries,q+3);
        }else{
            VkMemoryBarrier copy{VK_STRUCTURE_TYPE_MEMORY_BARRIER};copy.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;copy.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&copy,0,nullptr,0,nullptr);
            if(raster_queries)vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,raster_queries,q+2);
            std::vector<VkBufferCopy> outputs{{batch_color*4,batch_color*4,VkDeviceSize(batch_colors)*4}};if(batch_depths)outputs.push_back({batch_depth*4,batch_depth*4,VkDeviceSize(batch_depths)*4});
            for(const auto& packet:batch_packets){outputs.push_back({VkDeviceSize(packet.header+31)*4,VkDeviceSize(packet.header+31)*4,4});outputs.push_back({VkDeviceSize(packet.stats)*4,VkDeviceSize(packet.stats)*4,32});}
            vkCmdCopyBuffer(command,raster_buffer,buffer,outputs.size(),outputs.data());
            VkMemoryBarrier readback{VK_STRUCTURE_TYPE_MEMORY_BARRIER};readback.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT|VK_ACCESS_SHADER_WRITE_BIT;readback.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&readback,0,nullptr,0,nullptr);
            if(raster_queries)vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,raster_queries,q+3);
        }
        stage(2);finish_submission(hires,command,fence,derived?n*n:1u);stage(3);
        for(auto& [token,e]:texture_cache)if(e.used==recording_generation)e.on_device=true;
        if(submit_split)note_submit(false);
    }
    void finish_submission(const HiresPlan& hires,VkCommandBuffer command,VkFence fence,unsigned samples){
        checked(vkEndCommandBuffer(command),"Finish raster batch");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;checked(submit_queue(submit,fence),"Submit raster batch");batch_inflight=true;
        flight.generation=recording_generation;flight.slot=batch_slot;flight.color=batch_color;flight.depth=batch_depth;flight.colors=batch_colors;flight.depths=batch_depths;flight.packets.swap(batch_packets);flight.parameters=batch_parameters;
        flight.color_plane=hires.color;flight.depth_plane=hires.depth;flight.image=hires.image;flight.samples=samples;flight.scale=scale;flight.touched=0;flight.sampled=hires.color>=0 && hires.image<kImages;flight.direct={};
        flight.words_pending=flight.depth_discarded=flight.color_cleared=flight.depth_cleared=flight.color_upload_skipped=flight.depth_upload_skipped=false;flight.color_dirty=flight.depth_dirty=true;flight.rect={};
        reset_skip_uploads();
    }
    NativeGpuRasterBatch collect_batch(){
        NativeGpuRasterBatch result;if(!batch_inflight)return result;
        batch_inflight=false;checked(vkWaitForFences(device,1,&batch_fences[flight.slot],VK_TRUE,5000000000ull),"Wait raster batch");
        if(raster_queries){std::array<std::uint64_t,6+kMaxSegments> v{};checked(vkGetQueryPoolResults(device,raster_queries,flight.slot*query_stride(),6+flight_mode_count,sizeof(v),v.data(),sizeof(std::uint64_t),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT),"Read raster batch timestamps");
            const auto wrap=timestamp_bits==64?~std::uint64_t{}:((std::uint64_t{1}<<timestamp_bits)-1u);const auto ns=[&](unsigned a,unsigned b){return static_cast<std::uint64_t>(double((v[b]-v[a])&wrap)*timestamp_period);};
            raster_upload_ns+=ns(0,1);raster_shade_ns+=ns(1,2);raster_readback_ns+=ns(2,3);
            if(profile_modes){
                for(unsigned i=0;i<flight_mode_count;++i){
                    const unsigned mode=flight_modes[i];
                    mode_ns[mode]+=ns(i?5+i:4,6+i);
                    ++mode_calls[mode];
                }
                if(++mode_batches==120){
                    for(unsigned m=0;m<mode_ns.size();++m)if(mode_calls[m])
                        std::cout<<"gpu_mode batches=120 mode="<<m<<" calls="<<mode_calls[m]<<" total_us="<<mode_ns[m]/1000<<'\n';
                    mode_ns={};mode_calls={};mode_batches=0;
                }
            }
            // Diagnostic (KON_GPU_SPLIT): original, enlarged and conversion passes.
            static const bool split=std::getenv("KON_GPU_SPLIT")!=nullptr;
            if(split){split_ns[0]+=ns(1,4);split_ns[1]+=ns(4,5);split_ns[2]+=ns(5,2);
                if(++split_batches%500==0){
                    std::cout<<"gpu_split batches=500 native_us="<<split_ns[0]/500000<<" hires_us="<<split_ns[1]/500000<<" convert_us="<<split_ns[2]/500000<<'\n';
#ifdef __ANDROID__
                    __android_log_print(ANDROID_LOG_INFO,"kon","vk_split b=500 scale=%u native_us=%llu hires_us=%llu conv_us=%llu",scale,static_cast<unsigned long long>(split_ns[0]/500000),static_cast<unsigned long long>(split_ns[1]/500000),static_cast<unsigned long long>(split_ns[2]/500000));
#endif
                    split_ns={};}}
        }
        auto* words=static_cast<std::uint32_t*>(mapped);
        for(const auto& packet:flight.packets){if(words[packet.header+31])throw std::runtime_error("GPU batch rejected coordinates before guest commit");
            const auto count=[&](unsigned n){return std::uint64_t(words[packet.stats+n*2])|(std::uint64_t(words[packet.stats+n*2+1])<<32u);};
            // Derived batches counted enlarged samples: back to original pixels.
            result.stats.covered+=count(0)/flight.samples;result.stats.alpha+=count(1)/flight.samples;result.stats.depth+=count(2)/flight.samples;result.stats.drawn+=count(3)/flight.samples;
        }
        result.words_pending=flight.words_pending;result.depth_discarded=flight.depth_discarded;
        result.parameters=flight.parameters;result.draws=flight.packets.size();
        if(flight.words_pending){
            const unsigned bytes=flight.parameters[9]==3?4u:2u;
            result.pending_color_bytes=std::size_t(flight.colors)*bytes;
            result.pending_depth_bytes=flight.depth_discarded?0u:std::size_t(flight.depths)*2u;
        }else{
            result.color_words={words+flight.color,flight.colors};result.depth_words={words+flight.depth,flight.depths};
        }
        // Hardware batches do not count samples: report the area they covered.
        result.stats.covered+=flight.touched;result.stats.drawn+=flight.touched;
        // The enlarged planes now match these original words, unless the
        // internal scale changed while the batch was in flight.
        if(flight.scale!=scale)flight.color_plane=flight.depth_plane=-1;
        if(flight.color_plane>=0){
            auto& plane=planes[unsigned(flight.color_plane)];
            if(flight.words_pending){
                const bool steady_lazy=plane.words_pending && plane.valid && plane.snapshot.size()>=flight.colors;
                if(!steady_lazy){
                    if(flight.color_upload_skipped){
                        if(plane.snapshot.size()<flight.colors)plane.snapshot.resize(flight.colors,0u);
                    }else if(flight.color_dirty || plane.snapshot.size()<flight.colors){
                        plane.snapshot.assign(words+flight.color,words+flight.color+flight.colors);
                    }
                }
                const auto& r=flight.rect;
                if(plane.words_pending){
                    plane.pending_rect={std::min(plane.pending_rect[0],r[0]),std::min(plane.pending_rect[1],r[1]),
                                        std::max(plane.pending_rect[2],r[2]),std::max(plane.pending_rect[3],r[3])};
                    plane.pending_words_count=std::max(plane.pending_words_count,std::size_t(flight.colors));
                }else{
                    plane.pending_rect=r;plane.pending_words_count=flight.colors;
                }
                plane.pending_addr=flight.parameters[28];plane.pending_stride=flight.parameters[7];
                plane.pending_zstride=flight.parameters[8]?flight.parameters[8]:flight.parameters[7];
                plane.pending_format=flight.parameters[9];
                plane.pending_partner=flight.depth_plane>=0?unsigned(flight.depth_plane):0u;
                plane.words_pending=true;plane.depth_discarded=false;
            }else{
                plane.snapshot.assign(words+flight.color,words+flight.color+flight.colors);
                plane.words_pending=false;plane.pending_words_count=0;plane.pending_rect={};
            }
            plane.valid=true;plane.shown=flight.image;plane.sampled=flight.sampled;plane.direct=std::move(flight.direct);
        }
        if(flight.depth_plane>=0 && flight.depths){
            auto& plane=planes[unsigned(flight.depth_plane)];
            if(flight.depth_discarded){
                plane.valid=false;plane.words_pending=false;plane.depth_discarded=true;plane.pending_words_count=0;plane.pending_rect={};
            }else if(flight.words_pending){
                const bool steady_lazy=plane.words_pending && plane.valid && plane.snapshot.size()>=flight.depths;
                if(!steady_lazy){
                    if(flight.depth_upload_skipped){
                        if(plane.snapshot.size()<flight.depths)plane.snapshot.resize(flight.depths,0u);
                    }else if(flight.depth_dirty || plane.snapshot.size()<flight.depths){
                        plane.snapshot.assign(words+flight.depth,words+flight.depth+flight.depths);
                    }
                }
                const auto& r=flight.rect;
                if(plane.words_pending && !flight.depth_cleared){
                    plane.pending_rect={std::min(plane.pending_rect[0],r[0]),std::min(plane.pending_rect[1],r[1]),
                                        std::max(plane.pending_rect[2],r[2]),std::max(plane.pending_rect[3],r[3])};
                    plane.pending_words_count=std::max(plane.pending_words_count,std::size_t(flight.depths));
                }else{
                    plane.pending_rect=r;plane.pending_words_count=flight.depths;
                }
                plane.pending_addr=flight.parameters[29];plane.pending_stride=flight.parameters[7];
                plane.pending_zstride=flight.parameters[8]?flight.parameters[8]:flight.parameters[7];
                plane.pending_format=flight.parameters[9];
                plane.pending_partner=flight.color_plane>=0?unsigned(flight.color_plane):0u;
                plane.words_pending=true;plane.depth_discarded=false;plane.valid=true;
            }else{
                plane.snapshot.assign(words+flight.depth,words+flight.depth+flight.depths);
                plane.words_pending=false;plane.depth_discarded=false;plane.pending_words_count=0;plane.pending_rect={};plane.valid=true;
            }
        }
        flight.color_plane=flight.depth_plane=-1;flight.direct={};flight.words_pending=flight.depth_discarded=flight.color_upload_skipped=flight.depth_upload_skipped=false;
        ++completed;++completed_raster;return result;
    }
    NativeGpuRasterStats raster(std::span<std::uint32_t> colors,std::span<std::uint32_t> depths,
        std::span<const std::uint32_t> texture,std::span<const NativeGpuRasterTriangle> jobs,
        const std::array<std::uint32_t,32>& input
#if defined(__ANDROID__) && defined(__aarch64__)
        ,std::vector<NativeGpuRasterTriangle>* jobs_owner=nullptr,bool jobs_prevalidated=false
#endif
        ){
        if(!batch_active && !precise_raster)throw std::runtime_error("Native exact single-draw raster needs Vulkan int64 support");
        auto point=measure?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
        const auto account=[&](std::uint64_t& total){if(measure){const auto now=std::chrono::steady_clock::now();total+=std::chrono::duration_cast<std::chrono::nanoseconds>(now-point).count();point=now;}};
        auto p=input;const auto left=p[21],top=p[22],right=p[23],bottom=p[24];
        if(!p[7] || p[7]>2044 || left>right || top>bottom || right>p[7] || bottom>1024 || p[9]>3 || (p[11]&~127u))throw std::runtime_error("Invalid Vulkan raster state");
        // Encoded jobs and clear hints apply to this call only, whatever its outcome.
        const auto encoded=encoded_jobs;encoded_jobs={};
        const auto clear_hint=owner?owner->take_clear_hint():NativeGpuClearHint{};
        const auto hires=hires_texels;const unsigned hires_factor=hires_scale;const auto hires_key=hires_token|0x80000000u;hires_texels={};hires_scale=0;
        if(left==right || top==bottom || jobs.empty())return {};
        const auto color_need=std::size_t(bottom-1)*p[7]+right;
        static const bool exact_displayed=std::getenv("KON_EXACT_DISPLAYED")!=nullptr;
        const bool allow_load_clear=!(owner && owner->batch_options().disable_load_op_clear) && !exact_displayed;
        const bool hw_clear_eligible=batch_active && graphics && graphics->scale()==scale &&
            allow_load_clear && displayed(p[28]) && p[9]==0u &&
            clear_hint.width>=NativeVulkanGraphics::kWidth && clear_hint.height>=NativeVulkanGraphics::kHeight &&
            p[23]<=NativeVulkanGraphics::kWidth && p[24]<=NativeVulkanGraphics::kHeight;
        const bool skip_color_upload=hw_clear_eligible && clear_hint.full_color && colors.empty() && p[10]!=0xFFFFu;
        const bool needs_depth=(p[11]&8u)!=0u || (p[11]&16u)!=0u;
        const auto depth_need=(needs_depth && p[8])?std::size_t(bottom-1)*p[8]+right:std::size_t(0);
        const bool skip_depth_upload=hw_clear_eligible && clear_hint.full_depth && depths.empty() && needs_depth && p[8] && right<=p[8];
        if((!skip_color_upload && colors.size()<color_need) ||
           ((p[11]&8u) && (!p[8] || right>p[8] || (!skip_depth_upload && depths.size()<depth_need))))
            throw std::runtime_error("Vulkan raster output exceeds storage");
        if((p[11]&1) && (!p[18] || !p[19] || p[18]>512 || p[19]>512 || texture.size()!=std::size_t(p[18])*p[19]))throw std::runtime_error("Vulkan raster texture range mismatch");
        const bool prevalidated=encoded.size()==jobs.size()*kFixedJobWords;
        const bool deferred=batch_active && graphics && graphics->scale()==scale; // validated by the hardware path or materialize_deferred
        if(!prevalidated && !deferred)for(const auto& job:jobs)validate_raster_job(job,(p[11]&1)!=0,left,top,right,bottom);
        // A batch shades through its global tile table: per-draw bins unused.
        if(batch_active){static const std::vector<unsigned> none;
            // Cache hits of a draw that fails capacity validation must not keep
            // the current generation: the draw is not in this batch.
            struct HitsGuard {Impl& impl;bool committed=false;~HitsGuard(){if(!committed)impl.rollback_texture_uses();else impl.texture_uses.clear();}} guard{*this};
            texture_uses.clear();
            // Enlarged texture for the internal-resolution pass (texture cache ring; skipped when it cannot fit now).
            unsigned hires_offset=0;
            if((p[11]&1) && hires_factor && hires.size()==std::size_t(p[18])*p[19]*hires_factor*hires_factor)hires_offset=cached_texture(hires,hires_key);
            const auto stats=record_raster(colors,depths,texture,jobs,input,none,none,0,prevalidated?encoded:std::span<const std::uint32_t>{},hires_offset,hires_offset?hires_factor:0u,
                                           skip_color_upload,color_need,clear_hint.color_word,
                                           skip_depth_upload,depth_need,clear_hint.depth_word
#if defined(__ANDROID__) && defined(__aarch64__)
                                           ,jobs_owner
#endif
            );
            guard.committed=true;
            if(graphics && graphics->scale()==scale){
                if(!displayed(input[28]))graphics->reject("offscreen");
                else if(clear_hint.full_color || clear_hint.full_depth){
                    graphics->append_clear(input,jobs,clear_hint,allow_load_clear);
                }
                // Otherwise the base texture, as staged by record_raster.
#if defined(__ANDROID__) && defined(__aarch64__)
                else if(hires_offset)graphics->append(input,jobs,hires_offset,hires_factor,hires_key,true,jobs_prevalidated);
                else graphics->append(input,jobs,static_cast<const std::uint32_t*>(mapped)[batch_packets.back().header+2],1,input[30],false,jobs_prevalidated);
#else
                else if(hires_offset)graphics->append(input,jobs,hires_offset,hires_factor,hires_key,true);
                else graphics->append(input,jobs,static_cast<const std::uint32_t*>(mapped)[batch_packets.back().header+2],1,input[30],false);
#endif
            }
            return stats;}
        // Counting sort into reused flat arrays: no per-tile heap allocation,
        // and each tile keeps ascending (original) job order.
        const auto tx=(right-left+15)/16,ty=(bottom-top+15)/16;auto& fill=bin_fill;fill.assign(std::size_t(tx)*ty,0);
        const auto tiles_of=[&](const NativeGpuRasterTriangle& job,auto&& visit){const auto& b=job.state;
            for(unsigned y=(b[1]-top)/16;y<=(b[3]-1-top)/16;++y)for(unsigned x=(b[0]-left)/16;x<=(b[2]-1-left)/16;++x)visit(y*tx+x);};
        for(const auto& job:jobs)tiles_of(job,[&](unsigned tile){++fill[tile];});
        auto& bounds=bin_bounds;auto& indices=bin_indices;bounds.resize(fill.size()*2);unsigned total=0;
        for(std::size_t t=0;t<fill.size();++t){bounds[t*2]=total;bounds[t*2+1]=fill[t];total+=fill[t];fill[t]=bounds[t*2];
            const auto tx0=left+unsigned(t%tx)*16,ty0=top+unsigned(t/tx)*16;tile_job_pixels+=std::uint64_t(bounds[t*2+1])*(std::min(tx0+16,right)-tx0)*(std::min(ty0+16,bottom)-ty0);}
        indices.resize(total);for(unsigned n=0;n<jobs.size();++n)tiles_of(jobs[n],[&](unsigned tile){indices[fill[tile]++]=n;});
        if(measure && !completed_raster){unsigned largest=0;for(std::size_t t=0;t<bounds.size();t+=2)largest=std::max(largest,bounds[t+1]);std::cout<<"raster_jobs="<<jobs.size()<<" tile_indices="<<indices.size()<<" bins="<<bounds.size()/2<<" max_jobs_per_tile="<<largest<<" output_pixels="<<std::size_t(right-left)*(bottom-top)<<'\n';}
        constexpr std::size_t stats_count=8;std::size_t cursor=32;
        const auto reserve=[&](std::size_t words){const auto offset=cursor;cursor+=words;return static_cast<unsigned>(offset);};
        p[0]=reserve(colors.size());p[1]=reserve(depths.size());p[2]=reserve(texture.size());if(cursor&1)++cursor;
        p[3]=reserve(jobs.size()*kFixedJobWords);p[4]=reserve(stats_count);p[5]=reserve(bounds.size());p[6]=reserve(indices.size());p[25]=tx;p[26]=static_cast<unsigned>(jobs.size());p[31]=0;
        if(cursor>layout.raster_words)throw std::runtime_error("Vulkan raster packet exceeds bounded storage");

        account(times.bin_ns);
        if(batch_inflight)throw std::runtime_error("GPU staging is owned by a submitted batch");
        checked(vkResetCommandPool(device,pool,0),"Reset raster commands");checked(vkResetFences(device,1,&fence),"Reset raster fence");
        auto* words=static_cast<std::uint32_t*>(mapped);std::memcpy(words,p.data(),sizeof(p));
        std::memcpy(words+p[0],colors.data(),colors.size_bytes());if(!depths.empty())std::memcpy(words+p[1],depths.data(),depths.size_bytes());
        if(!texture.empty())std::memcpy(words+p[2],texture.data(),texture.size_bytes());for(std::size_t n=0;n<jobs.size();++n)write_fixed_job(words+p[3]+n*kFixedJobWords,jobs[n],(p[11]&1) && !(p[11]&2));
        std::memset(words+p[4],0,stats_count*4);
        std::memcpy(words+p[5],bounds.data(),bounds.size()*4);std::memcpy(words+p[6],indices.data(),indices.size()*4);
        account(times.upload_ns);
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;checked(vkBeginCommandBuffer(command,&begin),"Begin ordered native raster");
        if(uma_shared){
            colors_valid=depths_valid=texture_valid=false;
            VkMemoryBarrier upload{VK_STRUCTURE_TYPE_MEMORY_BARRIER};upload.srcAccessMask=VK_ACCESS_HOST_WRITE_BIT;upload.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&upload,0,nullptr,0,nullptr);
        }else{
            VkMemoryBarrier upload{VK_STRUCTURE_TYPE_MEMORY_BARRIER};upload.srcAccessMask=VK_ACCESS_HOST_WRITE_BIT;upload.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&upload,0,nullptr,0,nullptr);
            const auto same=[](const auto& cache,const auto& values){return cache.size()==values.size() && kon::bytes_equal(cache.data(),values.data(),values.size()*sizeof(values[0]));};
            const bool keep_colors=colors_valid && same(cached_raster_colors,colors);
            const bool keep_depths=depths_valid && cached_depth_offset==p[1] && same(cached_raster_depths,depths);
            const bool keep_texture=texture_valid && cached_texture_offset==p[2] && same(cached_raster_texture,texture);
            std::vector<VkBufferCopy> inputs{{0,0,32u*4}};
            if(!keep_colors)inputs.push_back({VkDeviceSize(p[0])*4,VkDeviceSize(p[0])*4,colors.size_bytes()});
            if(!keep_depths && !depths.empty())inputs.push_back({VkDeviceSize(p[1])*4,VkDeviceSize(p[1])*4,depths.size_bytes()});
            if(!keep_texture && !texture.empty())inputs.push_back({VkDeviceSize(p[2])*4,VkDeviceSize(p[2])*4,texture.size_bytes()});
            inputs.push_back({VkDeviceSize(p[3])*4,VkDeviceSize(p[3])*4,VkDeviceSize(cursor-p[3])*4});
            colors_valid=depths_valid=texture_valid=false;
            vkCmdCopyBuffer(command,buffer,raster_buffer,inputs.size(),inputs.data());
            VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER};ready.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;ready.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&ready,0,nullptr,0,nullptr);
        }
        vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,ensure_raster_exact_pipeline(0));vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline_layout,0,1,&raster_set,0,nullptr);
        const std::array<unsigned,12> push{};vkCmdPushConstants(command,pipeline_layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(push),push.data());vkCmdDispatch(command,(right-left+7)/8,(bottom-top+7)/8,1);
        if(uma_shared){
            VkMemoryBarrier readback{VK_STRUCTURE_TYPE_MEMORY_BARRIER};readback.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;readback.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&readback,0,nullptr,0,nullptr);
        }else{
            VkMemoryBarrier copy{VK_STRUCTURE_TYPE_MEMORY_BARRIER};copy.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;copy.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&copy,0,nullptr,0,nullptr);
            std::vector<VkBufferCopy> outputs{{31u*4,31u*4,4},{VkDeviceSize(p[0])*4,VkDeviceSize(p[0])*4,colors.size_bytes()},{VkDeviceSize(p[4])*4,VkDeviceSize(p[4])*4,stats_count*4}};
            if(!depths.empty())outputs.push_back({VkDeviceSize(p[1])*4,VkDeviceSize(p[1])*4,depths.size_bytes()});
            vkCmdCopyBuffer(command,raster_buffer,buffer,outputs.size(),outputs.data());
            VkMemoryBarrier readback{VK_STRUCTURE_TYPE_MEMORY_BARRIER};readback.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT|VK_ACCESS_SHADER_WRITE_BIT;readback.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&readback,0,nullptr,0,nullptr);
        }
        checked(vkEndCommandBuffer(command),"Finish native raster");account(times.record_ns);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        checked(submit_queue(submit,fence),"Submit native raster");account(times.submit_ns);checked(vkWaitForFences(device,1,&fence,VK_TRUE,5000000000ull),"Wait exact native raster");account(times.wait_ns);
        if(words[31])throw std::runtime_error("Vulkan raster rejected texture coordinate before VRAM commit");
        const auto count=[&](unsigned n){return std::uint64_t(words[p[4]+n*2])|(std::uint64_t(words[p[4]+n*2+1])<<32u);};
        NativeGpuRasterStats result{count(0),count(1),count(2),count(3)};
        std::memcpy(colors.data(),words+p[0],colors.size_bytes());if(!depths.empty())std::memcpy(depths.data(),words+p[1],depths.size_bytes());
        cached_raster_colors.assign(colors.begin(),colors.end());cached_raster_depths.assign(depths.begin(),depths.end());cached_raster_texture.assign(texture.begin(),texture.end());
        cached_depth_offset=p[1];cached_texture_offset=p[2];colors_valid=depths_valid=texture_valid=true;
        account(times.download_ns);++completed;++completed_raster;return result;
    }

    NativeGpuTriangleStats triangles(std::span<std::uint32_t> pixels,unsigned stride,
        std::span<const NativeGpuFlatTriangle> jobs,unsigned left,unsigned top,unsigned right,unsigned bottom,std::uint32_t mask){
        if(pixels.empty() || !stride || stride>2044u || left>right || top>bottom || right>stride || bottom>1024u ||
           (left<right && top<bottom && (std::uint64_t(bottom-1)*stride+right)>pixels.size()) ||
           pixels.size()*3ull+jobs.size()*16ull>vulkan_storage::kChunkWords)throw std::runtime_error("Invalid GPU triangle storage range");
        // Restrict coordinates so every signed 32-bit edge product/sum is
        // bounded below INT32_MAX, including the entire 1024-pixel viewport.
        // Validation covers the complete batch before touching mapped storage.
        for(const auto& t:jobs){
            for(auto v:t.xy)if(v< -8192 || v>8191)throw std::runtime_error("GPU triangle coordinate outside exact integer range");
            const auto& v=t.xy;
            const auto area=std::int64_t(v[2]-v[0])*(v[5]-v[1])-std::int64_t(v[3]-v[1])*(v[4]-v[0]);
            unsigned inclusive=0;for(unsigned n=0;n<3;++n){const unsigned a=n*2,b=((n+1)%3)*2;if(v[b+1]<v[a+1] || (v[b+1]==v[a+1] && v[b]>v[a]))inclusive|=1u<<n;}
            if(area<=0 || t.edge_mask!=inclusive || t.alpha_pass>1 || t.left<left || t.top<top || t.right>right || t.bottom>bottom || t.left>t.right || t.top>t.bottom)throw std::runtime_error("Invalid normalized GPU triangle");
        }
        if(jobs.empty() || left==right || top==bottom)return {};
        if(batch_inflight)throw std::runtime_error("GPU staging is owned by a submitted batch");
        checked(vkResetCommandPool(device,pool,0),"Reset triangle commands");checked(vkResetFences(device,1,&fence),"Reset triangle fence");
        std::memcpy(mapped,pixels.data(),pixels.size_bytes());
        const auto n=static_cast<unsigned>(pixels.size());
        auto* words=static_cast<std::uint32_t*>(mapped);
        std::memcpy(words+3u*n,jobs.data(),jobs.size_bytes());
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        checked(vkBeginCommandBuffer(command,&begin),"Begin ordered native triangles");
        VkMemoryBarrier upload{VK_STRUCTURE_TYPE_MEMORY_BARRIER};upload.srcAccessMask=VK_ACCESS_HOST_WRITE_BIT;upload.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&upload,0,nullptr,0,nullptr);
        vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,ensure_triangle_pipeline());vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline_layout,0,1,&descriptor_set,0,nullptr);
        const std::array<unsigned,8> params{n,stride,left,top,right,bottom,static_cast<unsigned>(jobs.size()),mask};
        vkCmdPushConstants(command,pipeline_layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(params),params.data());
        vkCmdDispatch(command,(right-left+63u)/64u,bottom-top,1);
        VkMemoryBarrier readback{VK_STRUCTURE_TYPE_MEMORY_BARRIER};readback.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;readback.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&readback,0,nullptr,0,nullptr);
        checked(vkEndCommandBuffer(command),"End native triangles");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        checked(submit_queue(submit,fence),"Submit native triangles");checked(vkWaitForFences(device,1,&fence,VK_TRUE,5000000000ull),"Wait native triangles");
        NativeGpuTriangleStats stats;for(unsigned y=top;y<bottom;++y)for(unsigned x=left;x<right;++x){const auto offset=n+2u*(y*stride+x);stats.covered+=words[offset];stats.alpha_rejected+=words[offset+1u];}
        std::memcpy(pixels.data(),mapped,pixels.size_bytes());++completed;++completed_triangles;return stats;
    }

};
NativeVulkanClear::NativeVulkanClear(bool measure,bool prefer_cached_reads,std::string adapter_selector):impl_(std::make_unique<Impl>()){impl_->owner=this;impl_->measure=measure;impl_->prefer_cached_reads=prefer_cached_reads;impl_->selector=native_gpu_selector(std::move(adapter_selector));impl_->initialize();
    set_opt_hooks(impl_.get(),
        [](void* ctx){return static_cast<Impl*>(ctx)->materialize_vram();},
        [](void* ctx){return static_cast<const Impl*>(ctx)->has_pending_vram();},
        [](void* ctx){static_cast<Impl*>(ctx)->notify_depth_needed();});
#if defined(__ANDROID__) || defined(_WIN32)
    if(impl_->window_share)impl_->window_share.raster=this;
#endif
}
NativeVulkanClear::~NativeVulkanClear()=default;
void NativeVulkanClear::clear(std::span<std::uint32_t> pixels,unsigned stride,std::span<const NativeGpuClearRectangle> rectangles){impl_->clear(pixels,stride,rectangles);}
NativeGpuTriangleStats NativeVulkanClear::triangles(std::span<std::uint32_t> pixels,unsigned stride,std::span<const NativeGpuFlatTriangle> jobs,unsigned left,unsigned top,unsigned right,unsigned bottom,std::uint32_t mask){return impl_->triangles(pixels,stride,jobs,left,top,right,bottom,mask);}
void NativeVulkanClear::begin_batch(){impl_->begin_batch();}
NativeGpuRasterBatch NativeVulkanClear::end_batch(){return impl_->end_batch();}
void NativeVulkanClear::submit_batch(){impl_->submit_batch();}
std::array<std::uint64_t,6> NativeVulkanClear::profile()const{return {impl_->raster_upload_ns,impl_->raster_shade_ns,impl_->raster_readback_ns,impl_->raster_dispatches,impl_->raster_barriers,impl_->tile_job_pixels};}
NativeGpuRasterBatch NativeVulkanClear::collect_batch(){return impl_->collect_batch();}
bool NativeVulkanClear::batch_ready(){return !impl_->batch_inflight || impl_->vkGetFenceStatus(impl_->device,impl_->batch_fences[impl_->flight.slot])==VK_SUCCESS;}
void NativeVulkanClear::set_encoded_jobs(std::span<const std::uint32_t> words){impl_->encoded_jobs=words;}
bool NativeVulkanClear::wants_encoded_jobs()const{return !impl_->hardware_draws.load(std::memory_order_relaxed);}
void NativeVulkanClear::set_pipeline_cache_path(const std::filesystem::path& path){vk_pipeline_cache_file()=path;}
void NativeVulkanClear::set_fast_raster(bool enabled){impl_->fast_raster=enabled || !impl_->precise_raster;}
bool NativeVulkanClear::fast_raster()const{return impl_->fast_raster;}
bool NativeVulkanClear::exact_raster_supported()const{return impl_->precise_raster;}
bool NativeVulkanClear::set_internal_scale(unsigned scale){
    if(scale<1 || scale>Impl::kMaxScale)return false;
    if(scale!=impl_->scale){impl_->save_new_pipelines();impl_->scale=scale;for(auto& plane:impl_->planes){plane.key=0;plane.valid=plane.sampled=false;plane.words_pending=plane.depth_discarded=false;plane.pending_words_count=0;plane.pending_rect={};plane.direct={};plane.snapshot.clear();}}
    return true;
}
void NativeVulkanClear::prepare_batch(){impl_->prepare_batch_now();}
void NativeVulkanClear::set_direct_present(bool enabled){
    // KON_LEGACY_SCANOUT=1 keeps the conversion to samples (comparisons), and
    // captures of the presented image read those samples.
    static const bool samples_only=[]{const char* legacy=std::getenv("KON_LEGACY_SCANOUT");return (legacy && *legacy && std::strcmp(legacy,"0")) || std::getenv("KON_PRESENT_CAPTURE_DIR");}();
    impl_->direct_present.store(enabled && !samples_only,std::memory_order_relaxed);
}
unsigned NativeVulkanClear::internal_scale()const{return impl_->scale;}
void NativeVulkanClear::set_hires_texture(std::span<const std::uint32_t> texels,unsigned scale,std::uint32_t token){impl_->hires_texels=texels;impl_->hires_scale=scale;impl_->hires_token=token;}
void NativeVulkanClear::note_display_address(std::uint32_t address){
    auto& d=impl_->display_addresses;address&=0x1FFFFFF0u;
    if(!address || d[0].load(std::memory_order_relaxed)==address || d[1].load(std::memory_order_relaxed)==address)return;
    d[impl_->display_next.fetch_add(1,std::memory_order_relaxed)&1u].store(address,std::memory_order_relaxed);
}
NativeHiresView NativeVulkanClear::hires_view(std::uint32_t address,unsigned stride){
    address&=0x1FFFFFF0u;if(impl_->scale<2 || !stride)return {};
    for(unsigned n=0;n<Impl::kPlanes;++n){const auto& plane=impl_->planes[n];
        if(plane.key!=address || plane.stride!=stride || !plane.valid || !plane.rows || plane.shown>=Impl::kImages)continue;
        const bool direct=impl_->direct_present.load(std::memory_order_relaxed);
        // The window stopped taking images after this one was drawn.
        if(!plane.sampled && !(direct && plane.direct) && !impl_->read_presented(n))return {};
        NativeHiresView view{plane.sampled?impl_->host_samples(plane):nullptr,plane.snapshot,impl_->scale,plane.stride,plane.width,plane.rows,&impl_->plane_readers[plane.shown],Impl::kPresentRgba};
        if(direct){view.present_image=plane.direct;view.read_samples=[impl=impl_.get(),n]{return impl->read_presented(n);};}
        return view;
    }
    return {};
}
NativeGpuRasterStats NativeVulkanClear::raster(std::span<std::uint32_t> colors,std::span<std::uint32_t> depths,std::span<const std::uint32_t> texture,std::span<const NativeGpuRasterTriangle> jobs,const std::array<std::uint32_t,32>& parameters){return impl_->raster(colors,depths,texture,jobs,parameters);}
#if defined(__ANDROID__) && defined(__aarch64__)
NativeGpuRasterStats NativeVulkanClear::raster(std::span<std::uint32_t> colors,std::span<std::uint32_t> depths,std::span<const std::uint32_t> texture,std::span<const NativeGpuRasterTriangle> jobs,const std::array<std::uint32_t,32>& parameters,std::vector<NativeGpuRasterTriangle>* jobs_owner,bool jobs_prevalidated){return impl_->raster(colors,depths,texture,jobs,parameters,jobs_owner,jobs_prevalidated);}
#endif
std::uint64_t NativeVulkanClear::raster_submissions()const{return impl_->completed_raster;}
bool NativeVulkanClear::raster_supported()const{return true;}
std::uint64_t NativeVulkanClear::triangle_submissions()const{return impl_->completed_triangles;}
const std::string& NativeVulkanClear::adapter()const{return impl_->name;}
std::uint64_t NativeVulkanClear::submissions()const{return impl_->completed;}
const NativeVulkanClear::Timings& NativeVulkanClear::timings()const{return impl_->times;}
unsigned NativeVulkanClear::memory_flags()const{return impl_->allocation_flags;}
#if defined(__ANDROID__) || defined(_WIN32)
NativeVulkanShare NativeVulkanClear::share()const{auto share=impl_->window_share;share.buffer=impl_->buffer;share.mapped=impl_->mapped;return share;}
#endif
}

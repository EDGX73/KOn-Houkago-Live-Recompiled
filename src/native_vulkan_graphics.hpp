#pragma once
// Hardware rasterization of batches at internal resolution. It shares the
// device, staging memory and command buffer of NativeVulkanClear: draws are
// collected while the batch is recorded and emitted in order inside one render
// pass. A batch with any unsupported state goes whole to the compute path, and
// planes move between both representations without losing enlarged detail.
// Included by native_vulkan_clear.cpp only.
#include "native_gpu_vertices.hpp"
#include "native_vulkan_storage.hpp"
#include "native_gpu_graphics_shader.hpp"
#include "native_present_filter.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
namespace kon {
class NativeVulkanGraphics {
public:
    struct Context {
        VkPhysicalDevice physical=nullptr;VkDevice device=nullptr;VkPipelineCache cache=nullptr;
        VkBuffer host=nullptr,planes=nullptr; // staging/scanout and enlarged compute planes
        VkPhysicalDeviceMemoryProperties memory{};VkPhysicalDeviceLimits limits{};
        PFN_vkGetPhysicalDeviceFormatProperties format_properties=nullptr;
        PFN_vkGetDeviceProcAddr get_device=nullptr;
        unsigned scale=1,plane_base=0,scanout_base=0;
    };
    static constexpr unsigned kPlanes=vulkan_storage::Layout::planes,kWidth=480,kHeight=272;
    using Rects=std::vector<std::array<unsigned,4>>;
    struct Pass {
        unsigned slot=0,color=0,depth=0,image=0;bool has_depth=false,present=false;
        unsigned width=0,rows=0,depth_width=0,depth_rows=0,stride=0,zstride=0;
        std::array<unsigned,4> rect{}; // original pixels drawn by the batch
        const Rects *color_rects=nullptr,*depth_rects=nullptr; // changed original words
        bool color_in_words=false,depth_in_words=false,edges=true,rgba=false;
        bool direct_image=false; // the window can sample an image: no conversion to host samples
        bool lazy_resolve=false; // skip resolve.comp until a host/guest reader asks for words
        bool allow_depth_dont_care=false; // allow STORE_OP_DONT_CARE on depth when fully cleared
        bool disable_load_op_clear=false; // KON_NO_LOAD_OP_CLEAR / KON_EXACT_DISPLAYED / verification
    };
    struct Image {VkImage image=nullptr;VkDeviceMemory memory=nullptr;VkImageView view=nullptr;};
    // Copies of finished color planes, read by the window's presenter while
    // later batches draw on the planes. Every image handed over keeps the pool
    // alive, so it can outlive this object (a scale change), not the device.
    struct PresentPool {
        static constexpr unsigned kImages=4;
        VkDevice device=nullptr;PFN_vkDestroyImageView destroy_view=nullptr;PFN_vkDestroyImage destroy_image=nullptr;PFN_vkFreeMemory free_memory=nullptr;
        std::array<Image,kImages> images{};std::array<std::atomic<bool>,kImages> busy{};
        PresentPool()=default;
        PresentPool(const PresentPool&)=delete;
        PresentPool& operator=(const PresentPool&)=delete;
        ~PresentPool(){close();}
        // Only when nobody reads the images any more.
        void close(){
            for(auto& i:images){if(i.view)destroy_view(device,i.view,nullptr);if(i.image)destroy_image(device,i.image,nullptr);if(i.memory)free_memory(device,i.memory,nullptr);i=Image{};}
        }
    };
    static const char* unsupported(const Context& c,bool graphics_queue){
        if(!graphics_queue)return "queue";
        const auto has=[&](VkFormat format,VkFormatFeatureFlags need){VkFormatProperties p{};c.format_properties(c.physical,format,&p);return (p.optimalTilingFeatures&need)==need;};
        if(!has(kColor,VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT|VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT))return "565";
        if(!has(kDepth,VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT))return "d16";
        if(c.limits.maxPerStageDescriptorStorageBuffers<3 || c.limits.minStorageBufferOffsetAlignment>256 || c.limits.maxImageDimension2D<2048)return "limits";
        return nullptr;
    }
    explicit NativeVulkanGraphics(const Context& context):c(context){try{initialize();}catch(...){destroy();throw;}}
    ~NativeVulkanGraphics(){destroy();}
    NativeVulkanGraphics(const NativeVulkanGraphics&)=delete;
    NativeVulkanGraphics& operator=(const NativeVulkanGraphics&)=delete;
    unsigned scale()const{return c.scale;}

    void begin(unsigned slot){
        discard_uploads();active=slot;++generation;draws.clear();vertices=0;eligible=true;reason="empty";
        has_clear_color=has_clear_depth=false;clear_color_word=0;clear_depth_word=0;
        any_color_draw=any_depth_op=false;batch_full_depth_cleared=false;
        last_depth_discarded=last_depth_cleared=false;
    }
    void reject(const char* why){if(eligible){eligible=false;reason=why;}}
    bool ready()const{return eligible && (!draws.empty() || has_clear_color || has_clear_depth);}
    bool will_clear_color()const{return has_clear_color;}
    bool will_clear_depth()const{return has_clear_depth;}
    const char* rejection()const{return reason;}
    bool depth_discarded()const{return last_depth_discarded;}
    bool depth_cleared()const{return last_depth_cleared;}
    void disable_depth_dont_care(){depth_dont_care_tripped=true;}
    // Records a uniform full-screen clear hint for the open batch. When it is
    // the first operation touching color and/or depth (and LOAD_OP_CLEAR is
    // allowed), the attachment is cleared at render-pass begin instead of
    // emitting flat clear triangles.
    void append_clear(const std::array<std::uint32_t,32>& p,std::span<const NativeGpuRasterTriangle> jobs,
                      const NativeGpuClearHint& hint,bool allow_load_clear){
        if(!eligible)return;
        if(p[23]>kWidth || p[24]>kHeight)return reject("target");
        NativeGpuDrawState state{};
        if(const auto err=adapt_state(p,state);err!=NativeGpuFallback::None)return reject(native_gpu_fallback_name(err));
        const bool covers_screen=hint.width>=kWidth && hint.height>=kHeight;
        const bool wants_color=p[10]!=0xFFFFu;
        const bool wants_depth=(p[11]&16u)!=0u;
        if(hint.full_depth && covers_screen && !any_depth_op && wants_depth)batch_full_depth_cleared=true;
        if(allow_load_clear && covers_screen){
            const bool can_color=hint.full_color && !any_color_draw;
            const bool can_depth=hint.full_depth && !any_depth_op;
            if((!wants_color || can_color) && (!wants_depth || can_depth) && ((wants_color && can_color) || (wants_depth && can_depth))){
                if(wants_color && can_color){has_clear_color=true;clear_color_word=hint.color_word;}
                if(wants_depth && can_depth){has_clear_depth=true;clear_depth_word=hint.depth_word;}
                return;
            }
        }
        append(p,jobs,0,1,0,false);
    }
    // `texels`: word offset of the draw's texture in the staging buffer, kept
    // by the batch until it completes. `token` names immutable pixels (0: the
    // pixels are only known to be stable during this batch).
    void append(const std::array<std::uint32_t,32>& p,std::span<const NativeGpuRasterTriangle> jobs,
                unsigned texels,unsigned factor,std::uint32_t token,bool enlarged
#if defined(__ANDROID__) && defined(__aarch64__)
                ,bool jobs_prevalidated=false
#endif
                ){
        if(!eligible)return;
        if(p[23]>kWidth || p[24]>kHeight)return reject("target");
        Draw draw;
        if(const auto state=adapt_state(p,draw.state);state!=NativeGpuFallback::None)return reject(native_gpu_fallback_name(state));
        auto* out=static_cast<NativeGpuVertex*>(slots[active].vertices.mapped);
#if defined(__ANDROID__) && defined(__aarch64__)
        const auto count=append_validated_vertices(jobs,p,draw.state,out+vertices,kVertices-vertices,jobs_prevalidated);
#else
        const auto count=append_validated_vertices(jobs,p,draw.state,out+vertices,kVertices-vertices);
#endif
        if(count<0)return reject("geometry");
        if(!count)return;
        draw.first=unsigned(vertices);draw.count=unsigned(count);vertices+=std::size_t(count);
        // Everything that can run out of memory is made before recording.
        try{
            ensure_pipeline(draw.state);
            if(draw.state.tex){
                draw.texture=texture(p[18]*factor,p[19]*factor,texels,token,enlarged);
                if(draw.texture==kNone)return reject("textures");
            }
        }catch(const std::exception&){return reject("memory");}
        if(draw.state.colorWrite)any_color_draw=true;
        if(draw.state.depthTest || draw.state.depthWrite)any_depth_op=true;
        // Adjacent draws with one state are a single draw: order is kept.
        if(!draws.empty()){
            auto& last=draws.back();
            if(last.texture==draw.texture && key(last.state)==key(draw.state) && alpha(last.state)==alpha(draw.state) && constant(last.state)==constant(draw.state) && last.first+last.count==draw.first){last.count+=draw.count;return;}
        }
        draws.push_back(draw);
    }
    bool holds(unsigned plane)const{return images[plane].current;}
    // The compute path wrote this plane, or it was given to another buffer.
    void invalidate(unsigned plane){images[plane].current=false;}
    // The batch goes to compute instead: its new images were never filled.
    void discard_uploads(){
        for(const auto& u:uploads){auto& t=textures[u.texture];if(t.live){texture_index.erase(t.key);t.live=false;}}
        uploads.clear();
    }

    void render(VkCommandBuffer command,const Pass& pass){
        auto& slot=slots[pass.slot];
        prepare_planes(command,pass.color,pass.depth);
        upload_textures(command);
        const auto full=[](const Rects* rects){
            if(rects)for(const auto& r:*rects)if(!r[0] && !r[1] && r[2]>=kWidth && r[3]>=kHeight)return true;
            return false;
        };
        const bool full_color_rects=full(pass.color_rects);
        const bool full_depth_rects=full(pass.depth_rects);
        const bool use_clear_color=has_clear_color && !pass.disable_load_op_clear;
        const bool use_clear_depth=pass.has_depth && has_clear_depth && !pass.disable_load_op_clear;
        const bool import_color=!use_clear_color && !images[pass.color].current && pass.color_in_words;
        const bool import_depth=!use_clear_depth && pass.has_depth && !images[pass.depth].current && pass.depth_in_words;
        if(import_color || import_depth){
            const std::array<VkDescriptorBufferInfo,2> words{{{c.planes,plane_offset(pass.color),kPlaneBytes},{c.planes,plane_offset(pass.depth),kPlaneBytes}}};
            write_buffers(slot.import_set,0,words);
        }
        const bool fresh=pass.has_depth && full_color_rects && full_depth_rects;
        const bool depth_cleared=use_clear_depth || batch_full_depth_cleared || full_depth_rects;
        if(pass.has_depth && images[pass.depth].depth_undefined && !depth_cleared && !import_depth){
            depth_dont_care_tripped=true;
            images[pass.depth].depth_undefined=false;
            std::cout<<"graphics_trace warning=depth_dont_care_disabled_undefined_read\n";
        }
        const LoadOp color_load=use_clear_color?LoadOp::Clear:((fresh || full_color_rects)?LoadOp::DontCare:LoadOp::Load);
        LoadOp depth_load=LoadOp::Load;
        bool use_depth_dont_care=false;
        if(pass.has_depth){
            if(use_clear_depth)depth_load=LoadOp::Clear;
            else if(fresh || full_depth_rects || images[pass.depth].depth_undefined)depth_load=LoadOp::DontCare;
            use_depth_dont_care=pass.lazy_resolve && pass.allow_depth_dont_care && !depth_dont_care_tripped && depth_cleared && pass.depth!=pass.color;
        }else if(images[pass.depth].depth_undefined){
            depth_load=LoadOp::DontCare;
            use_depth_dont_care=true; // nothing touches depth; keep it discarded
        }
        std::array<VkClearValue,2> clear_values{};
        if(use_clear_color){
            clear_values[0].color.float32[0]=float(clear_color_word&31u)/31.0f;
            clear_values[0].color.float32[1]=float((clear_color_word>>5u)&63u)/63.0f;
            clear_values[0].color.float32[2]=float((clear_color_word>>11u)&31u)/31.0f;
            clear_values[0].color.float32[3]=1.0f;
        }
        if(use_clear_depth)clear_values[1].depthStencil={float(clear_depth_word)/65535.0f,0u};
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass=get_pass(color_load,depth_load,use_depth_dont_care);
        begin.framebuffer=framebuffer(pass.color,pass.depth);
        begin.renderArea.extent={kWidth*c.scale,kHeight*c.scale};
        if(use_clear_color || use_clear_depth){begin.clearValueCount=2u;begin.pClearValues=clear_values.data();}
        vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);
        const VkViewport viewport{0,0,float(kWidth*c.scale),float(kHeight*c.scale),0,1};vkCmdSetViewport(command,0,1,&viewport);
        const auto fill=[&](VkDescriptorSet set,unsigned div,unsigned kind,const std::array<unsigned,4>& r){
            const unsigned right=std::min(r[2],kWidth),bottom=std::min(r[3],kHeight);if(r[0]>=right || r[1]>=bottom)return;
            const VkRect2D scissor{{int(r[0]*c.scale),int(r[1]*c.scale)},{(right-r[0])*c.scale,(bottom-r[1])*c.scale}};vkCmdSetScissor(command,0,1,&scissor);
            vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,init_pipelines[kind-1]);
            vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,init_layout,0,1,&set,0,nullptr);
            const std::array<unsigned,4> push{div,pass.stride*(c.scale/div),pass.zstride*(c.scale/div),kind};
            vkCmdPushConstants(command,init_layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,16,push.data());vkCmdDraw(command,3,1,0,0);
        };
        if(import_color)fill(slot.import_set,1,1,{0,0,pass.width,pass.rows});
        if(import_depth)fill(slot.import_set,1,2,{0,0,pass.depth_width,pass.depth_rows});
        // Rectangles present in both lists are loaded by one draw.
        const Rects* active_color_rects=use_clear_color?nullptr:pass.color_rects;
        const Rects* active_depth_rects=(use_clear_depth || !pass.has_depth)?nullptr:pass.depth_rects;
        Rects depths;if(active_depth_rects)depths=*active_depth_rects;
        if(active_color_rects)for(const auto& r:*active_color_rects){
            unsigned kind=1;
            if(const auto it=std::find(depths.begin(),depths.end(),r);it!=depths.end()){depths.erase(it);kind=3;}
            fill(slot.init_set,c.scale,kind,r);
        }
        for(const auto& r:depths)fill(slot.init_set,c.scale,2,r);
        const VkRect2D whole{{0,0},{kWidth*c.scale,kHeight*c.scale}};vkCmdSetScissor(command,0,1,&whole);
        const VkDeviceSize zero=0;vkCmdBindVertexBuffers(command,0,1,&slot.vertices.buffer,&zero);
        VkPipeline bound=nullptr;unsigned bound_texture=kNone;std::array<unsigned,4> bound_alpha{kNone,0,0,0};std::uint32_t bound_constant=~0u;
        for(const auto& draw:draws){
            if(const auto pipeline=ensure_pipeline(draw.state);pipeline!=bound){vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);bound=pipeline;}
            if(draw.state.tex && draw.texture!=bound_texture){vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,draw_layout,0,1,&textures[draw.texture].set,0,nullptr);bound_texture=draw.texture;}
            if(const auto push=alpha(draw.state);push!=bound_alpha){vkCmdPushConstants(command,draw_layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,16,push.data());bound_alpha=push;}
            if(draw.state.blend && draw.state.blendMode>=3 && constant(draw.state)!=bound_constant){
                const std::uint32_t f=constant(draw.state);const float k[4]={float(f&255u)/255.0f,float((f>>8)&255u)/255.0f,float((f>>16)&255u)/255.0f,1.0f};
                vkCmdSetBlendConstants(command,k);bound_constant=f;
            }
            vkCmdDraw(command,draw.count,1,draw.first,0);
        }
        vkCmdEndRenderPass(command);
        images[pass.color].current=true;
        load_clear_count+=(use_clear_color?1u:0u)+(use_clear_depth?1u:0u);
        last_depth_cleared=depth_cleared;
        if(pass.has_depth){
            last_depth_discarded=use_depth_dont_care;
            images[pass.depth].depth_undefined=use_depth_dont_care;
            images[pass.depth].current=!use_depth_dont_care;
            if(use_depth_dont_care)++depth_dont_care_count;
        }else{
            last_depth_discarded=images[pass.depth].depth_undefined;
        }
    }
    // Original words and presentation, both read by the host afterwards.
    // Returns the image to show when the frame could be handed over as one;
    // otherwise a presented pass leaves its samples in the host buffer.
    NativePresentImage output(VkCommandBuffer command,const Pass& pass){
        auto& slot=slots[pass.slot];NativePresentImage shown;
        if(pass.present && pass.direct_image)shown=acquire_present(std::min(pass.width,kWidth)*c.scale,std::min(pass.rows,kHeight)*c.scale,pass.edges);
        const bool need_resolve=!pass.lazy_resolve;
        const bool need_scanout=pass.present && !shown;
        if(need_resolve || need_scanout){
            bind_output(slot.output_set,pass.color,pass.depth,c.host,color_offset(pass.slot),depth_offset(pass.slot),kWordBytes);
            if(need_scanout)bind_scanout(slot.output_set,pass.image);
            vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,output_layout,0,1,&slot.output_set,0,nullptr);
            if(need_resolve)resolve(command,{pass.rect[0],pass.rect[1],pass.rect[2],pass.rect[3],c.scale,pass.stride,pass.zstride,pass.has_depth?3u:1u});
        }
        if(pass.lazy_resolve)++resolve_skipped_count;
        if(shown){copy_present(command,images[pass.color].image,present_pool->images[present_last].image,shown.width,shown.height);++direct_count;}
        else if(pass.present){scanout(command,std::min(pass.width,kWidth)*c.scale,std::min(pass.rows,kHeight)*c.scale,pass.stride,pass.edges,pass.rgba);++scanout_count;}
        return shown;
    }
    // Resolves one pending plane (color or depth) to c.host using a dedicated
    // descriptor set so it never aliases output_set in the same command buffer.
    void resolve_plane(VkCommandBuffer command,unsigned slot,unsigned plane,unsigned partner,bool is_depth,
                       const std::array<unsigned,4>& rect,unsigned stride,unsigned zstride){
        const unsigned color_idx=is_depth?partner:plane;
        const unsigned depth_idx=is_depth?plane:partner;
        const Image& ci=!plane_depth[color_idx]?images[color_idx]:other[color_idx];
        const Image& di=plane_depth[depth_idx]?images[depth_idx]:other[depth_idx];
        const VkImageView color_view=ci.view?ci.view:last_color_view;
        const VkImageView depth_view=di.view?di.view:last_depth_view;
        const auto set=slots[slot].resolve_set;
        write_image(set,0,color_view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,nearest);
        write_image(set,1,depth_view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,nearest);
        const std::array<VkDescriptorBufferInfo,2> words{{{c.host,color_offset(slot),kWordBytes},{c.host,depth_offset(slot),kWordBytes}}};
        write_buffers(set,2,words);
        vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,output_layout,0,1,&set,0,nullptr);
        resolve(command,{rect[0],rect[1],rect[2],rect[3],c.scale,stride,zstride,is_depth?2u:1u});
    }
    // Host samples of an image handed over earlier, for a frame that turned
    // out to need them. Not while another conversion is still on the GPU.
    void convert_present(VkCommandBuffer command,const NativePresentImage& shown,unsigned image,unsigned stride,bool rgba){
        write_image(convert_set,0,static_cast<VkImageView>(shown.image_view),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,nearest);
        bind_scanout(convert_set,image);
        vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,output_layout,0,1,&convert_set,0,nullptr);
        scanout(command,shown.width,shown.height,stride,shown.edges,rgba);
    }
    // Null until the first direct frame.
    const std::shared_ptr<PresentPool>& presents()const{return present_pool;}
    // Whether pipelines were made since the last call (their cache is worth saving).
    bool take_new_pipelines(){return std::exchange(new_pipelines,false);}
    // Hands planes the graphics path owns to the compute path.
    void export_planes(VkCommandBuffer command,unsigned slot,unsigned color,unsigned depth,unsigned stride,unsigned zstride){
        const bool has_color=images[color].current && !plane_depth[color],has_depth=images[depth].current && plane_depth[depth];
        if(has_color || has_depth){
            prepare_planes(command,color,depth);
            const auto set=slots[slot].output_set;
            bind_output(set,color,depth,c.planes,plane_offset(color),plane_offset(depth),kPlaneBytes);
            vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,output_layout,0,1,&set,0,nullptr);
            const auto out=[&](unsigned pitch,unsigned kind){resolve(command,{0,0,std::min(pitch,kWidth)*c.scale,kHeight*c.scale,1,stride*c.scale,zstride*c.scale,kind});};
            if(has_color)out(stride,1);
            if(has_depth)out(zstride,2);
            VkMemoryBarrier done{VK_STRUCTURE_TYPE_MEMORY_BARRIER};done.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;done.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&done,0,nullptr,0,nullptr);
        }
        images[color].current=images[depth].current=false;
    }
    std::size_t draw_count()const{return draws.size();}
    std::size_t vertex_count()const{return vertices;}
    std::uint64_t upload_count=0,upload_bytes=0,direct_count=0,scanout_count=0;
    std::uint64_t resolve_skipped_count=0,load_clear_count=0,depth_dont_care_count=0;
private:
    enum class LoadOp : unsigned {Load=0,DontCare=1,Clear=2};
    static constexpr VkFormat kColor=VK_FORMAT_R5G6B5_UNORM_PACK16,kDepth=VK_FORMAT_D16_UNORM;
    static constexpr std::size_t kVertices=3u*65536u,kTextureLimit=1024,kTextureBytes=192u*1024u*1024u;
    static constexpr unsigned kNone=~0u,kSlot=vulkan_storage::Layout::slot_words;
    static constexpr VkDeviceSize kPlaneBytes=VkDeviceSize(vulkan_storage::Layout::plane_words)*4u,kWordBytes=(1024u*1024u-64u)*4u;
    struct Memory {VkBuffer buffer=nullptr;VkDeviceMemory memory=nullptr;void* mapped=nullptr;};
    struct Plane:Image {bool defined=false,current=false,depth_undefined=false;};
    struct Slot {Memory vertices;VkDescriptorSet init_set=nullptr,import_set=nullptr,output_set=nullptr,resolve_set=nullptr;};
    struct Texture:Image {VkDescriptorSet set=nullptr;unsigned width=0,height=0;std::uint64_t key=0,used=0;bool live=false;};
    struct Draw {NativeGpuDrawState state{};unsigned first=0,count=0,texture=kNone;};
    struct Upload {unsigned texture,offset;};
    Context c;std::array<Slot,2> slots{};
    // A plane index may hold a color buffer and later a depth buffer: it has
    // one image of each kind, and `images` is the one in use.
    std::array<Plane,kPlanes> images{},other{};std::array<bool,kPlanes> plane_depth{};
    VkImageView last_color_view=nullptr,last_depth_view=nullptr;
    unsigned active=0;std::uint64_t generation=3;std::vector<Draw> draws;std::size_t vertices=0;bool eligible=false;const char* reason="empty";
    bool has_clear_color=false,has_clear_depth=false,any_color_draw=false,any_depth_op=false,batch_full_depth_cleared=false;
    bool last_depth_discarded=false,last_depth_cleared=false,depth_dont_care_tripped=false;
    std::uint32_t clear_color_word=0;std::uint16_t clear_depth_word=0;
    std::vector<Texture> textures;std::unordered_map<std::uint64_t,unsigned> texture_index;std::vector<Upload> uploads;std::size_t texture_bytes=0;
    std::map<std::uint32_t,VkPipeline> pipelines;std::map<std::pair<unsigned,unsigned>,VkFramebuffer> framebuffers;
    VkRenderPass pass_load=nullptr;std::array<VkRenderPass,18> render_passes{};VkSampler sampler=nullptr,nearest=nullptr;
    VkDescriptorSetLayout draw_set=nullptr,init_set_layout=nullptr,output_set_layout=nullptr;
    VkPipelineLayout draw_layout=nullptr,init_layout=nullptr,output_layout=nullptr;
    std::shared_ptr<PresentPool> present_pool;unsigned present_last=0;bool present_failed=false,new_pipelines=false;VkDescriptorSet convert_set=nullptr;
    VkDescriptorPool pool=nullptr;std::array<VkPipeline,3> init_pipelines{};VkPipeline resolve_pipeline=nullptr,scanout_pipeline=nullptr;
    VkShaderModule vertex_module=nullptr,init_vertex=nullptr,init_fragment=nullptr;std::array<VkShaderModule,3> fragments{};

#define KON_VK_GRAPHICS(X) X(vkAllocateMemory)X(vkFreeMemory)X(vkMapMemory)X(vkCreateBuffer)X(vkDestroyBuffer)X(vkGetBufferMemoryRequirements)X(vkBindBufferMemory)\
    X(vkCreateImage)X(vkDestroyImage)X(vkGetImageMemoryRequirements)X(vkBindImageMemory)X(vkCreateImageView)X(vkDestroyImageView)X(vkCreateSampler)X(vkDestroySampler)\
    X(vkCreateRenderPass)X(vkDestroyRenderPass)X(vkCreateFramebuffer)X(vkDestroyFramebuffer)X(vkCreateShaderModule)X(vkDestroyShaderModule)\
    X(vkCreateDescriptorSetLayout)X(vkDestroyDescriptorSetLayout)X(vkCreatePipelineLayout)X(vkDestroyPipelineLayout)X(vkCreateDescriptorPool)X(vkDestroyDescriptorPool)X(vkAllocateDescriptorSets)X(vkUpdateDescriptorSets)\
    X(vkCreateGraphicsPipelines)X(vkCreateComputePipelines)X(vkDestroyPipeline)X(vkCmdPipelineBarrier)X(vkCmdCopyBufferToImage)X(vkCmdCopyImage)X(vkCmdBeginRenderPass)X(vkCmdEndRenderPass)\
    X(vkCmdSetViewport)X(vkCmdSetScissor)X(vkCmdBindPipeline)X(vkCmdBindDescriptorSets)X(vkCmdBindVertexBuffers)X(vkCmdPushConstants)X(vkCmdSetBlendConstants)X(vkCmdDraw)X(vkCmdDispatch)
#define X(n) PFN_##n n=nullptr;
    KON_VK_GRAPHICS(X)
#undef X

    static VkDeviceSize color_offset(unsigned slot){return (VkDeviceSize(slot)*kSlot+64u)*4u;}
    static VkDeviceSize depth_offset(unsigned slot){return (VkDeviceSize(slot)*kSlot+1024u*1024u+64u)*4u;}
    VkDeviceSize plane_offset(unsigned plane)const{return (VkDeviceSize(c.plane_base)+VkDeviceSize(plane)*vulkan_storage::Layout::plane_words)*4u;}
    static std::uint32_t key(const NativeGpuDrawState& s){
        return std::uint32_t(s.tex)|std::uint32_t(s.persp)<<1|std::uint32_t(s.blend?s.blendMode&3:0)<<2|std::uint32_t(s.blend?s.blendMode>>2:0)<<11|std::uint32_t(s.depthTest)<<4|std::uint32_t(s.depthWrite)<<5|std::uint32_t(s.compare)<<6|std::uint32_t(s.colorWrite)<<9|std::uint32_t(s.alphaTest)<<10;
    }
    static std::array<unsigned,4> alpha(const NativeGpuDrawState& s){return {s.alphaMask,s.alphaRef,s.alphaTest,s.blend && s.blendMode==4?0x80000000u|s.fixA:0u};}
    // Fixed destination factor: a dynamic blend constant (modes 3 and 4).
    static std::uint32_t constant(const NativeGpuDrawState& s){return s.blend && s.blendMode>=3?s.fixB:0u;}
    static void check(VkResult result,const char* what){if(result!=VK_SUCCESS)throw std::runtime_error(std::string("Vulkan graphics: ")+what+" VkResult="+std::to_string(result));}
    static VkImageAspectFlags aspect(bool depth){return depth?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT;}
    static VkImageMemoryBarrier barrier(VkImage image,bool depth,VkAccessFlags from,VkAccessFlags to,VkImageLayout old_layout,VkImageLayout new_layout){
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.srcAccessMask=from;b.dstAccessMask=to;b.oldLayout=old_layout;b.newLayout=new_layout;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=image;b.subresourceRange={aspect(depth),0,1,0,1};return b;
    }
    VkDeviceMemory allocate(const VkMemoryRequirements& r,VkMemoryPropertyFlags need){
        for(unsigned n=0;n<c.memory.memoryTypeCount;++n)if((r.memoryTypeBits&(1u<<n)) && (c.memory.memoryTypes[n].propertyFlags&need)==need){
            VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};info.allocationSize=r.size;info.memoryTypeIndex=n;VkDeviceMemory memory=nullptr;
            if(vkAllocateMemory(c.device,&info,nullptr,&memory)==VK_SUCCESS)return memory;
        }
        throw std::runtime_error("Vulkan graphics: out of memory");
    }
    void make_image(Image& out,VkFormat format,unsigned width,unsigned height,VkImageUsageFlags usage){
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};info.imageType=VK_IMAGE_TYPE_2D;info.format=format;info.extent={width,height,1};
        info.mipLevels=info.arrayLayers=1;info.samples=VK_SAMPLE_COUNT_1_BIT;info.usage=usage;
        check(vkCreateImage(c.device,&info,nullptr,&out.image),"image");
        VkMemoryRequirements need{};vkGetImageMemoryRequirements(c.device,out.image,&need);
        out.memory=allocate(need,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);check(vkBindImageMemory(c.device,out.image,out.memory,0),"image memory");
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};view.image=out.image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=format;view.subresourceRange={aspect(format==kDepth),0,1,0,1};
        check(vkCreateImageView(c.device,&view,nullptr,&out.view),"image view");
    }
    void drop(Image& i){
        if(i.view)vkDestroyImageView(c.device,i.view,nullptr);
        if(i.image)vkDestroyImage(c.device,i.image,nullptr);
        if(i.memory)vkFreeMemory(c.device,i.memory,nullptr);
        i=Image{};
    }
    void ensure_plane(unsigned n,bool depth){
        if(plane_depth[n]!=depth){std::swap(images[n],other[n]);images[n].current=false;plane_depth[n]=depth;}
        if(!images[n].image)make_image(images[n],depth?kDepth:kColor,kWidth*c.scale,kHeight*c.scale,(depth?VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT)|VK_IMAGE_USAGE_SAMPLED_BIT);
    }
    // A free image of the pool, taken until every copy of its hold is gone.
    // Empty (the pass converts to host samples) while the window has them all.
    NativePresentImage acquire_present(unsigned width,unsigned height,bool edges){
        if(present_failed)return {};
        if(!present_pool){
            auto made=std::make_shared<PresentPool>();made->device=c.device;made->destroy_view=vkDestroyImageView;made->destroy_image=vkDestroyImage;made->free_memory=vkFreeMemory;
            try{for(auto& i:made->images)make_image(i,kColor,kWidth*c.scale,kHeight*c.scale,VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT);}
            catch(const std::exception&){present_failed=true;return {};}
            present_pool=std::move(made);
        }
        for(unsigned n=0;n<PresentPool::kImages;++n){
            if(present_pool->busy[n].load(std::memory_order_acquire))continue;
            present_pool->busy[n].store(true,std::memory_order_relaxed);present_last=n;
            NativePresentImage out;out.image_view=present_pool->images[n].view;out.width=width;out.height=height;out.edges=edges;
            out.hold=std::shared_ptr<void>(nullptr,[owner=present_pool,n](void*){owner->busy[n].store(false,std::memory_order_release);});
            return out;
        }
        return {};
    }
    // The last barrier also covers the window's own submissions: they come
    // later on this same queue.
    void copy_present(VkCommandBuffer command,VkImage from,VkImage to,unsigned width,unsigned height){
        constexpr auto read=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,source=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,target=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        constexpr VkPipelineStageFlags shaders=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        const std::array<VkImageMemoryBarrier,2> before{barrier(from,false,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,read,source),
            barrier(to,false,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_IMAGE_LAYOUT_UNDEFINED,target)};
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|shaders,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,2,before.data());
        VkImageCopy area{};area.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};area.dstSubresource=area.srcSubresource;area.extent={width,height,1};
        vkCmdCopyImage(command,from,source,to,target,1,&area);
        const std::array<VkImageMemoryBarrier,2> after{barrier(from,false,0,VK_ACCESS_SHADER_READ_BIT,source,read),
            barrier(to,false,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,target,read)};
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,shaders,0,0,nullptr,0,nullptr,2,after.data());
    }
    void bind_scanout(VkDescriptorSet set,unsigned image){
        const VkDescriptorBufferInfo scan{c.host,(VkDeviceSize(c.scanout_base)+VkDeviceSize(image)*vulkan_storage::Layout::plane_words)*4u,kPlaneBytes};
        write_buffers(set,4,std::span(&scan,1));
    }
    void scanout(VkCommandBuffer command,unsigned w,unsigned h,unsigned stride,bool edges,bool rgba){
        vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,scanout_pipeline);
        const std::array<unsigned,8> push{w,h,0,stride*c.scale,edges,rgba,0,0};
        vkCmdPushConstants(command,output_layout,VK_SHADER_STAGE_COMPUTE_BIT,0,32,push.data());vkCmdDispatch(command,(w+63)/64,(h+7)/8,1);
    }
    void prepare_planes(VkCommandBuffer command,unsigned color,unsigned depth){
        ensure_plane(color,false);ensure_plane(depth,true);
        last_color_view=images[color].view;last_depth_view=images[depth].view;
        for(unsigned n:{color,depth}){
            auto& image=images[n];if(image.defined)continue;image.defined=true;
            const auto first=barrier(image.image,n==depth,0,VK_ACCESS_SHADER_READ_BIT,VK_IMAGE_LAYOUT_UNDEFINED,n==depth?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,nullptr,0,nullptr,1,&first);
        }
    }
    VkFramebuffer framebuffer(unsigned color,unsigned depth){
        auto& f=framebuffers[{color,depth}];if(f)return f;
        const std::array<VkImageView,2> views{images[color].view,images[depth].view};
        VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};info.renderPass=pass_load;info.attachmentCount=2;info.pAttachments=views.data();info.width=kWidth*c.scale;info.height=kHeight*c.scale;info.layers=1;
        check(vkCreateFramebuffer(c.device,&info,nullptr,&f),"framebuffer");return f;
    }
    // Two submissions can still own anything used less than this ago.
    bool idle(const Texture& t)const{return generation-t.used>=3;}
    unsigned texture(unsigned width,unsigned height,unsigned offset,std::uint32_t token,bool enlarged){
        if(!width || !height || width>2048 || height>2048)return kNone;
        const std::uint64_t id=token?std::uint64_t(token)|std::uint64_t(enlarged)<<32:std::uint64_t(1)<<63|(generation&0x3FFFFFFFu)<<32|offset;
        if(const auto it=texture_index.find(id);it!=texture_index.end()){
            auto& t=textures[it->second];
            if(t.width==width && t.height==height){t.used=generation;return it->second;}
            t.live=false;texture_index.erase(it);
        }
        const std::size_t bytes=std::size_t(width)*height*4;
        const bool crowded=texture_bytes+bytes>kTextureBytes || textures.size()>=kTextureLimit;
        // Oldest idle image of the same size: no allocation in steady state.
        unsigned chosen=kNone;
        for(unsigned n=0;n<textures.size();++n){const auto& t=textures[n];
            if(!t.image || t.width!=width || t.height!=height || !idle(t))continue;
            if(t.live && !crowded && generation-t.used<240)continue;
            if(chosen==kNone || !t.live || t.used<textures[chosen].used)chosen=n;
            if(!t.live)break;
        }
        if(chosen==kNone){
            if(crowded)trim(bytes);
            for(unsigned n=0;n<textures.size() && chosen==kNone;++n)if(!textures[n].image)chosen=n;
            if(chosen==kNone){
                if(textures.size()>=kTextureLimit)return kNone;
                chosen=unsigned(textures.size());textures.emplace_back();
            }
            auto& t=textures[chosen];
            if(!t.set)t.set=allocate_set(draw_set);
            make_image(t,VK_FORMAT_R8G8B8A8_UNORM,width,height,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT);
            t.width=width;t.height=height;texture_bytes+=bytes;
            write_image(t.set,0,t.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,sampler);
        }
        auto& t=textures[chosen];if(t.live)texture_index.erase(t.key);
        t.live=true;t.key=id;t.used=generation;texture_index[id]=chosen;uploads.push_back({chosen,offset});return chosen;
    }
    void trim(std::size_t wanted){
        for(;;){
            unsigned oldest=kNone;
            for(unsigned n=0;n<textures.size();++n)if(textures[n].image && idle(textures[n]) && (oldest==kNone || textures[n].used<textures[oldest].used))oldest=n;
            if(oldest==kNone)return;
            auto& t=textures[oldest];if(t.live)texture_index.erase(t.key);
            t.live=false;texture_bytes-=std::size_t(t.width)*t.height*4;drop(t);
            if(texture_bytes+wanted<=kTextureBytes)return;
        }
    }
    void upload_textures(VkCommandBuffer command){
        if(uploads.empty())return;
        std::vector<VkImageMemoryBarrier> to,from;to.reserve(uploads.size());from.reserve(uploads.size());
        for(const auto& u:uploads){const auto image=textures[u.texture].image;
            to.push_back(barrier(image,false,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL));
            from.push_back(barrier(image,false,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));}
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,unsigned(to.size()),to.data());
        for(const auto& u:uploads){const auto& t=textures[u.texture];
            VkBufferImageCopy copy{};copy.bufferOffset=VkDeviceSize(u.offset)*4;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={t.width,t.height,1};
            vkCmdCopyBufferToImage(command,c.host,t.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
            ++upload_count;upload_bytes+=std::size_t(t.width)*t.height*4;}
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,unsigned(from.size()),from.data());
        uploads.clear();
    }
    VkDescriptorSet allocate_set(VkDescriptorSetLayout layout){
        VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};info.descriptorPool=pool;info.descriptorSetCount=1;info.pSetLayouts=&layout;
        VkDescriptorSet out=nullptr;check(vkAllocateDescriptorSets(c.device,&info,&out),"descriptor set");return out;
    }
    void write_image(VkDescriptorSet set,unsigned binding,VkImageView view,VkImageLayout layout,VkSampler with){
        const VkDescriptorImageInfo info{with,view,layout};VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet=set;w.dstBinding=binding;w.descriptorCount=1;w.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;w.pImageInfo=&info;vkUpdateDescriptorSets(c.device,1,&w,0,nullptr);
    }
    void write_buffers(VkDescriptorSet set,unsigned binding,std::span<const VkDescriptorBufferInfo> buffers){
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet=set;w.dstBinding=binding;w.descriptorCount=1;w.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        for(const auto& b:buffers){w.pBufferInfo=&b;vkUpdateDescriptorSets(c.device,1,&w,0,nullptr);++w.dstBinding;}
    }
    void bind_output(VkDescriptorSet set,unsigned color,unsigned depth,VkBuffer buffer,VkDeviceSize color_at,VkDeviceSize depth_at,VkDeviceSize bytes){
        write_image(set,0,images[color].view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,nearest);
        write_image(set,1,images[depth].view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,nearest);
        const std::array<VkDescriptorBufferInfo,2> words{{{buffer,color_at,bytes},{buffer,depth_at,bytes}}};write_buffers(set,2,words);
    }
    void resolve(VkCommandBuffer command,const std::array<unsigned,8>& push){
        vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,resolve_pipeline);
        vkCmdPushConstants(command,output_layout,VK_SHADER_STAGE_COMPUTE_BIT,0,32,push.data());
        vkCmdDispatch(command,(push[2]-push[0]+7)/8,(push[3]-push[1]+7)/8,1);
    }
    static VkAttachmentLoadOp to_vk_load(LoadOp op){
        return op==LoadOp::Clear?VK_ATTACHMENT_LOAD_OP_CLEAR:(op==LoadOp::DontCare?VK_ATTACHMENT_LOAD_OP_DONT_CARE:VK_ATTACHMENT_LOAD_OP_LOAD);
    }
    VkRenderPass get_pass(LoadOp color_load,LoadOp depth_load,bool depth_dont_care){
        const unsigned idx=(unsigned(color_load)*3u+unsigned(depth_load))*2u+(depth_dont_care?1u:0u);
        auto& out=render_passes[idx];if(!out)out=make_pass(color_load,depth_load,depth_dont_care);
        return out;
    }
    VkRenderPass make_pass(LoadOp color_load,LoadOp depth_load,bool depth_dont_care){
        std::array<VkAttachmentDescription,2> a{};
        for(unsigned n=0;n<2;++n){
            const LoadOp op=n?depth_load:color_load;
            a[n].format=n?kDepth:kColor;a[n].samples=VK_SAMPLE_COUNT_1_BIT;
            a[n].loadOp=to_vk_load(op);
            a[n].storeOp=(n && depth_dont_care)?VK_ATTACHMENT_STORE_OP_DONT_CARE:VK_ATTACHMENT_STORE_OP_STORE;
            a[n].stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;a[n].stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
            a[n].finalLayout=n?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            a[n].initialLayout=op==LoadOp::Load?a[n].finalLayout:VK_IMAGE_LAYOUT_UNDEFINED;
        }
        const VkAttachmentReference color{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},depth{1,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;sub.colorAttachmentCount=1;sub.pColorAttachments=&color;sub.pDepthStencilAttachment=&depth;
        constexpr VkPipelineStageFlags target=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        constexpr VkAccessFlags writes=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,reads=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        std::array<VkSubpassDependency,2> d{};
        d[0]={VK_SUBPASS_EXTERNAL,0,target|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,target|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,writes|VK_ACCESS_SHADER_WRITE_BIT,writes|reads|VK_ACCESS_SHADER_READ_BIT,0};
        d[1]={0,VK_SUBPASS_EXTERNAL,target,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,writes,VK_ACCESS_SHADER_READ_BIT,0};
        VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};info.attachmentCount=2;info.pAttachments=a.data();info.subpassCount=1;info.pSubpasses=&sub;info.dependencyCount=2;info.pDependencies=d.data();
        VkRenderPass out=nullptr;check(vkCreateRenderPass(c.device,&info,nullptr,&out),"render pass");return out;
    }
    template<std::size_t N> VkShaderModule module(const std::uint32_t (&code)[N]){
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};info.codeSize=sizeof(code);info.pCode=code;
        VkShaderModule out=nullptr;check(vkCreateShaderModule(c.device,&info,nullptr,&out),"shader");return out;
    }
    VkPipeline make_pipeline(VkShaderModule vertex,VkShaderModule fragment,VkPipelineLayout layout,const NativeGpuDrawState& s,bool geometry){
        std::array<VkPipelineShaderStageCreateInfo,2> stages{};
        for(unsigned n=0;n<2;++n){stages[n].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;stages[n].stage=n?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;stages[n].module=n?fragment:vertex;stages[n].pName="main";}
        // Without a discard the GPU rejects hidden fragments before shading.
        const VkBool32 alpha_test=s.alphaTest;const VkSpecializationMapEntry entry{0,0,sizeof(alpha_test)};
        const VkSpecializationInfo constants{1,&entry,sizeof(alpha_test),&alpha_test};if(geometry)stages[1].pSpecializationInfo=&constants;
        static_assert(sizeof(NativeGpuVertex)==40);
        const VkVertexInputBindingDescription binding{0,sizeof(NativeGpuVertex),VK_VERTEX_INPUT_RATE_VERTEX};
        const std::array<VkVertexInputAttributeDescription,5> attributes{{{0,0,VK_FORMAT_R32G32_SFLOAT,0},{1,0,VK_FORMAT_R32G32_SFLOAT,8},{2,0,VK_FORMAT_R32G32B32A32_SFLOAT,16},{3,0,VK_FORMAT_R32_SFLOAT,32},{4,0,VK_FORMAT_R32_SFLOAT,36}}};
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        if(geometry){input.vertexBindingDescriptionCount=1;input.pVertexBindingDescriptions=&binding;input.vertexAttributeDescriptionCount=5;input.pVertexAttributeDescriptions=attributes.data();}
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};viewport.viewportCount=viewport.scissorCount=1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};raster.polygonMode=VK_POLYGON_MODE_FILL;raster.cullMode=VK_CULL_MODE_NONE;raster.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};samples.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};depth.depthTestEnable=s.depthTest;depth.depthWriteEnable=s.depthWrite;depth.depthCompareOp=static_cast<VkCompareOp>(s.compare);
        VkPipelineColorBlendAttachmentState blend{};blend.colorWriteMask=s.colorWrite?0xFu:0u;blend.blendEnable=s.blend;
        // 0x32: source alpha, inverse source alpha. 0xA2: additive (white fixed factor).
        // Fixed destination factors (0xA2 with another fixB, 0xAA) use the dynamic
        // blend constant; 0xAA's fixed source factor is applied by the fragment shader.
        blend.srcColorBlendFactor=s.blendMode==4?VK_BLEND_FACTOR_ONE:VK_BLEND_FACTOR_SRC_ALPHA;
        blend.dstColorBlendFactor=s.blendMode==2?VK_BLEND_FACTOR_ONE:(s.blendMode>=3?VK_BLEND_FACTOR_CONSTANT_COLOR:VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
        blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ZERO;
        VkPipelineColorBlendStateCreateInfo blending{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};blending.attachmentCount=1;blending.pAttachments=&blend;
        const std::array<VkDynamicState,3> states{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR,VK_DYNAMIC_STATE_BLEND_CONSTANTS};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};dynamic.dynamicStateCount=s.blend && s.blendMode>=3?3u:2u;dynamic.pDynamicStates=states.data();
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};info.stageCount=2;info.pStages=stages.data();info.pVertexInputState=&input;info.pInputAssemblyState=&assembly;info.pViewportState=&viewport;
        info.pRasterizationState=&raster;info.pMultisampleState=&samples;info.pDepthStencilState=&depth;info.pColorBlendState=&blending;info.pDynamicState=&dynamic;info.layout=layout;info.renderPass=pass_load;
        VkPipeline out=nullptr;check(vkCreateGraphicsPipelines(c.device,c.cache,1,&info,nullptr,&out),"pipeline");return out;
    }
    VkPipeline ensure_pipeline(const NativeGpuDrawState& s){
        auto& p=pipelines[key(s)];
        if(!p){p=make_pipeline(vertex_module,fragments[s.tex?(s.persp?2:1):0],draw_layout,s,true);new_pipelines=true;}
        return p;
    }
    void initialize(){
#define X(n) n=reinterpret_cast<PFN_##n>(c.get_device(c.device,#n));if(!n)throw std::runtime_error("Vulkan graphics: missing " #n);
        KON_VK_GRAPHICS(X)
#undef X
        pass_load=get_pass(LoadOp::Load,LoadOp::Load,false);(void)get_pass(LoadOp::DontCare,LoadOp::DontCare,false);
        VkSamplerCreateInfo sample{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};sample.addressModeU=sample.addressModeV=sample.addressModeW=VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sample.magFilter=sample.minFilter=VK_FILTER_LINEAR;check(vkCreateSampler(c.device,&sample,nullptr,&sampler),"sampler");
        sample.magFilter=sample.minFilter=VK_FILTER_NEAREST;check(vkCreateSampler(c.device,&sample,nullptr,&nearest),"sampler");
        const auto layout=[&](std::vector<VkDescriptorType> types,VkShaderStageFlags stage,unsigned push,VkDescriptorSetLayout& set,VkPipelineLayout& out){
            std::vector<VkDescriptorSetLayoutBinding> b(types.size());for(unsigned n=0;n<b.size();++n)b[n]={n,types[n],1,stage,nullptr};
            VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};info.bindingCount=unsigned(b.size());info.pBindings=b.data();
            check(vkCreateDescriptorSetLayout(c.device,&info,nullptr,&set),"set layout");
            const VkPushConstantRange range{stage,0,push};VkPipelineLayoutCreateInfo pipe{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};pipe.setLayoutCount=1;pipe.pSetLayouts=&set;pipe.pushConstantRangeCount=1;pipe.pPushConstantRanges=&range;
            check(vkCreatePipelineLayout(c.device,&pipe,nullptr,&out),"pipeline layout");
        };
        constexpr auto sampled=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,storage=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        layout({sampled},VK_SHADER_STAGE_FRAGMENT_BIT,16,draw_set,draw_layout);
        layout({storage,storage},VK_SHADER_STAGE_FRAGMENT_BIT,16,init_set_layout,init_layout);
        layout({sampled,sampled,storage,storage,storage},VK_SHADER_STAGE_COMPUTE_BIT,32,output_set_layout,output_layout);
        const std::array<VkDescriptorPoolSize,2> sizes{{{sampled,unsigned(kTextureLimit)+12u},{storage,32u}}};
        VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pool_info.maxSets=unsigned(kTextureLimit)+12u;pool_info.poolSizeCount=2;pool_info.pPoolSizes=sizes.data();
        check(vkCreateDescriptorPool(c.device,&pool_info,nullptr,&pool),"descriptor pool");
        for(unsigned n=0;n<slots.size();++n){auto& s=slots[n];
            VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};info.size=kVertices*sizeof(NativeGpuVertex);info.usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
            check(vkCreateBuffer(c.device,&info,nullptr,&s.vertices.buffer),"vertex buffer");
            VkMemoryRequirements need{};vkGetBufferMemoryRequirements(c.device,s.vertices.buffer,&need);
            s.vertices.memory=allocate(need,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            check(vkBindBufferMemory(c.device,s.vertices.buffer,s.vertices.memory,0),"vertex memory");
            check(vkMapMemory(c.device,s.vertices.memory,0,VK_WHOLE_SIZE,0,&s.vertices.mapped),"vertex map");
            s.init_set=allocate_set(init_set_layout);s.import_set=allocate_set(init_set_layout);s.output_set=allocate_set(output_set_layout);s.resolve_set=allocate_set(output_set_layout);
            const std::array<VkDescriptorBufferInfo,2> words{{{c.host,color_offset(n),kWordBytes},{c.host,depth_offset(n),kWordBytes}}};write_buffers(s.init_set,0,words);
            const VkDescriptorBufferInfo scan{c.host,VkDeviceSize(c.scanout_base)*4u,kPlaneBytes};write_buffers(s.output_set,4,std::span(&scan,1));write_buffers(s.resolve_set,4,std::span(&scan,1));
        }
        convert_set=allocate_set(output_set_layout);
        vertex_module=module(graphics_ge_vert);init_vertex=module(graphics_init_vert);init_fragment=module(graphics_init_frag);
        fragments[0]=module(graphics_ge_flat);fragments[1]=module(graphics_ge_texture);fragments[2]=module(graphics_ge_perspective);
        for(unsigned kind=1;kind<=3;++kind){
            NativeGpuDrawState s{};s.colorWrite=(kind&1)!=0;s.depthTest=s.depthWrite=(kind&2)!=0;s.compare=decltype(s.compare)(VK_COMPARE_OP_ALWAYS);
            init_pipelines[kind-1]=make_pipeline(init_vertex,init_fragment,init_layout,s,false);
        }
        const auto compute=[&](VkShaderModule shader){
            VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};info.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;info.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;info.stage.module=shader;info.stage.pName="main";info.layout=output_layout;
            VkPipeline out=nullptr;const auto result=vkCreateComputePipelines(c.device,c.cache,1,&info,nullptr,&out);vkDestroyShaderModule(c.device,shader,nullptr);check(result,"compute pipeline");return out;
        };
        resolve_pipeline=compute(module(graphics_resolve));scanout_pipeline=compute(module(graphics_scanout));
        // Every state validate_state() accepts (151): compiling one mid-song
        // would drop a frame.
        struct Depth {bool test,write;VkCompareOp compare;};
        constexpr std::array<Depth,5> depths{{{false,false,VK_COMPARE_OP_ALWAYS},{true,true,VK_COMPARE_OP_ALWAYS},{true,false,VK_COMPARE_OP_ALWAYS},{true,false,VK_COMPARE_OP_GREATER},{true,true,VK_COMPARE_OP_GREATER}}};
        for(const bool tex:{false,true})for(const bool persp:{false,true})for(unsigned mode=0;mode<5;++mode)for(const bool alpha_test:{false,true})for(const auto& depth:depths){
            if(persp && !tex)continue;
            NativeGpuDrawState s{};s.tex=tex;s.persp=persp;s.blend=mode!=0;s.blendMode=int(mode);s.colorWrite=true;s.alphaTest=alpha_test;
            s.depthTest=depth.test;s.depthWrite=depth.write;s.compare=decltype(s.compare)(depth.compare);
            ensure_pipeline(s);
        }
        NativeGpuDrawState depth_only{};depth_only.depthOnly=depth_only.depthTest=depth_only.depthWrite=true;depth_only.colorWrite=false;depth_only.compare=decltype(depth_only.compare)(VK_COMPARE_OP_ALWAYS);
        ensure_pipeline(depth_only);
    }
    void destroy(){
        for(auto& [k,p]:pipelines)if(p)vkDestroyPipeline(c.device,p,nullptr);
        for(auto p:init_pipelines)if(p)vkDestroyPipeline(c.device,p,nullptr);
        for(auto p:{resolve_pipeline,scanout_pipeline})if(p)vkDestroyPipeline(c.device,p,nullptr);
        for(auto m:{vertex_module,init_vertex,init_fragment,fragments[0],fragments[1],fragments[2]})if(m)vkDestroyShaderModule(c.device,m,nullptr);
        for(auto& [k,f]:framebuffers)if(f)vkDestroyFramebuffer(c.device,f,nullptr);
        for(auto& i:images)drop(i);
        for(auto& i:other)drop(i);
        for(auto& t:textures)drop(t);
        for(auto& s:slots){if(s.vertices.buffer)vkDestroyBuffer(c.device,s.vertices.buffer,nullptr);if(s.vertices.memory)vkFreeMemory(c.device,s.vertices.memory,nullptr);}
        if(pool)vkDestroyDescriptorPool(c.device,pool,nullptr);
        for(auto l:{draw_layout,init_layout,output_layout})if(l)vkDestroyPipelineLayout(c.device,l,nullptr);
        for(auto l:{draw_set,init_set_layout,output_set_layout})if(l)vkDestroyDescriptorSetLayout(c.device,l,nullptr);
        for(auto s:{sampler,nearest})if(s)vkDestroySampler(c.device,s,nullptr);
        for(auto p:render_passes)if(p)vkDestroyRenderPass(c.device,p,nullptr);
    }
#undef KON_VK_GRAPHICS
};
}

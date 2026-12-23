#define VK_USE_PLATFORM_WIN32_KHR
#include "native_vulkan_present.hpp"
#ifdef KON_HAS_PRESENT565_WIN
#include "native_gpu_graphics_shader.hpp"
#endif
#include <vulkan/vulkan.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <vector>
namespace kon {
namespace {
constexpr std::uint64_t kFenceTimeoutNs=5000000000ull;
constexpr std::uint64_t kAcquireTimeoutNs=500000000ull;
void check(VkResult result,const char* what){
    if(result!=VK_SUCCESS)throw std::runtime_error(std::string(what)+" failed (VkResult "+std::to_string(static_cast<int>(result))+")");
}
struct QueueGuard {
    std::mutex* mutex=nullptr;
    explicit QueueGuard(std::mutex* m):mutex(m){if(mutex)mutex->lock();}
    ~QueueGuard(){if(mutex)mutex->unlock();}
    QueueGuard(const QueueGuard&)=delete;
    QueueGuard& operator=(const QueueGuard&)=delete;
};
}
struct NativeVulkanPresenter::Impl {
    HMODULE loader=nullptr;HWND window=nullptr;std::string name,present_mode="fifo";
    bool shared=false;std::mutex* queue_mutex=nullptr;
    VkInstance instance=nullptr;VkSurfaceKHR surface=VK_NULL_HANDLE;VkPhysicalDevice physical=nullptr;VkDevice device=nullptr;VkQueue queue=nullptr;unsigned family=0;
    VkSwapchainKHR swapchain=VK_NULL_HANDLE;VkFormat format=VK_FORMAT_B8G8R8A8_UNORM;VkExtent2D extent{};
    bool can_color_attach=false,can_transfer_dst=false,direct_usable=false,overlay_usable=false,overlay_format_ok=false,overlay_linear_ok=false;
    struct SwapImage {VkImage image=VK_NULL_HANDLE;VkImageView view=VK_NULL_HANDLE;VkFramebuffer framebuffer=VK_NULL_HANDLE;VkSemaphore rendered=VK_NULL_HANDLE;};
    std::vector<SwapImage> images;
    struct Slot {
        VkCommandPool pool=VK_NULL_HANDLE;VkCommandBuffer command=nullptr;VkFence fence=VK_NULL_HANDLE;VkSemaphore acquired=VK_NULL_HANDLE;bool busy=false;
        std::shared_ptr<void> held;
        VkDescriptorSet image_set=VK_NULL_HANDLE,overlay_set=VK_NULL_HANDLE;
        VkBuffer overlay_staging=VK_NULL_HANDLE;VkDeviceMemory overlay_staging_memory=VK_NULL_HANDLE;void* overlay_mapped=nullptr;VkDeviceSize overlay_staging_size=0;
        VkImage overlay_image=VK_NULL_HANDLE;VkDeviceMemory overlay_image_memory=VK_NULL_HANDLE;VkImageView overlay_view=VK_NULL_HANDLE;
        unsigned overlay_w=0,overlay_h=0;std::uint64_t overlay_version=0;bool overlay_ready=false,overlay_desc_dirty=true;
    };
    std::array<Slot,2> slots{};unsigned next_slot=0,pending_cpu_slot=0,last_cpu_slot=0;bool cpu_active=false,stale=false;
    // Direct render pass and pipelines (shared mode + KON_HAS_PRESENT565_WIN).
    VkDescriptorSetLayout direct_set_layout=VK_NULL_HANDLE;VkPipelineLayout direct_layout=VK_NULL_HANDLE;
    VkDescriptorPool descriptors=VK_NULL_HANDLE;VkRenderPass pass=VK_NULL_HANDLE;
    VkPipeline direct_pipeline=VK_NULL_HANDLE,overlay_pipeline=VK_NULL_HANDLE;
    VkSampler nearest_sampler=VK_NULL_HANDLE,overlay_sampler=VK_NULL_HANDLE;
    // Fallback CPU BGRA staging/source (used by present/begin_frame/end_frame).
    VkBuffer staging=VK_NULL_HANDLE;VkDeviceMemory staging_memory=VK_NULL_HANDLE;void* mapped=nullptr;VkDeviceSize staging_size=0;
    VkImage source=VK_NULL_HANDLE;VkDeviceMemory source_memory=VK_NULL_HANDLE;unsigned source_width=0,source_height=0;
    VkPhysicalDeviceMemoryProperties memory_properties{};
#define FN(n) PFN_##n n=nullptr
    FN(vkGetInstanceProcAddr);FN(vkGetDeviceProcAddr);FN(vkCreateInstance);FN(vkDestroyInstance);FN(vkCreateWin32SurfaceKHR);FN(vkDestroySurfaceKHR);
    FN(vkEnumeratePhysicalDevices);FN(vkGetPhysicalDeviceProperties);FN(vkGetPhysicalDeviceQueueFamilyProperties);FN(vkGetPhysicalDeviceMemoryProperties);FN(vkGetPhysicalDeviceFormatProperties);
    FN(vkGetPhysicalDeviceSurfaceSupportKHR);FN(vkGetPhysicalDeviceSurfaceCapabilitiesKHR);FN(vkGetPhysicalDeviceSurfaceFormatsKHR);FN(vkGetPhysicalDeviceSurfacePresentModesKHR);
    FN(vkCreateDevice);FN(vkDestroyDevice);FN(vkGetDeviceQueue);FN(vkDeviceWaitIdle);FN(vkQueueWaitIdle);
    FN(vkCreateSwapchainKHR);FN(vkDestroySwapchainKHR);FN(vkGetSwapchainImagesKHR);FN(vkAcquireNextImageKHR);FN(vkQueuePresentKHR);
    FN(vkCreateCommandPool);FN(vkDestroyCommandPool);FN(vkAllocateCommandBuffers);FN(vkResetCommandPool);FN(vkBeginCommandBuffer);FN(vkEndCommandBuffer);
    FN(vkCmdPipelineBarrier);FN(vkCmdCopyBufferToImage);FN(vkCmdBlitImage);FN(vkCmdClearColorImage);FN(vkQueueSubmit);
    FN(vkCreateFence);FN(vkDestroyFence);FN(vkWaitForFences);FN(vkResetFences);FN(vkCreateSemaphore);FN(vkDestroySemaphore);
    FN(vkCreateBuffer);FN(vkDestroyBuffer);FN(vkGetBufferMemoryRequirements);FN(vkAllocateMemory);FN(vkFreeMemory);FN(vkBindBufferMemory);FN(vkMapMemory);FN(vkUnmapMemory);
    FN(vkCreateImage);FN(vkDestroyImage);FN(vkGetImageMemoryRequirements);FN(vkBindImageMemory);
    FN(vkCreateImageView);FN(vkDestroyImageView);FN(vkCreateFramebuffer);FN(vkDestroyFramebuffer);FN(vkCreateRenderPass);FN(vkDestroyRenderPass);
    FN(vkCreateDescriptorSetLayout);FN(vkDestroyDescriptorSetLayout);FN(vkCreatePipelineLayout);FN(vkDestroyPipelineLayout);
    FN(vkCreateDescriptorPool);FN(vkDestroyDescriptorPool);FN(vkAllocateDescriptorSets);FN(vkUpdateDescriptorSets);
    FN(vkCreateShaderModule);FN(vkDestroyShaderModule);FN(vkCreateGraphicsPipelines);FN(vkDestroyPipeline);
    FN(vkCreateSampler);FN(vkDestroySampler);
    FN(vkCmdBeginRenderPass);FN(vkCmdEndRenderPass);FN(vkCmdBindPipeline);FN(vkCmdBindDescriptorSets);
    FN(vkCmdPushConstants);FN(vkCmdSetViewport);FN(vkCmdSetScissor);FN(vkCmdDraw);
#undef FN
    template<class F> void load_instance(F& function,const char* symbol,bool required=true){
        function=reinterpret_cast<F>(vkGetInstanceProcAddr(instance,symbol));
        if(required && !function)throw std::runtime_error(std::string("Missing Vulkan presentation entry ")+symbol);
    }
    template<class F> void load_device(F& function,const char* symbol,bool required=true){
        PFN_vkVoidFunction proc=vkGetDeviceProcAddr?vkGetDeviceProcAddr(device,symbol):nullptr;
        if(!proc)proc=vkGetInstanceProcAddr(instance,symbol);
        function=reinterpret_cast<F>(proc);
        if(required && !function)throw std::runtime_error(std::string("Missing Vulkan presentation entry ")+symbol);
    }
    void load_instance_entries(){
        load_instance(vkDestroyInstance,"vkDestroyInstance",!shared);
        load_instance(vkCreateWin32SurfaceKHR,"vkCreateWin32SurfaceKHR");
        load_instance(vkDestroySurfaceKHR,"vkDestroySurfaceKHR");
        load_instance(vkEnumeratePhysicalDevices,"vkEnumeratePhysicalDevices",!shared);
        load_instance(vkGetPhysicalDeviceProperties,"vkGetPhysicalDeviceProperties");
        load_instance(vkGetPhysicalDeviceQueueFamilyProperties,"vkGetPhysicalDeviceQueueFamilyProperties",!shared);
        load_instance(vkGetPhysicalDeviceMemoryProperties,"vkGetPhysicalDeviceMemoryProperties");
        load_instance(vkGetPhysicalDeviceFormatProperties,"vkGetPhysicalDeviceFormatProperties",false);
        load_instance(vkGetPhysicalDeviceSurfaceSupportKHR,"vkGetPhysicalDeviceSurfaceSupportKHR");
        load_instance(vkGetPhysicalDeviceSurfaceCapabilitiesKHR,"vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        load_instance(vkGetPhysicalDeviceSurfaceFormatsKHR,"vkGetPhysicalDeviceSurfaceFormatsKHR");
        load_instance(vkGetPhysicalDeviceSurfacePresentModesKHR,"vkGetPhysicalDeviceSurfacePresentModesKHR");
        load_instance(vkCreateDevice,"vkCreateDevice",!shared);
        load_instance(vkGetDeviceProcAddr,"vkGetDeviceProcAddr",false);
    }
    void load_device_entries(){
        load_device(vkDestroyDevice,"vkDestroyDevice",!shared);
        load_device(vkGetDeviceQueue,"vkGetDeviceQueue",!shared);
        load_device(vkDeviceWaitIdle,"vkDeviceWaitIdle",false);
        load_device(vkQueueWaitIdle,"vkQueueWaitIdle");
        load_device(vkCreateSwapchainKHR,"vkCreateSwapchainKHR");
        load_device(vkDestroySwapchainKHR,"vkDestroySwapchainKHR");
        load_device(vkGetSwapchainImagesKHR,"vkGetSwapchainImagesKHR");
        load_device(vkAcquireNextImageKHR,"vkAcquireNextImageKHR");
        load_device(vkQueuePresentKHR,"vkQueuePresentKHR");
        load_device(vkCreateCommandPool,"vkCreateCommandPool");
        load_device(vkDestroyCommandPool,"vkDestroyCommandPool");
        load_device(vkAllocateCommandBuffers,"vkAllocateCommandBuffers");
        load_device(vkResetCommandPool,"vkResetCommandPool");
        load_device(vkBeginCommandBuffer,"vkBeginCommandBuffer");
        load_device(vkEndCommandBuffer,"vkEndCommandBuffer");
        load_device(vkCmdPipelineBarrier,"vkCmdPipelineBarrier");
        load_device(vkCmdCopyBufferToImage,"vkCmdCopyBufferToImage");
        load_device(vkCmdBlitImage,"vkCmdBlitImage");
        load_device(vkCmdClearColorImage,"vkCmdClearColorImage");
        load_device(vkQueueSubmit,"vkQueueSubmit");
        load_device(vkCreateFence,"vkCreateFence");
        load_device(vkDestroyFence,"vkDestroyFence");
        load_device(vkWaitForFences,"vkWaitForFences");
        load_device(vkResetFences,"vkResetFences");
        load_device(vkCreateSemaphore,"vkCreateSemaphore");
        load_device(vkDestroySemaphore,"vkDestroySemaphore");
        load_device(vkCreateBuffer,"vkCreateBuffer");
        load_device(vkDestroyBuffer,"vkDestroyBuffer");
        load_device(vkGetBufferMemoryRequirements,"vkGetBufferMemoryRequirements");
        load_device(vkAllocateMemory,"vkAllocateMemory");
        load_device(vkFreeMemory,"vkFreeMemory");
        load_device(vkBindBufferMemory,"vkBindBufferMemory");
        load_device(vkMapMemory,"vkMapMemory");
        load_device(vkUnmapMemory,"vkUnmapMemory");
        load_device(vkCreateImage,"vkCreateImage");
        load_device(vkDestroyImage,"vkDestroyImage");
        load_device(vkGetImageMemoryRequirements,"vkGetImageMemoryRequirements");
        load_device(vkBindImageMemory,"vkBindImageMemory");
        // Direct graphics entries (required only when building direct pipelines).
        load_device(vkCreateImageView,"vkCreateImageView",false);
        load_device(vkDestroyImageView,"vkDestroyImageView",false);
        load_device(vkCreateFramebuffer,"vkCreateFramebuffer",false);
        load_device(vkDestroyFramebuffer,"vkDestroyFramebuffer",false);
        load_device(vkCreateRenderPass,"vkCreateRenderPass",false);
        load_device(vkDestroyRenderPass,"vkDestroyRenderPass",false);
        load_device(vkCreateDescriptorSetLayout,"vkCreateDescriptorSetLayout",false);
        load_device(vkDestroyDescriptorSetLayout,"vkDestroyDescriptorSetLayout",false);
        load_device(vkCreatePipelineLayout,"vkCreatePipelineLayout",false);
        load_device(vkDestroyPipelineLayout,"vkDestroyPipelineLayout",false);
        load_device(vkCreateDescriptorPool,"vkCreateDescriptorPool",false);
        load_device(vkDestroyDescriptorPool,"vkDestroyDescriptorPool",false);
        load_device(vkAllocateDescriptorSets,"vkAllocateDescriptorSets",false);
        load_device(vkUpdateDescriptorSets,"vkUpdateDescriptorSets",false);
        load_device(vkCreateShaderModule,"vkCreateShaderModule",false);
        load_device(vkDestroyShaderModule,"vkDestroyShaderModule",false);
        load_device(vkCreateGraphicsPipelines,"vkCreateGraphicsPipelines",false);
        load_device(vkDestroyPipeline,"vkDestroyPipeline",false);
        load_device(vkCreateSampler,"vkCreateSampler",false);
        load_device(vkDestroySampler,"vkDestroySampler",false);
        load_device(vkCmdBeginRenderPass,"vkCmdBeginRenderPass",false);
        load_device(vkCmdEndRenderPass,"vkCmdEndRenderPass",false);
        load_device(vkCmdBindPipeline,"vkCmdBindPipeline",false);
        load_device(vkCmdBindDescriptorSets,"vkCmdBindDescriptorSets",false);
        load_device(vkCmdPushConstants,"vkCmdPushConstants",false);
        load_device(vkCmdSetViewport,"vkCmdSetViewport",false);
        load_device(vkCmdSetScissor,"vkCmdSetScissor",false);
        load_device(vkCmdDraw,"vkCmdDraw",false);
    }
    bool has_direct_entries()const noexcept{
        return vkCreateImageView && vkDestroyImageView && vkCreateFramebuffer && vkDestroyFramebuffer &&
               vkCreateRenderPass && vkDestroyRenderPass && vkCreateDescriptorSetLayout && vkDestroyDescriptorSetLayout &&
               vkCreatePipelineLayout && vkDestroyPipelineLayout && vkCreateDescriptorPool && vkDestroyDescriptorPool &&
               vkAllocateDescriptorSets && vkUpdateDescriptorSets && vkCreateShaderModule && vkDestroyShaderModule &&
               vkCreateGraphicsPipelines && vkDestroyPipeline && vkCreateSampler && vkDestroySampler &&
               vkCmdBeginRenderPass && vkCmdEndRenderPass && vkCmdBindPipeline && vkCmdBindDescriptorSets &&
               vkCmdPushConstants && vkCmdSetViewport && vkCmdSetScissor && vkCmdDraw;
    }
    void create_surface(){
        VkWin32SurfaceCreateInfoKHR surface_info{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
        surface_info.hinstance=GetModuleHandleW(nullptr);surface_info.hwnd=window;
        check(vkCreateWin32SurfaceKHR(instance,&surface_info,nullptr,&surface),"Create window surface");
    }
    void create_slots(){
        for(auto& slot:slots){
            VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pool_info.queueFamilyIndex=family;
            check(vkCreateCommandPool(device,&pool_info,nullptr,&slot.pool),"Create presentation command pool");
            VkCommandBufferAllocateInfo command_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            command_info.commandPool=slot.pool;command_info.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;command_info.commandBufferCount=1;
            check(vkAllocateCommandBuffers(device,&command_info,&slot.command),"Allocate presentation commands");
            VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            check(vkCreateFence(device,&fence_info,nullptr,&slot.fence),"Create presentation fence");
            VkSemaphoreCreateInfo semaphore_info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            check(vkCreateSemaphore(device,&semaphore_info,nullptr,&slot.acquired),"Create acquire semaphore");
        }
    }
    void query_surface_usage(){
        VkSurfaceCapabilitiesKHR capabilities{};
        check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical,surface,&capabilities),"Read surface capabilities");
        can_color_attach=(capabilities.supportedUsageFlags&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)!=0;
        can_transfer_dst=(capabilities.supportedUsageFlags&VK_IMAGE_USAGE_TRANSFER_DST_BIT)!=0;
        if(!can_color_attach && !can_transfer_dst)throw std::runtime_error("Window surface supports neither color attachment nor transfer destination");
    }
    VkSurfaceFormatKHR choose_surface_format()const{
        unsigned formats=0;check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical,surface,&formats,nullptr),"Count surface formats");
        std::vector<VkSurfaceFormatKHR> list(formats);check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical,surface,&formats,list.data()),"Read surface formats");
        if(list.empty())throw std::runtime_error("Window surface has no formats");
        for(const auto& f:list)if(f.format==VK_FORMAT_B8G8R8A8_UNORM && f.colorSpace==VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)return f;
        for(const auto& f:list)if(f.format==VK_FORMAT_B8G8R8A8_UNORM)return f;
        for(const auto& f:list)if(f.format==VK_FORMAT_R8G8B8A8_UNORM && f.colorSpace==VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)return f;
        for(const auto& f:list)if(f.format==VK_FORMAT_R8G8B8A8_UNORM)return f;
        return list.front();
    }
    void destroy_direct_pipelines()noexcept{
        if(!device)return;
        if(overlay_pipeline && vkDestroyPipeline)vkDestroyPipeline(device,overlay_pipeline,nullptr);
        if(direct_pipeline && vkDestroyPipeline)vkDestroyPipeline(device,direct_pipeline,nullptr);
        if(pass && vkDestroyRenderPass)vkDestroyRenderPass(device,pass,nullptr);
        overlay_pipeline=VK_NULL_HANDLE;direct_pipeline=VK_NULL_HANDLE;pass=VK_NULL_HANDLE;
        direct_usable=false;overlay_usable=false;
    }
    void destroy_direct_static()noexcept{
        if(!device)return;
        destroy_direct_pipelines();
        if(overlay_sampler && vkDestroySampler)vkDestroySampler(device,overlay_sampler,nullptr);
        if(nearest_sampler && vkDestroySampler)vkDestroySampler(device,nearest_sampler,nullptr);
        if(descriptors && vkDestroyDescriptorPool)vkDestroyDescriptorPool(device,descriptors,nullptr);
        if(direct_layout && vkDestroyPipelineLayout)vkDestroyPipelineLayout(device,direct_layout,nullptr);
        if(direct_set_layout && vkDestroyDescriptorSetLayout)vkDestroyDescriptorSetLayout(device,direct_set_layout,nullptr);
        overlay_sampler=VK_NULL_HANDLE;nearest_sampler=VK_NULL_HANDLE;
        descriptors=VK_NULL_HANDLE;direct_layout=VK_NULL_HANDLE;direct_set_layout=VK_NULL_HANDLE;
        for(auto& slot:slots){slot.image_set=VK_NULL_HANDLE;slot.overlay_set=VK_NULL_HANDLE;slot.overlay_desc_dirty=true;}
    }
    void init_direct_static(){
#ifndef KON_HAS_PRESENT565_WIN
        return;
#else
        if(!shared || !can_color_attach || !has_direct_entries())return;
        try{
            const VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
            VkDescriptorSetLayoutCreateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            set_info.bindingCount=1;set_info.pBindings=&binding;
            check(vkCreateDescriptorSetLayout(device,&set_info,nullptr,&direct_set_layout),"Create direct descriptor layout");
            const VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT,0,48};
            VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            layout_info.setLayoutCount=1;layout_info.pSetLayouts=&direct_set_layout;
            layout_info.pushConstantRangeCount=1;layout_info.pPushConstantRanges=&push;
            check(vkCreatePipelineLayout(device,&layout_info,nullptr,&direct_layout),"Create direct pipeline layout");
            const VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2u*unsigned(slots.size())};
            VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            pool_info.maxSets=2u*unsigned(slots.size());pool_info.poolSizeCount=1;pool_info.pPoolSizes=&pool_size;
            check(vkCreateDescriptorPool(device,&pool_info,nullptr,&descriptors),"Create direct descriptor pool");
            for(auto& slot:slots){
                VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
                alloc.descriptorPool=descriptors;alloc.descriptorSetCount=1;alloc.pSetLayouts=&direct_set_layout;
                check(vkAllocateDescriptorSets(device,&alloc,&slot.image_set),"Allocate direct image descriptor");
                check(vkAllocateDescriptorSets(device,&alloc,&slot.overlay_set),"Allocate direct overlay descriptor");
                slot.overlay_desc_dirty=true;
            }
            VkSamplerCreateInfo sample{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            sample.magFilter=sample.minFilter=VK_FILTER_NEAREST;
            sample.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
            sample.addressModeU=sample.addressModeV=sample.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            check(vkCreateSampler(device,&sample,nullptr,&nearest_sampler),"Create direct nearest sampler");
            overlay_format_ok=true;overlay_linear_ok=true;
            if(vkGetPhysicalDeviceFormatProperties){
                VkFormatProperties props{};
                vkGetPhysicalDeviceFormatProperties(physical,VK_FORMAT_B8G8R8A8_UNORM,&props);
                constexpr VkFormatFeatureFlags need=VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
                overlay_format_ok=(props.optimalTilingFeatures&need)==need;
                overlay_linear_ok=(props.optimalTilingFeatures&VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)!=0;
            }
            if(overlay_format_ok){
                const VkFilter ov_filter=overlay_linear_ok?VK_FILTER_LINEAR:VK_FILTER_NEAREST;
                sample.magFilter=sample.minFilter=ov_filter;
                check(vkCreateSampler(device,&sample,nullptr,&overlay_sampler),"Create overlay sampler");
            }
            format=choose_surface_format().format;
            create_direct_pipelines(format);
        }catch(const std::exception&){
            destroy_direct_static();
        }
#endif
    }
    void create_direct_pipelines(VkFormat target_format){
        destroy_direct_pipelines();
#ifndef KON_HAS_PRESENT565_WIN
        (void)target_format;
#else
        if(!shared || !can_color_attach || !direct_layout || !nearest_sampler || !has_direct_entries())return;
        try{
            VkAttachmentDescription color{};
            color.format=target_format;color.samples=VK_SAMPLE_COUNT_1_BIT;
            color.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
            color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
            color.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;color.finalLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            const VkAttachmentReference reference{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
            VkSubpassDescription subpass{};subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
            subpass.colorAttachmentCount=1;subpass.pColorAttachments=&reference;
            const VkSubpassDependency dep{VK_SUBPASS_EXTERNAL,0,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,0};
            VkRenderPassCreateInfo pass_info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
            pass_info.attachmentCount=1;pass_info.pAttachments=&color;
            pass_info.subpassCount=1;pass_info.pSubpasses=&subpass;
            pass_info.dependencyCount=1;pass_info.pDependencies=&dep;
            check(vkCreateRenderPass(device,&pass_info,nullptr,&pass),"Create direct render pass");
            struct Module {
                Impl& p;VkShaderModule value=VK_NULL_HANDLE;
                Module(Impl& i,const std::uint32_t* code,std::size_t bytes):p(i){
                    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
                    info.codeSize=bytes;info.pCode=code;
                    check(p.vkCreateShaderModule(p.device,&info,nullptr,&value),"Create direct shader module");
                }
                ~Module(){if(value)p.vkDestroyShaderModule(p.device,value,nullptr);}
            };
            const Module vertex(*this,graphics_init_vert,sizeof(graphics_init_vert));
            const Module fragment(*this,graphics_present565_win_frag,sizeof(graphics_present565_win_frag));
            std::array<VkPipelineShaderStageCreateInfo,2> stages{};
            for(auto& s:stages){s.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;s.pName="main";}
            stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[0].module=vertex.value;
            stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;stages[1].module=fragment.value;
            VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo view{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            view.viewportCount=1;view.scissorCount=1;
            VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            raster.lineWidth=1.0f;
            VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            samples.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState attachment{};
            attachment.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT|VK_COLOR_COMPONENT_A_BIT;
            VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            blend.attachmentCount=1;blend.pAttachments=&attachment;
            const std::array<VkDynamicState,2> dynamics{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            dynamic.dynamicStateCount=unsigned(dynamics.size());dynamic.pDynamicStates=dynamics.data();
            VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            info.stageCount=unsigned(stages.size());info.pStages=stages.data();
            info.pVertexInputState=&input;info.pInputAssemblyState=&assembly;
            info.pViewportState=&view;info.pRasterizationState=&raster;
            info.pMultisampleState=&samples;info.pColorBlendState=&blend;
            info.pDynamicState=&dynamic;info.layout=direct_layout;info.renderPass=pass;
            check(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&info,nullptr,&direct_pipeline),"Create direct present pipeline");
            direct_usable=true;
            if(overlay_format_ok && overlay_sampler){
                try{
                    const VkBool32 overlay_flag=VK_TRUE;
                    const VkSpecializationMapEntry spec_entry{0,0,sizeof(VkBool32)};
                    const VkSpecializationInfo spec_info{1,&spec_entry,sizeof(VkBool32),&overlay_flag};
                    stages[1].pSpecializationInfo=&spec_info;
                    attachment.blendEnable=VK_TRUE;
                    attachment.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
                    attachment.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                    attachment.colorBlendOp=VK_BLEND_OP_ADD;
                    attachment.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
                    attachment.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                    attachment.alphaBlendOp=VK_BLEND_OP_ADD;
                    check(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&info,nullptr,&overlay_pipeline),"Create overlay present pipeline");
                    overlay_usable=true;
                }catch(const std::exception&){
                    overlay_pipeline=VK_NULL_HANDLE;overlay_usable=false;
                }
            }
        }catch(const std::exception&){
            destroy_direct_pipelines();
        }
#endif
    }
    Impl(HWND target,const std::string& preferred):window(target),shared(false){
        try{
            loader=LoadLibraryExW(L"vulkan-1.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
            if(!loader)throw std::runtime_error("System Vulkan loader is unavailable for presentation");
            vkGetInstanceProcAddr=reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(loader,"vkGetInstanceProcAddr"));
            if(!vkGetInstanceProcAddr)throw std::runtime_error("Missing Vulkan loader entry point");
            load_instance(vkCreateInstance,"vkCreateInstance");
            const char* extensions[]{VK_KHR_SURFACE_EXTENSION_NAME,VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
            VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
            application.pApplicationName="K-On native presentation";application.apiVersion=VK_API_VERSION_1_0;
            VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
            instance_info.pApplicationInfo=&application;instance_info.enabledExtensionCount=2;instance_info.ppEnabledExtensionNames=extensions;
            check(vkCreateInstance(&instance_info,nullptr,&instance),"Create presentation instance");
            load_instance_entries();
            create_surface();
            // Same adapter as the raster backend when it can present; otherwise
            // any adapter that can present to this window (automatic, no prompt).
            unsigned count=0;check(vkEnumeratePhysicalDevices(instance,&count,nullptr),"Enumerate presentation adapters");
            std::vector<VkPhysicalDevice> devices(count);check(vkEnumeratePhysicalDevices(instance,&count,devices.data()),"Read presentation adapters");
            int best=-1;
            for(unsigned pass_idx=0;pass_idx<2 && !physical;++pass_idx)for(auto candidate:devices){
                VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(candidate,&properties);
                if(pass_idx==0 && (preferred.empty() || preferred.find(properties.deviceName)==std::string::npos))continue;
                unsigned families=0;vkGetPhysicalDeviceQueueFamilyProperties(candidate,&families,nullptr);
                std::vector<VkQueueFamilyProperties> list(families);vkGetPhysicalDeviceQueueFamilyProperties(candidate,&families,list.data());
                for(unsigned n=0;n<families;++n){
                    VkBool32 supported=VK_FALSE;vkGetPhysicalDeviceSurfaceSupportKHR(candidate,n,surface,&supported);
                    if(supported && (list[n].queueFlags&VK_QUEUE_GRAPHICS_BIT)){physical=candidate;family=n;name=properties.deviceName;best=int(n);break;}
                }
                if(physical)break;
            }
            if(!physical || best<0)throw std::runtime_error("No Vulkan adapter can present to the game window");
            vkGetPhysicalDeviceMemoryProperties(physical,&memory_properties);
            const float priority=1.0f;
            VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            queue_info.queueFamilyIndex=family;queue_info.queueCount=1;queue_info.pQueuePriorities=&priority;
            const char* device_extensions[]{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
            VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
            device_info.queueCreateInfoCount=1;device_info.pQueueCreateInfos=&queue_info;
            device_info.enabledExtensionCount=1;device_info.ppEnabledExtensionNames=device_extensions;
            check(vkCreateDevice(physical,&device_info,nullptr,&device),"Create presentation device");
            load_device_entries();
            vkGetDeviceQueue(device,family,0,&queue);
            query_surface_usage();
            create_slots();
            create_swapchain();
        }catch(...){
            cleanup();
            throw;
        }
    }
    Impl(HWND target,const NativeVulkanShare& share):window(target),shared(true),queue_mutex(share.queue_mutex){
        if(!share || !share.instance || !share.physical || !share.device || !share.queue || !share.instance_proc || !share.queue_mutex)
            throw std::runtime_error("Shared Vulkan device is unavailable for presentation");
        try{
            instance=static_cast<VkInstance>(share.instance);
            physical=static_cast<VkPhysicalDevice>(share.physical);
            device=static_cast<VkDevice>(share.device);
            queue=static_cast<VkQueue>(share.queue);
            family=share.family;
            vkGetInstanceProcAddr=reinterpret_cast<PFN_vkGetInstanceProcAddr>(share.instance_proc);
            load_instance_entries();
            load_device_entries();
            VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(physical,&properties);
            name=properties.deviceName;
            vkGetPhysicalDeviceMemoryProperties(physical,&memory_properties);
            create_surface();
            VkBool32 supported=VK_FALSE;
            check(vkGetPhysicalDeviceSurfaceSupportKHR(physical,family,surface,&supported),"Check shared surface support");
            if(!supported)throw std::runtime_error("Shared Vulkan queue cannot present to the game window");
            query_surface_usage();
            create_slots();
            init_direct_static();
            create_swapchain();
        }catch(...){
            cleanup();
            throw;
        }
    }
    void cleanup()noexcept{
        if(device){
            try{
                if(swapchain)queue_wait_idle();
                wait_all_slots();
            }catch(...){
                for(auto& slot:slots){slot.busy=false;slot.held.reset();}
            }
            destroy_swapchain_images(images);
            if(swapchain && vkDestroySwapchainKHR){vkDestroySwapchainKHR(device,swapchain,nullptr);swapchain=VK_NULL_HANDLE;}
            destroy_source();
            for(auto& slot:slots){
                destroy_overlay(slot);
                if(slot.acquired && vkDestroySemaphore)vkDestroySemaphore(device,slot.acquired,nullptr);
                if(slot.fence && vkDestroyFence)vkDestroyFence(device,slot.fence,nullptr);
                if(slot.pool && vkDestroyCommandPool)vkDestroyCommandPool(device,slot.pool,nullptr);
                slot.acquired=VK_NULL_HANDLE;slot.fence=VK_NULL_HANDLE;slot.pool=VK_NULL_HANDLE;slot.command=nullptr;slot.busy=false;slot.held.reset();
            }
            destroy_direct_static();
            if(!shared && vkDestroyDevice)vkDestroyDevice(device,nullptr);
            device=nullptr;
        }
        if(surface && instance && vkDestroySurfaceKHR){vkDestroySurfaceKHR(instance,surface,nullptr);surface=VK_NULL_HANDLE;}
        if(!shared){
            if(instance && vkDestroyInstance){vkDestroyInstance(instance,nullptr);instance=nullptr;}
            if(loader){FreeLibrary(loader);loader=nullptr;}
        }
    }
    ~Impl(){cleanup();}
    void queue_wait_idle(){
        QueueGuard guard(queue_mutex);
        if(queue && vkQueueWaitIdle)vkQueueWaitIdle(queue);
    }
    void wait_slot(Slot& slot){
        if(slot.busy){
            check(vkWaitForFences(device,1,&slot.fence,VK_TRUE,kFenceTimeoutNs),"Wait presentation");
            slot.busy=false;
        }
        slot.held.reset();
    }
    void wait_all_slots(){
        for(auto& slot:slots)wait_slot(slot);
        cpu_active=false;
    }
    unsigned memory_type(unsigned bits,VkMemoryPropertyFlags wanted)const{
        for(unsigned n=0;n<memory_properties.memoryTypeCount;++n)
            if((bits&(1u<<n)) && (memory_properties.memoryTypes[n].propertyFlags&wanted)==wanted)return n;
        throw std::runtime_error("No suitable presentation memory type");
    }
    void destroy_swapchain_images(std::vector<SwapImage>& list)noexcept{
        if(!device)return;
        for(auto& img:list){
            if(img.framebuffer && vkDestroyFramebuffer)vkDestroyFramebuffer(device,img.framebuffer,nullptr);
            if(img.view && vkDestroyImageView)vkDestroyImageView(device,img.view,nullptr);
            if(img.rendered && vkDestroySemaphore)vkDestroySemaphore(device,img.rendered,nullptr);
        }
        list.clear();
    }
    void drop_swapchain(){
        // Wait for queue idle under the shared queue lock, then wait fences outside the lock.
        if(swapchain)queue_wait_idle();
        wait_all_slots();
        destroy_swapchain_images(images);
        if(swapchain && vkDestroySwapchainKHR){vkDestroySwapchainKHR(device,swapchain,nullptr);swapchain=VK_NULL_HANDLE;}
    }
    bool create_swapchain(){
        VkSurfaceCapabilitiesKHR capabilities{};
        check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical,surface,&capabilities),"Read surface capabilities");
        VkExtent2D target_extent=capabilities.currentExtent;
        if(target_extent.width==0xFFFFFFFFu || target_extent.height==0xFFFFFFFFu){
            RECT client{};GetClientRect(window,&client);
            target_extent.width=std::clamp(unsigned(std::max<long>(0,client.right-client.left)),capabilities.minImageExtent.width,capabilities.maxImageExtent.width);
            target_extent.height=std::clamp(unsigned(std::max<long>(0,client.bottom-client.top)),capabilities.minImageExtent.height,capabilities.maxImageExtent.height);
        }
        if(!target_extent.width || !target_extent.height)return false; // minimized
        can_color_attach=(capabilities.supportedUsageFlags&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)!=0;
        can_transfer_dst=(capabilities.supportedUsageFlags&VK_IMAGE_USAGE_TRANSFER_DST_BIT)!=0;
        if(!can_color_attach && !can_transfer_dst)throw std::runtime_error("Window surface supports neither color attachment nor transfer destination");
        const auto chosen=choose_surface_format();
        if(shared && can_color_attach && direct_layout && (!pass || chosen.format!=format)){
            // Existing framebuffers reference the old render pass; drain before rebuilding it.
            if(swapchain)drop_swapchain();
            create_direct_pipelines(chosen.format);
        }
        format=chosen.format;extent=target_extent;
        VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        info.surface=surface;
        info.minImageCount=std::max(2u,capabilities.minImageCount);
        if(capabilities.maxImageCount)info.minImageCount=std::min(info.minImageCount,capabilities.maxImageCount);
        info.imageFormat=chosen.format;info.imageColorSpace=chosen.colorSpace;info.imageExtent=extent;info.imageArrayLayers=1;
        info.imageUsage=(can_color_attach?VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT:0u)|(can_transfer_dst?VK_IMAGE_USAGE_TRANSFER_DST_BIT:0u);
        info.imageSharingMode=VK_SHARING_MODE_EXCLUSIVE;info.preTransform=capabilities.currentTransform;
        info.compositeAlpha=(capabilities.supportedCompositeAlpha&VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
            ?VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
            :static_cast<VkCompositeAlphaFlagBitsKHR>(capabilities.supportedCompositeAlpha&-capabilities.supportedCompositeAlpha);
        // Lowest latency first. The game paces its own frames, so presentation
        // must not queue them: MAILBOX shows the newest frame without tearing;
        // IMMEDIATE in a window is composited by DWM and behaves the same (the
        // 780M offers no MAILBOX); FIFO, always available, is the fallback.
        unsigned modes=0;std::vector<VkPresentModeKHR> available;
        if(vkGetPhysicalDeviceSurfacePresentModesKHR(physical,surface,&modes,nullptr)==VK_SUCCESS){
            available.resize(modes);
            vkGetPhysicalDeviceSurfacePresentModesKHR(physical,surface,&modes,available.data());
            available.resize(modes);
        }
        const auto has=[&](VkPresentModeKHR mode){return std::find(available.begin(),available.end(),mode)!=available.end();};
        info.presentMode=VK_PRESENT_MODE_FIFO_KHR;present_mode="fifo";
        if(has(VK_PRESENT_MODE_MAILBOX_KHR)){info.presentMode=VK_PRESENT_MODE_MAILBOX_KHR;present_mode="mailbox";}
        else if(has(VK_PRESENT_MODE_IMMEDIATE_KHR)){info.presentMode=VK_PRESENT_MODE_IMMEDIATE_KHR;present_mode="immediate";}
        if(info.presentMode!=VK_PRESENT_MODE_FIFO_KHR){
            info.minImageCount=std::max(3u,capabilities.minImageCount);
            if(capabilities.maxImageCount)info.minImageCount=std::min(info.minImageCount,capabilities.maxImageCount);
        }
        info.clipped=VK_TRUE;
        const auto old=swapchain;
        info.oldSwapchain=old;
        VkSwapchainKHR created=VK_NULL_HANDLE;
        check(vkCreateSwapchainKHR(device,&info,nullptr,&created),"Create swapchain");
        if(old){
            queue_wait_idle();
            wait_all_slots();
            destroy_swapchain_images(images);
            vkDestroySwapchainKHR(device,old,nullptr);
            swapchain=VK_NULL_HANDLE;
        }
        swapchain=created;
        unsigned count=0;check(vkGetSwapchainImagesKHR(device,swapchain,&count,nullptr),"Count swapchain images");
        std::vector<VkImage> handles(count);
        check(vkGetSwapchainImagesKHR(device,swapchain,&count,handles.data()),"Read swapchain images");
        images.resize(count);
        VkSemaphoreCreateInfo semaphore_info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        const bool build_views=pass && can_color_attach && vkCreateImageView && vkCreateFramebuffer;
        for(unsigned n=0;n<count;++n){
            images[n].image=handles[n];
            check(vkCreateSemaphore(device,&semaphore_info,nullptr,&images[n].rendered),"Create present semaphore");
            if(build_views){
                VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                view.image=handles[n];view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=format;
                view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
                check(vkCreateImageView(device,&view,nullptr,&images[n].view),"Create swapchain image view");
                VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
                fb.renderPass=pass;fb.attachmentCount=1;fb.pAttachments=&images[n].view;
                fb.width=extent.width;fb.height=extent.height;fb.layers=1;
                check(vkCreateFramebuffer(device,&fb,nullptr,&images[n].framebuffer),"Create swapchain framebuffer");
            }
        }
        return true;
    }
    void destroy_overlay(Slot& slot)noexcept{
        if(!device)return;
        if(slot.overlay_mapped && vkUnmapMemory){vkUnmapMemory(device,slot.overlay_staging_memory);slot.overlay_mapped=nullptr;}
        if(slot.overlay_staging && vkDestroyBuffer)vkDestroyBuffer(device,slot.overlay_staging,nullptr);
        if(slot.overlay_staging_memory && vkFreeMemory)vkFreeMemory(device,slot.overlay_staging_memory,nullptr);
        if(slot.overlay_view && vkDestroyImageView)vkDestroyImageView(device,slot.overlay_view,nullptr);
        if(slot.overlay_image && vkDestroyImage)vkDestroyImage(device,slot.overlay_image,nullptr);
        if(slot.overlay_image_memory && vkFreeMemory)vkFreeMemory(device,slot.overlay_image_memory,nullptr);
        slot.overlay_staging=VK_NULL_HANDLE;slot.overlay_staging_memory=VK_NULL_HANDLE;slot.overlay_staging_size=0;
        slot.overlay_view=VK_NULL_HANDLE;slot.overlay_image=VK_NULL_HANDLE;slot.overlay_image_memory=VK_NULL_HANDLE;
        slot.overlay_w=slot.overlay_h=0;slot.overlay_version=0;slot.overlay_ready=false;slot.overlay_desc_dirty=true;
    }
    // Caller must have waited slot.fence before calling.
    void ensure_overlay_storage(Slot& slot,unsigned width,unsigned height){
        if(slot.overlay_image && slot.overlay_w==width && slot.overlay_h==height)return;
        destroy_overlay(slot);
        const VkDeviceSize size=VkDeviceSize(width)*height*4u;
        VkBufferCreateInfo buffer_info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        buffer_info.size=size;buffer_info.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        check(vkCreateBuffer(device,&buffer_info,nullptr,&slot.overlay_staging),"Create overlay staging");
        VkMemoryRequirements req{};vkGetBufferMemoryRequirements(device,slot.overlay_staging,&req);
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize=req.size;
        alloc.memoryTypeIndex=memory_type(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkAllocateMemory(device,&alloc,nullptr,&slot.overlay_staging_memory),"Allocate overlay staging");
        check(vkBindBufferMemory(device,slot.overlay_staging,slot.overlay_staging_memory,0),"Bind overlay staging");
        check(vkMapMemory(device,slot.overlay_staging_memory,0,size,0,&slot.overlay_mapped),"Map overlay staging");
        slot.overlay_staging_size=size;
        VkImageCreateInfo image_info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        image_info.imageType=VK_IMAGE_TYPE_2D;image_info.format=VK_FORMAT_B8G8R8A8_UNORM;
        image_info.extent={width,height,1};image_info.mipLevels=1;image_info.arrayLayers=1;
        image_info.samples=VK_SAMPLE_COUNT_1_BIT;image_info.tiling=VK_IMAGE_TILING_OPTIMAL;
        image_info.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        image_info.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        check(vkCreateImage(device,&image_info,nullptr,&slot.overlay_image),"Create overlay image");
        vkGetImageMemoryRequirements(device,slot.overlay_image,&req);
        alloc.allocationSize=req.size;
        alloc.memoryTypeIndex=memory_type(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkAllocateMemory(device,&alloc,nullptr,&slot.overlay_image_memory),"Allocate overlay image");
        check(vkBindImageMemory(device,slot.overlay_image,slot.overlay_image_memory,0),"Bind overlay image");
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image=slot.overlay_image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=VK_FORMAT_B8G8R8A8_UNORM;
        view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        check(vkCreateImageView(device,&view,nullptr,&slot.overlay_view),"Create overlay image view");
        slot.overlay_w=width;slot.overlay_h=height;slot.overlay_ready=false;slot.overlay_desc_dirty=true;
    }
    void destroy_source()noexcept{
        if(!device)return;
        if(mapped && vkUnmapMemory){vkUnmapMemory(device,staging_memory);mapped=nullptr;}
        if(staging && vkDestroyBuffer)vkDestroyBuffer(device,staging,nullptr);
        if(staging_memory && vkFreeMemory)vkFreeMemory(device,staging_memory,nullptr);
        if(source && vkDestroyImage)vkDestroyImage(device,source,nullptr);
        if(source_memory && vkFreeMemory)vkFreeMemory(device,source_memory,nullptr);
        staging=VK_NULL_HANDLE;staging_memory=VK_NULL_HANDLE;source=VK_NULL_HANDLE;source_memory=VK_NULL_HANDLE;
        source_width=source_height=0;staging_size=0;
    }
    void prepare_source(unsigned width,unsigned height){
        if(width==source_width && height==source_height)return;
        wait_all_slots();
        destroy_source();
        staging_size=VkDeviceSize(width)*height*4u;
        VkBufferCreateInfo buffer_info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};buffer_info.size=staging_size;buffer_info.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        check(vkCreateBuffer(device,&buffer_info,nullptr,&staging),"Create presentation staging");
        VkMemoryRequirements requirements{};vkGetBufferMemoryRequirements(device,staging,&requirements);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=requirements.size;
        allocation.memoryTypeIndex=memory_type(requirements.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkAllocateMemory(device,&allocation,nullptr,&staging_memory),"Allocate presentation staging");
        check(vkBindBufferMemory(device,staging,staging_memory,0),"Bind presentation staging");
        check(vkMapMemory(device,staging_memory,0,staging_size,0,&mapped),"Map presentation staging");
        VkImageCreateInfo image_info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};image_info.imageType=VK_IMAGE_TYPE_2D;image_info.format=VK_FORMAT_B8G8R8A8_UNORM;
        image_info.extent={width,height,1};image_info.mipLevels=1;image_info.arrayLayers=1;image_info.samples=VK_SAMPLE_COUNT_1_BIT;image_info.tiling=VK_IMAGE_TILING_OPTIMAL;
        image_info.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;image_info.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        check(vkCreateImage(device,&image_info,nullptr,&source),"Create presentation image");
        vkGetImageMemoryRequirements(device,source,&requirements);allocation.allocationSize=requirements.size;
        allocation.memoryTypeIndex=memory_type(requirements.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkAllocateMemory(device,&allocation,nullptr,&source_memory),"Allocate presentation image");
        check(vkBindImageMemory(device,source,source_memory,0),"Bind presentation image");
        source_width=width;source_height=height;
    }
    void barrier(VkCommandBuffer command,VkImage image,VkImageLayout from,VkImageLayout to,VkAccessFlags src,VkAccessFlags dst,VkPipelineStageFlags src_stage,VkPipelineStageFlags dst_stage)const{
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.oldLayout=from;b.newLayout=to;b.srcAccessMask=src;b.dstAccessMask=dst;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdPipelineBarrier(command,src_stage,dst_stage,0,0,nullptr,0,nullptr,1,&b);
    }
    void compute_rect(unsigned width,unsigned height,int& sx0,int& sy0,int& sx1,int& sy1,int& dst_x,int& dst_y,int& dst_w,int& dst_h)const{
        double scale=std::min(double(extent.width)/width,double(extent.height)/height);
        // Slightly larger than the screen (1088 rows on a 1080 one): shown 1:1
        // with the few outer rows/columns cut, instead of a blurring 0.99x resample.
        sx0=0;sy0=0;sx1=int(width);sy1=int(height);
        if(scale<1.0 && scale>=0.97){
            scale=1.0;const int cw=std::min(int(width),int(extent.width)),ch=std::min(int(height),int(extent.height));
            sx0=(int(width)-cw)/2;sy0=(int(height)-ch)/2;sx1=sx0+cw;sy1=sy0+ch;
        }
        dst_w=std::clamp(int((sx1-sx0)*scale),1,int(extent.width));
        dst_h=std::clamp(int((sy1-sy0)*scale),1,int(extent.height));
        dst_x=(int(extent.width)-dst_w)/2;
        dst_y=(int(extent.height)-dst_h)/2;
    }
    bool supports_direct()const noexcept{return shared && can_color_attach && direct_usable;}
    bool supports_overlay()const noexcept{return supports_direct() && overlay_usable;}
    bool present_image(const NativePresentImage& image,bool linear,const OverlaySlice* overlay){
        if(!supports_direct() || !image || !image.width || !image.height)return false;
        if(stale && swapchain){stale=false;drop_swapchain();}
        if(!swapchain && !create_swapchain())return false;
        if(images.empty() || !pass || !direct_pipeline)return false;
        auto& slot=slots[next_slot];
        wait_slot(slot);
        unsigned index=0;
        auto result=vkAcquireNextImageKHR(device,swapchain,kAcquireTimeoutNs,slot.acquired,VK_NULL_HANDLE,&index);
        if(result==VK_ERROR_OUT_OF_DATE_KHR){drop_swapchain();create_swapchain();return false;}
        if(result==VK_TIMEOUT || result==VK_NOT_READY)return false;
        if(result!=VK_SUCCESS && result!=VK_SUBOPTIMAL_KHR)check(result,"Acquire swapchain image");
        if(index>=images.size() || !images[index].framebuffer)return false;
        const VkDescriptorImageInfo picture{nearest_sampler,static_cast<VkImageView>(image.image_view),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write_img{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write_img.dstSet=slot.image_set;write_img.descriptorCount=1;
        write_img.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write_img.pImageInfo=&picture;
        vkUpdateDescriptorSets(device,1,&write_img,0,nullptr);
        bool draw_overlay=false,upload_overlay=false;
        int sx0=0,sy0=0,sx1=0,sy1=0,dst_x=0,dst_y=0,dst_w=0,dst_h=0;
        compute_rect(image.width,image.height,sx0,sy0,sx1,sy1,dst_x,dst_y,dst_w,dst_h);
        int ov_x=0,ov_y=0,ov_w=0,ov_h=0,sc_x0=0,sc_y0=0,sc_x1=0,sc_y1=0;
        if(overlay && overlay->bgra && overlay->width && overlay->height && supports_overlay()){
            const unsigned raw_w=overlay->dst_w?overlay->dst_w:overlay->width;
            const unsigned raw_h=overlay->dst_h?overlay->dst_h:overlay->height;
            if(overlay->in_source_space){
                const int crop_w=std::max(1,sx1-sx0),crop_h=std::max(1,sy1-sy0);
                const double scale_x=double(dst_w)/double(crop_w),scale_y=double(dst_h)/double(crop_h);
                ov_x=dst_x+int(std::lround((double(overlay->dst_x)-double(sx0))*scale_x));
                ov_y=dst_y+int(std::lround((double(overlay->dst_y)-double(sy0))*scale_y));
                ov_w=std::max(1,int(std::lround(double(raw_w)*scale_x)));
                ov_h=std::max(1,int(std::lround(double(raw_h)*scale_y)));
            }else{
                ov_x=overlay->dst_x;ov_y=overlay->dst_y;ov_w=int(raw_w);ov_h=int(raw_h);
            }
            sc_x0=std::max(0,ov_x);sc_y0=std::max(0,ov_y);
            sc_x1=std::min(int(extent.width),ov_x+ov_w);sc_y1=std::min(int(extent.height),ov_y+ov_h);
            if(sc_x1>sc_x0 && sc_y1>sc_y0 && (!overlay->stride || overlay->stride>=overlay->width)){
                try{
                    ensure_overlay_storage(slot,overlay->width,overlay->height);
                    draw_overlay=true;
                    upload_overlay=!slot.overlay_ready || overlay->version==0 || slot.overlay_version!=overlay->version;
                    if(upload_overlay){
                        const unsigned src_stride=overlay->stride?overlay->stride:overlay->width;
                        const std::size_t row_bytes=std::size_t(overlay->width)*4u;
                        auto* dst_bytes=static_cast<std::uint8_t*>(slot.overlay_mapped);
                        for(unsigned y=0;y<overlay->height;++y)
                            std::memcpy(dst_bytes+std::size_t(y)*row_bytes,overlay->bgra+std::size_t(y)*src_stride,row_bytes);
                    }
                    if(slot.overlay_desc_dirty){
                        const VkDescriptorImageInfo ov_info{overlay_sampler,slot.overlay_view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                        VkWriteDescriptorSet write_ov{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                        write_ov.dstSet=slot.overlay_set;write_ov.descriptorCount=1;
                        write_ov.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write_ov.pImageInfo=&ov_info;
                        vkUpdateDescriptorSets(device,1,&write_ov,0,nullptr);
                        slot.overlay_desc_dirty=false;
                    }
                }catch(const std::exception&){
                    destroy_overlay(slot);
                    draw_overlay=false;upload_overlay=false;
                }
            }
        }
        check(vkResetCommandPool(device,slot.pool,0),"Reset presentation commands");
        VkCommandBufferBeginInfo begin_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin_info.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(slot.command,&begin_info),"Begin direct presentation");
        if(upload_overlay){
            // Slot fence was already waited, so the previous frame finished reading overlay_image.
            barrier(slot.command,slot.overlay_image,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            copy.imageExtent={overlay->width,overlay->height,1};
            vkCmdCopyBufferToImage(slot.command,slot.overlay_staging,slot.overlay_image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
            barrier(slot.command,slot.overlay_image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        }
        // The R5G6B5 source image is already in SHADER_READ_ONLY_OPTIMAL with a
        // prior submission barrier covering FRAGMENT_SHADER_BIT reads on this queue.
        VkClearValue clear{};clear.color={{0.0f,0.0f,0.0f,1.0f}};
        VkRenderPassBeginInfo area{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        area.renderPass=pass;area.framebuffer=images[index].framebuffer;
        area.renderArea.extent=extent;area.clearValueCount=1;area.pClearValues=&clear;
        vkCmdBeginRenderPass(slot.command,&area,VK_SUBPASS_CONTENTS_INLINE);
        const VkViewport viewport{0.0f,0.0f,float(extent.width),float(extent.height),0.0f,1.0f};
        vkCmdSetViewport(slot.command,0,1,&viewport);
        const VkRect2D game_scissor{{dst_x,dst_y},{unsigned(dst_w),unsigned(dst_h)}};
        vkCmdSetScissor(slot.command,0,1,&game_scissor);
        vkCmdBindPipeline(slot.command,VK_PIPELINE_BIND_POINT_GRAPHICS,direct_pipeline);
        vkCmdBindDescriptorSets(slot.command,VK_PIPELINE_BIND_POINT_GRAPHICS,direct_layout,0,1,&slot.image_set,0,nullptr);
        const std::array<int,12> push{int(image.width),int(image.height),sx0,sy0,sx1,sy1,image.edges?1:0,linear?1:0,dst_x,dst_y,dst_w,dst_h};
        vkCmdPushConstants(slot.command,direct_layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,unsigned(push.size()*sizeof(int)),push.data());
        vkCmdDraw(slot.command,3,1,0,0);
        if(draw_overlay){
            const VkRect2D ov_scissor{{sc_x0,sc_y0},{unsigned(sc_x1-sc_x0),unsigned(sc_y1-sc_y0)}};
            vkCmdSetScissor(slot.command,0,1,&ov_scissor);
            vkCmdBindPipeline(slot.command,VK_PIPELINE_BIND_POINT_GRAPHICS,overlay_pipeline);
            vkCmdBindDescriptorSets(slot.command,VK_PIPELINE_BIND_POINT_GRAPHICS,direct_layout,0,1,&slot.overlay_set,0,nullptr);
            const std::array<int,12> ov_push{int(overlay->width),int(overlay->height),0,0,int(overlay->width),int(overlay->height),0,0,ov_x,ov_y,ov_w,ov_h};
            vkCmdPushConstants(slot.command,direct_layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,unsigned(ov_push.size()*sizeof(int)),ov_push.data());
            vkCmdDraw(slot.command,3,1,0,0);
        }
        vkCmdEndRenderPass(slot.command);
        check(vkEndCommandBuffer(slot.command),"Finish direct presentation");
        check(vkResetFences(device,1,&slot.fence),"Reset presentation fence");
        const VkPipelineStageFlags wait_stage=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.waitSemaphoreCount=1;submit.pWaitSemaphores=&slot.acquired;submit.pWaitDstStageMask=&wait_stage;
        submit.commandBufferCount=1;submit.pCommandBuffers=&slot.command;
        submit.signalSemaphoreCount=1;submit.pSignalSemaphores=&images[index].rendered;
        VkPresentInfoKHR present_info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present_info.waitSemaphoreCount=1;present_info.pWaitSemaphores=&images[index].rendered;
        present_info.swapchainCount=1;present_info.pSwapchains=&swapchain;present_info.pImageIndices=&index;
        VkResult present_result=VK_SUCCESS;
        {
            QueueGuard guard(queue_mutex);
            const auto sub_result=vkQueueSubmit(queue,1,&submit,slot.fence);
            if(sub_result!=VK_SUCCESS){
                if(upload_overlay)slot.overlay_ready=false;
                check(sub_result,"Submit direct presentation");
            }
            slot.busy=true;
            slot.held=image.hold;
            if(upload_overlay){slot.overlay_ready=true;slot.overlay_version=overlay->version;}
            present_result=vkQueuePresentKHR(queue,&present_info);
        }
        next_slot=(next_slot+1u)%unsigned(slots.size());
        if(present_result==VK_ERROR_OUT_OF_DATE_KHR || present_result==VK_SUBOPTIMAL_KHR){
            drop_swapchain();
            create_swapchain();
        }else{
            check(present_result,"Present swapchain image");
        }
        return true;
    }
    bool present(const std::uint32_t* pixels,unsigned width,unsigned height,bool linear){
        auto* target=begin(width,height);if(!target)return false;
        std::memcpy(target,pixels,staging_size);return end(linear);
    }
    std::uint32_t* begin(unsigned width,unsigned height){
        if(!width || !height || !can_transfer_dst)return nullptr;
        if(stale && swapchain){stale=false;drop_swapchain();}
        if(!swapchain && !create_swapchain())return nullptr;
        if(!can_transfer_dst)return nullptr;
        prepare_source(width,height);
        pending_cpu_slot=next_slot;
        wait_slot(slots[pending_cpu_slot]);
        // Also ensure any earlier CPU slot finished reading the shared staging buffer.
        if(last_cpu_slot!=pending_cpu_slot)wait_slot(slots[last_cpu_slot]);
        cpu_active=true;
        return static_cast<std::uint32_t*>(mapped);
    }
    bool end(bool linear){
        if(!cpu_active || !swapchain || !mapped || !can_transfer_dst){cpu_active=false;return false;}
        cpu_active=false;
        auto& slot=slots[pending_cpu_slot];
        const unsigned width=source_width,height=source_height;
        unsigned index=0;auto result=vkAcquireNextImageKHR(device,swapchain,kAcquireTimeoutNs,slot.acquired,VK_NULL_HANDLE,&index);
        if(result==VK_ERROR_OUT_OF_DATE_KHR){drop_swapchain();create_swapchain();return false;}
        if(result==VK_TIMEOUT || result==VK_NOT_READY)return false;
        if(result!=VK_SUCCESS && result!=VK_SUBOPTIMAL_KHR)check(result,"Acquire swapchain image");
        check(vkResetFences(device,1,&slot.fence),"Reset presentation fence");
        check(vkResetCommandPool(device,slot.pool,0),"Reset presentation commands");
        VkCommandBufferBeginInfo begin_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin_info.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(slot.command,&begin_info),"Begin presentation");
        const auto target=images[index].image;
        barrier(slot.command,source,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={width,height,1};
        vkCmdCopyBufferToImage(slot.command,staging,source,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
        barrier(slot.command,source,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        barrier(slot.command,target,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkClearColorValue black{};VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdClearColorImage(slot.command,target,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&black,1,&range);
        barrier(slot.command,target,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        int sx0=0,sy0=0,sx1=0,sy1=0,x=0,y=0,w=0,h=0;
        compute_rect(width,height,sx0,sy0,sx1,sy1,x,y,w,h);
        VkImageBlit blit{};blit.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};blit.srcOffsets[0]={sx0,sy0,0};blit.srcOffsets[1]={sx1,sy1,1};
        blit.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};blit.dstOffsets[0]={x,y,0};blit.dstOffsets[1]={x+w,y+h,1};
        vkCmdBlitImage(slot.command,source,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,target,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&blit,linear?VK_FILTER_LINEAR:VK_FILTER_NEAREST);
        barrier(slot.command,target,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,VK_ACCESS_TRANSFER_WRITE_BIT,0,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        check(vkEndCommandBuffer(slot.command),"Finish presentation");
        const VkPipelineStageFlags wait_stage=VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.waitSemaphoreCount=1;submit.pWaitSemaphores=&slot.acquired;submit.pWaitDstStageMask=&wait_stage;
        submit.commandBufferCount=1;submit.pCommandBuffers=&slot.command;submit.signalSemaphoreCount=1;submit.pSignalSemaphores=&images[index].rendered;
        VkPresentInfoKHR present_info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};present_info.waitSemaphoreCount=1;present_info.pWaitSemaphores=&images[index].rendered;
        present_info.swapchainCount=1;present_info.pSwapchains=&swapchain;present_info.pImageIndices=&index;
        VkResult present_result=VK_SUCCESS;
        {
            QueueGuard guard(queue_mutex);
            check(vkQueueSubmit(queue,1,&submit,slot.fence),"Submit presentation");
            slot.busy=true;slot.held.reset();
            present_result=vkQueuePresentKHR(queue,&present_info);
        }
        last_cpu_slot=pending_cpu_slot;
        next_slot=(pending_cpu_slot+1u)%unsigned(slots.size());
        if(present_result==VK_ERROR_OUT_OF_DATE_KHR || present_result==VK_SUBOPTIMAL_KHR){
            drop_swapchain();
            create_swapchain();
        }else{
            check(present_result,"Present swapchain image");
        }
        return true;
    }
};
NativeVulkanPresenter::NativeVulkanPresenter(HWND window,const std::string& preferred):impl_(std::make_unique<Impl>(window,preferred)){}
NativeVulkanPresenter::NativeVulkanPresenter(HWND window,const NativeVulkanShare& share):impl_(std::make_unique<Impl>(window,share)){}
NativeVulkanPresenter::~NativeVulkanPresenter()=default;
bool NativeVulkanPresenter::shared_device()const noexcept{return impl_->shared;}
bool NativeVulkanPresenter::supports_direct()const noexcept{return impl_->supports_direct();}
bool NativeVulkanPresenter::supports_overlay()const noexcept{return impl_->supports_overlay();}
bool NativeVulkanPresenter::present_image(const NativePresentImage& image,bool linear,const OverlaySlice* overlay){return impl_->present_image(image,linear,overlay);}
bool NativeVulkanPresenter::present(const std::uint32_t* bgra,unsigned width,unsigned height,bool linear){return impl_->present(bgra,width,height,linear);}
void NativeVulkanPresenter::resized(){impl_->stale=true;}
std::uint32_t* NativeVulkanPresenter::begin_frame(unsigned width,unsigned height){return impl_->begin(width,height);}
bool NativeVulkanPresenter::end_frame(bool linear){return impl_->end(linear);}
const std::string& NativeVulkanPresenter::adapter()const{return impl_->name;}
const std::string& NativeVulkanPresenter::present_mode()const{return impl_->present_mode;}
}

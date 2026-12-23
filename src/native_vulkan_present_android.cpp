#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>
#include "native_vulkan_present_android.hpp"
#include "native_gpu_graphics_shader.hpp"
#include <android/native_window.h>
#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <vector>
namespace kon {
namespace {
void check(VkResult result,const char* what){if(result!=VK_SUCCESS)throw std::runtime_error(std::string("Window ")+what+" failed (VkResult "+std::to_string(int(result))+")");}
constexpr std::uint64_t kWait=1000000000ull;
}
struct AndroidVulkanPresenter::Impl {
    NativeVulkanShare share;VkInstance instance;VkPhysicalDevice physical;VkDevice device;VkQueue queue;VkPhysicalDeviceMemoryProperties memory{};
    VkSurfaceKHR surface=VK_NULL_HANDLE;VkSwapchainKHR swapchain=VK_NULL_HANDLE;VkFormat format=VK_FORMAT_UNDEFINED;VkExtent2D extent{};
    VkSurfaceTransformFlagBitsKHR transform=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;unsigned turns=0,width=0,height=0,shown=0;
    struct Image {VkImageView view=VK_NULL_HANDLE;VkFramebuffer target=VK_NULL_HANDLE;VkSemaphore rendered=VK_NULL_HANDLE;};std::vector<Image> images;
    struct Slot {
        VkCommandPool pool=VK_NULL_HANDLE;VkCommandBuffer command=nullptr;VkFence fence=VK_NULL_HANDLE;VkSemaphore acquired=VK_NULL_HANDLE;bool busy=false;
        VkDescriptorSet set=VK_NULL_HANDLE;VkBuffer staging=VK_NULL_HANDLE;VkDeviceMemory backing=VK_NULL_HANDLE;void* mapped=nullptr;VkDeviceSize bytes=0;
        VkDescriptorSet image_set=VK_NULL_HANDLE;ScanoutCompose held;
    };
    std::array<Slot,2> slots;unsigned next=0;
    VkDescriptorSetLayout set_layout=VK_NULL_HANDLE;VkPipelineLayout layout=VK_NULL_HANDLE;VkDescriptorPool descriptors=VK_NULL_HANDLE;VkRenderPass pass=VK_NULL_HANDLE;VkPipeline pipeline=VK_NULL_HANDLE;
    // The same for a frame that is an image of the rasterizer (present565.frag).
    VkDescriptorSetLayout image_set_layout=VK_NULL_HANDLE;VkPipelineLayout image_layout=VK_NULL_HANDLE;VkPipeline image_pipeline=VK_NULL_HANDLE;VkSampler sampler=VK_NULL_HANDLE;bool images_usable=true;
#define KON_PRESENT_FUNCTIONS(X) \
    X(vkCreateAndroidSurfaceKHR)X(vkDestroySurfaceKHR)X(vkGetPhysicalDeviceSurfaceSupportKHR)X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)X(vkGetPhysicalDeviceSurfaceFormatsKHR)\
    X(vkGetPhysicalDeviceMemoryProperties)X(vkCreateSwapchainKHR)X(vkDestroySwapchainKHR)X(vkGetSwapchainImagesKHR)X(vkAcquireNextImageKHR)X(vkQueuePresentKHR)X(vkQueueSubmit)X(vkQueueWaitIdle)\
    X(vkCreateImageView)X(vkDestroyImageView)X(vkCreateFramebuffer)X(vkDestroyFramebuffer)X(vkCreateRenderPass)X(vkDestroyRenderPass)X(vkCreateSemaphore)X(vkDestroySemaphore)\
    X(vkCreateFence)X(vkDestroyFence)X(vkWaitForFences)X(vkResetFences)X(vkCreateCommandPool)X(vkDestroyCommandPool)X(vkAllocateCommandBuffers)X(vkResetCommandPool)\
    X(vkBeginCommandBuffer)X(vkEndCommandBuffer)X(vkCmdPipelineBarrier)X(vkCmdBeginRenderPass)X(vkCmdEndRenderPass)X(vkCmdBindPipeline)X(vkCmdBindDescriptorSets)X(vkCmdPushConstants)\
    X(vkCmdSetViewport)X(vkCmdSetScissor)X(vkCmdDraw)X(vkCreateBuffer)X(vkDestroyBuffer)X(vkGetBufferMemoryRequirements)X(vkAllocateMemory)X(vkFreeMemory)X(vkBindBufferMemory)X(vkMapMemory)\
    X(vkCreateDescriptorSetLayout)X(vkDestroyDescriptorSetLayout)X(vkCreatePipelineLayout)X(vkDestroyPipelineLayout)X(vkCreateDescriptorPool)X(vkDestroyDescriptorPool)X(vkAllocateDescriptorSets)\
    X(vkUpdateDescriptorSets)X(vkCreateShaderModule)X(vkDestroyShaderModule)X(vkCreateGraphicsPipelines)X(vkDestroyPipeline)X(vkCreateSampler)X(vkDestroySampler)
#define X(n) PFN_##n n=nullptr;
    KON_PRESENT_FUNCTIONS(X)
#undef X
    explicit Impl(const NativeVulkanShare& s):share(s),instance(static_cast<VkInstance>(s.instance)),physical(static_cast<VkPhysicalDevice>(s.physical)),device(static_cast<VkDevice>(s.device)),queue(static_cast<VkQueue>(s.queue)){
        const auto get=reinterpret_cast<PFN_vkGetInstanceProcAddr>(s.instance_proc);
#define X(n) n=reinterpret_cast<PFN_##n>(get(instance,#n));if(!n)throw std::runtime_error("Missing Vulkan presentation entry " #n);
        KON_PRESENT_FUNCTIONS(X)
#undef X
        vkGetPhysicalDeviceMemoryProperties(physical,&memory);
        try{create();}catch(...){destroy();throw;}
    }
    ~Impl(){destroy();}
    void create(){
        const VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};set_info.bindingCount=1;set_info.pBindings=&binding;check(vkCreateDescriptorSetLayout(device,&set_info,nullptr,&set_layout),"binding layout");
        const VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT,0,16};
        VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};layout_info.setLayoutCount=1;layout_info.pSetLayouts=&set_layout;layout_info.pushConstantRangeCount=1;layout_info.pPushConstantRanges=&push;check(vkCreatePipelineLayout(device,&layout_info,nullptr,&layout),"pipeline layout");
        const VkDescriptorSetLayoutBinding image_binding{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};set_info.pBindings=&image_binding;check(vkCreateDescriptorSetLayout(device,&set_info,nullptr,&image_set_layout),"image binding layout");
        const VkPushConstantRange image_push{VK_SHADER_STAGE_FRAGMENT_BIT,0,32};layout_info.pSetLayouts=&image_set_layout;layout_info.pPushConstantRanges=&image_push;check(vkCreatePipelineLayout(device,&layout_info,nullptr,&image_layout),"image pipeline layout");
        VkSamplerCreateInfo sample{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};sample.magFilter=sample.minFilter=VK_FILTER_NEAREST;sample.addressModeU=sample.addressModeV=sample.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;check(vkCreateSampler(device,&sample,nullptr,&sampler),"sampler");
        const std::array<VkDescriptorPoolSize,2> sizes{{{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,unsigned(slots.size())},{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,unsigned(slots.size())}}};
        VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pool_info.maxSets=2u*unsigned(slots.size());pool_info.poolSizeCount=unsigned(sizes.size());pool_info.pPoolSizes=sizes.data();check(vkCreateDescriptorPool(device,&pool_info,nullptr,&descriptors),"descriptor pool");
        for(auto& slot:slots){
            VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};set.descriptorPool=descriptors;set.descriptorSetCount=1;set.pSetLayouts=&set_layout;check(vkAllocateDescriptorSets(device,&set,&slot.set),"descriptor");
            set.pSetLayouts=&image_set_layout;check(vkAllocateDescriptorSets(device,&set,&slot.image_set),"image descriptor");
            VkCommandPoolCreateInfo commands{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};commands.queueFamilyIndex=share.family;check(vkCreateCommandPool(device,&commands,nullptr,&slot.pool),"command pool");
            VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};allocate.commandPool=slot.pool;allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=1;check(vkAllocateCommandBuffers(device,&allocate,&slot.command),"commands");
            VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};check(vkCreateFence(device,&fence,nullptr,&slot.fence),"fence");
            VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};check(vkCreateSemaphore(device,&semaphore,nullptr,&slot.acquired),"semaphore");
        }
    }
    void destroy(){
        detach();
        for(auto& slot:slots){
            if(slot.staging)vkDestroyBuffer(device,slot.staging,nullptr);if(slot.backing)vkFreeMemory(device,slot.backing,nullptr);
            if(slot.acquired)vkDestroySemaphore(device,slot.acquired,nullptr);if(slot.fence)vkDestroyFence(device,slot.fence,nullptr);if(slot.pool)vkDestroyCommandPool(device,slot.pool,nullptr);slot={};
        }
        if(image_pipeline)vkDestroyPipeline(device,image_pipeline,nullptr);if(image_layout)vkDestroyPipelineLayout(device,image_layout,nullptr);if(image_set_layout)vkDestroyDescriptorSetLayout(device,image_set_layout,nullptr);if(sampler)vkDestroySampler(device,sampler,nullptr);
        image_pipeline=VK_NULL_HANDLE;image_layout=VK_NULL_HANDLE;image_set_layout=VK_NULL_HANDLE;sampler=VK_NULL_HANDLE;
        if(pipeline)vkDestroyPipeline(device,pipeline,nullptr);if(pass)vkDestroyRenderPass(device,pass,nullptr);if(descriptors)vkDestroyDescriptorPool(device,descriptors,nullptr);
        if(layout)vkDestroyPipelineLayout(device,layout,nullptr);if(set_layout)vkDestroyDescriptorSetLayout(device,set_layout,nullptr);
        pipeline=VK_NULL_HANDLE;pass=VK_NULL_HANDLE;descriptors=VK_NULL_HANDLE;layout=VK_NULL_HANDLE;set_layout=VK_NULL_HANDLE;
    }
    void finish(Slot& slot){
        if(slot.busy){check(vkWaitForFences(device,1,&slot.fence,VK_TRUE,5*kWait),"fence wait");slot.busy=false;}
        slot.held={};
    }
    void drop_swapchain(){
        // A fence does not cover the presentation that follows its drawing.
        if(swapchain){std::lock_guard lock(*share.queue_mutex);vkQueueWaitIdle(queue);}
        for(auto& slot:slots)finish(slot);
        for(auto& image:images){if(image.target)vkDestroyFramebuffer(device,image.target,nullptr);if(image.view)vkDestroyImageView(device,image.view,nullptr);if(image.rendered)vkDestroySemaphore(device,image.rendered,nullptr);}
        images.clear();if(swapchain)vkDestroySwapchainKHR(device,swapchain,nullptr);swapchain=VK_NULL_HANDLE;
    }
    void detach(){
        try{drop_swapchain();}catch(const std::exception&){swapchain=VK_NULL_HANDLE;images.clear();} // device lost: nothing left to wait for
        if(surface)vkDestroySurfaceKHR(instance,surface,nullptr);surface=VK_NULL_HANDLE;
    }
    VkSurfaceCapabilitiesKHR capabilities(){VkSurfaceCapabilitiesKHR out{};check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical,surface,&out),"capabilities");return out;}
    void create_pipeline(){
        if(pipeline)return;
        VkAttachmentDescription color{};color.format=format;color.samples=VK_SAMPLE_COUNT_1_BIT;color.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;color.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;color.finalLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        const VkAttachmentReference reference{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};VkSubpassDescription subpass{};subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;subpass.colorAttachmentCount=1;subpass.pColorAttachments=&reference;
        const VkSubpassDependency acquired{VK_SUBPASS_EXTERNAL,0,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,0};
        VkRenderPassCreateInfo pass_info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};pass_info.attachmentCount=1;pass_info.pAttachments=&color;pass_info.subpassCount=1;pass_info.pSubpasses=&subpass;pass_info.dependencyCount=1;pass_info.pDependencies=&acquired;
        check(vkCreateRenderPass(device,&pass_info,nullptr,&pass),"render pass");
        struct Module {Impl& p;VkShaderModule value=VK_NULL_HANDLE;Module(Impl& i,const std::uint32_t* code,std::size_t bytes):p(i){VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};info.codeSize=bytes;info.pCode=code;check(p.vkCreateShaderModule(p.device,&info,nullptr,&value),"shader");}~Module(){p.vkDestroyShaderModule(p.device,value,nullptr);}};
        const Module vertex(*this,graphics_init_vert,sizeof(graphics_init_vert)),fragment(*this,graphics_present_frag,sizeof(graphics_present_frag));
        std::array<VkPipelineShaderStageCreateInfo,2> stages{};for(auto& stage:stages){stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;stage.pName="main";}
        stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[0].module=vertex.value;stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;stages[1].module=fragment.value;
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo view{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};view.viewportCount=view.scissorCount=1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};raster.lineWidth=1.0f;
        VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};samples.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState attachment{};attachment.colorWriteMask=0xF;VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};blend.attachmentCount=1;blend.pAttachments=&attachment;
        const std::array dynamics{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};dynamic.dynamicStateCount=dynamics.size();dynamic.pDynamicStates=dynamics.data();
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};info.stageCount=2;info.pStages=stages.data();info.pVertexInputState=&input;info.pInputAssemblyState=&assembly;info.pViewportState=&view;info.pRasterizationState=&raster;info.pMultisampleState=&samples;info.pColorBlendState=&blend;info.pDynamicState=&dynamic;info.layout=layout;info.renderPass=pass;
        check(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&info,nullptr,&pipeline),"pipeline");
        // Without this one frames keep coming as samples.
        try{
            const Module sampled(*this,graphics_present565_frag,sizeof(graphics_present565_frag));stages[1].module=sampled.value;info.layout=image_layout;
            check(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&info,nullptr,&image_pipeline),"image pipeline");
        }catch(const std::exception&){image_pipeline=VK_NULL_HANDLE;images_usable=false;}
    }
    void rebuild(ANativeWindow* window,unsigned w,unsigned h){
        drop_swapchain();
        if(!surface){
            VkAndroidSurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};info.window=window;check(vkCreateAndroidSurfaceKHR(instance,&info,nullptr,&surface),"surface");
            VkBool32 supported=VK_FALSE;check(vkGetPhysicalDeviceSurfaceSupportKHR(physical,share.family,surface,&supported),"surface support");
            if(!supported)throw std::runtime_error("The GPU queue cannot present to the window");
        }
        const auto caps=capabilities();transform=caps.currentTransform;
        turns=transform==VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR?1u:transform==VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR?2u:transform==VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR?3u:0u;
        if(!turns)transform=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR; // anything else: the system turns it
        unsigned count=0;check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical,surface,&count,nullptr),"formats");std::vector<VkSurfaceFormatKHR> formats(count);check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical,surface,&count,formats.data()),"formats");
        const auto chosen=std::find_if(formats.begin(),formats.end(),[](const auto& f){return f.format==VK_FORMAT_R8G8B8A8_UNORM && f.colorSpace==VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;});
        if(chosen==formats.end())throw std::runtime_error("The window has no RGBA format");
        format=chosen->format;create_pipeline();
        width=w;height=h;extent=turns&1u?VkExtent2D{h,w}:VkExtent2D{w,h};
        VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};info.surface=surface;info.minImageCount=std::max(3u,caps.minImageCount);if(caps.maxImageCount)info.minImageCount=std::min(info.minImageCount,caps.maxImageCount);
        info.imageFormat=format;info.imageColorSpace=chosen->colorSpace;info.imageExtent=extent;info.imageArrayLayers=1;info.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;info.preTransform=transform;info.presentMode=VK_PRESENT_MODE_FIFO_KHR;info.clipped=VK_TRUE;
        info.compositeAlpha=caps.supportedCompositeAlpha&VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR?VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR:VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
        check(vkCreateSwapchainKHR(device,&info,nullptr,&swapchain),"swapchain");
        check(vkGetSwapchainImagesKHR(device,swapchain,&count,nullptr),"images");std::vector<VkImage> handles(count);check(vkGetSwapchainImagesKHR(device,swapchain,&count,handles.data()),"images");
        images.resize(count);
        for(unsigned n=0;n<count;++n){
            VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};view.image=handles[n];view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=format;view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};check(vkCreateImageView(device,&view,nullptr,&images[n].view),"image view");
            VkFramebufferCreateInfo target{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};target.renderPass=pass;target.attachmentCount=1;target.pAttachments=&images[n].view;target.width=extent.width;target.height=extent.height;target.layers=1;check(vkCreateFramebuffer(device,&target,nullptr,&images[n].target),"framebuffer");
            VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};check(vkCreateSemaphore(device,&semaphore,nullptr,&images[n].rendered),"semaphore");
        }
        shown=0;
    }
    // Memory for images the rasterizer does not hold (original resolution, or
    // parts the game drew itself).
    std::uint32_t* staging(Slot& slot,VkDeviceSize bytes){
        if(slot.bytes>=bytes)return static_cast<std::uint32_t*>(slot.mapped);
        if(slot.staging)vkDestroyBuffer(device,slot.staging,nullptr);if(slot.backing)vkFreeMemory(device,slot.backing,nullptr);slot.staging=VK_NULL_HANDLE;slot.backing=VK_NULL_HANDLE;slot.bytes=0;
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};info.size=bytes;info.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;check(vkCreateBuffer(device,&info,nullptr,&slot.staging),"staging buffer");
        VkMemoryRequirements need{};vkGetBufferMemoryRequirements(device,slot.staging,&need);
        constexpr VkMemoryPropertyFlags wanted=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;unsigned type=~0u;
        for(unsigned n=0;n<memory.memoryTypeCount && type==~0u;++n)if((need.memoryTypeBits&(1u<<n)) && (memory.memoryTypes[n].propertyFlags&wanted)==wanted)type=n;
        if(type==~0u)throw std::runtime_error("No memory for window images");
        VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocate.allocationSize=need.size;allocate.memoryTypeIndex=type;check(vkAllocateMemory(device,&allocate,nullptr,&slot.backing),"staging memory");check(vkBindBufferMemory(device,slot.staging,slot.backing,0),"staging bind");check(vkMapMemory(device,slot.backing,0,VK_WHOLE_SIZE,0,&slot.mapped),"staging map");
        slot.bytes=bytes;return static_cast<std::uint32_t*>(slot.mapped);
    }
    bool present(ANativeWindow* window,unsigned w,unsigned h,ScanoutCompose compose){
        auto& slot=slots[next];finish(slot);
        if(!swapchain || w!=width || h!=height)rebuild(window,w,h);
        const VkDeviceSize bytes=VkDeviceSize(w)*h*4u;
        ScanoutDirect direct;ScanoutTarget target{staging(slot,bytes),w,true};target.direct=&direct;compose(target);
        const bool sampled=direct.image && images_usable;
        if(direct.image && !sampled && !direct.samples)return false; // shows_images(): the next ones come as samples
        VkDescriptorBufferInfo source{slot.staging,0,bytes};unsigned stride=w;
        if(!sampled && direct.samples){
            const auto offset=reinterpret_cast<std::uintptr_t>(direct.samples)-reinterpret_cast<std::uintptr_t>(share.mapped);stride=direct.stride;
            source={static_cast<VkBuffer>(share.buffer),offset,(VkDeviceSize(h-1)*stride+w)*4u};
        }
        unsigned index=0;const auto got=vkAcquireNextImageKHR(device,swapchain,kWait/10,slot.acquired,VK_NULL_HANDLE,&index);
        if(got==VK_ERROR_OUT_OF_DATE_KHR){drop_swapchain();return false;}
        if(got==VK_ERROR_SURFACE_LOST_KHR){detach();return false;} // a new one is made for the next frame
        if(got==VK_TIMEOUT || got==VK_NOT_READY)return false;
        if(got!=VK_SUBOPTIMAL_KHR)check(got,"acquire");
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=slot.set;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;write.pBufferInfo=&source;
        const VkDescriptorImageInfo picture{sampler,static_cast<VkImageView>(direct.image.image_view),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        if(sampled){write.dstSet=slot.image_set;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pBufferInfo=nullptr;write.pImageInfo=&picture;}
        vkUpdateDescriptorSets(device,1,&write,0,nullptr);
        check(vkResetCommandPool(device,slot.pool,0),"command reset");VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;check(vkBeginCommandBuffer(slot.command,&begin),"commands");
        // An image needs none here: the rasterizer's own barrier after filling
        // it reaches the fragment shaders of every later submission to the queue.
        VkMemoryBarrier written{VK_STRUCTURE_TYPE_MEMORY_BARRIER};written.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;written.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        if(!sampled)vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,1,&written,0,nullptr,0,nullptr);
        VkRenderPassBeginInfo area{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};area.renderPass=pass;area.framebuffer=images[index].target;area.renderArea.extent=extent;vkCmdBeginRenderPass(slot.command,&area,VK_SUBPASS_CONTENTS_INLINE);
        const VkViewport view{0,0,float(extent.width),float(extent.height),0,1};const VkRect2D scissor{{0,0},extent};
        vkCmdBindPipeline(slot.command,VK_PIPELINE_BIND_POINT_GRAPHICS,sampled?image_pipeline:pipeline);vkCmdSetViewport(slot.command,0,1,&view);vkCmdSetScissor(slot.command,0,1,&scissor);
        if(sampled){
            const std::array<int,8> push{int(direct.image.width),int(direct.image.height),int(w),int(h),direct.image.edges?1:0,int(turns),0,0};
            vkCmdBindDescriptorSets(slot.command,VK_PIPELINE_BIND_POINT_GRAPHICS,image_layout,0,1,&slot.image_set,0,nullptr);vkCmdPushConstants(slot.command,image_layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,32,push.data());
        }else{
            const std::array<int,4> push{int(stride),int(w),int(h),int(turns)};
            vkCmdBindDescriptorSets(slot.command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&slot.set,0,nullptr);vkCmdPushConstants(slot.command,layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,16,push.data());
        }
        vkCmdDraw(slot.command,3,1,0,0);
        vkCmdEndRenderPass(slot.command);check(vkEndCommandBuffer(slot.command),"commands");
        check(vkResetFences(device,1,&slot.fence),"fence reset");
        const VkPipelineStageFlags stage=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.waitSemaphoreCount=1;submit.pWaitSemaphores=&slot.acquired;submit.pWaitDstStageMask=&stage;submit.commandBufferCount=1;submit.pCommandBuffers=&slot.command;submit.signalSemaphoreCount=1;submit.pSignalSemaphores=&images[index].rendered;
        VkPresentInfoKHR show{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};show.waitSemaphoreCount=1;show.pWaitSemaphores=&images[index].rendered;show.swapchainCount=1;show.pSwapchains=&swapchain;show.pImageIndices=&index;
        VkResult result;
        {
            std::lock_guard lock(*share.queue_mutex); // the render thread submits to the same queue
            check(vkQueueSubmit(queue,1,&submit,slot.fence),"submit");
            slot.busy=true;if(sampled || direct.samples)slot.held=std::move(compose);
            result=vkQueuePresentKHR(queue,&show);
        }
        next=(next+1)%slots.size();
        if(result==VK_ERROR_OUT_OF_DATE_KHR){drop_swapchain();return false;}
        if(result==VK_ERROR_SURFACE_LOST_KHR){detach();return false;}
        if(result!=VK_SUBOPTIMAL_KHR)check(result,"present");
        // The first buffers tell the window how the panel is mounted; turning
        // the device over changes it later. A stale turn still looks right, but
        // costs the system a composition, and not every driver reports it.
        if((result==VK_SUBOPTIMAL_KHR || got==VK_SUBOPTIMAL_KHR || shown<4 || shown%120u==0) && capabilities().currentTransform!=transform)drop_swapchain();
        ++shown;return true;
    }
};
AndroidVulkanPresenter::AndroidVulkanPresenter(const NativeVulkanShare& share):impl_(std::make_unique<Impl>(share)){}
AndroidVulkanPresenter::~AndroidVulkanPresenter()=default;
bool AndroidVulkanPresenter::present(ANativeWindow* window,unsigned width,unsigned height,ScanoutCompose compose){return impl_->present(window,width,height,std::move(compose));}
void AndroidVulkanPresenter::detach(){impl_->detach();}
unsigned AndroidVulkanPresenter::quarter_turns()const{return impl_->turns;}
bool AndroidVulkanPresenter::shows_images()const{return impl_->images_usable;}
}

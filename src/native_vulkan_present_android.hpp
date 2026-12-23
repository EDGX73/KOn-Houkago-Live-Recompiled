#pragma once
// Presentation through a swapchain on the rasterizer's own device. Copying the
// image into a window buffer on the CPU cost a fifth of the game's cycles at
// 4x/120 Hz, and those linear, unrotated buffers made the system compose every
// frame again on the GPU: on panels mounted sideways that also holds the CPU
// clusters at high clocks (measured on a Snapdragon 8 Gen 2).
#include "native_present_filter.hpp"
#include "native_vulkan_clear.hpp"
#include <memory>
struct ANativeWindow;
namespace kon {
// Not thread safe: the caller serializes every call with the window's lifetime.
class AndroidVulkanPresenter {
public:
    explicit AndroidVulkanPresenter(const NativeVulkanShare& share);
    ~AndroidVulkanPresenter();
    AndroidVulkanPresenter(const AndroidVulkanPresenter&)=delete;
    AndroidVulkanPresenter& operator=(const AndroidVulkanPresenter&)=delete;
    // Shows a width x height image. `compose` is kept until the GPU has read
    // what it reserves. False: no buffer this time, or the swapchain is being
    // rebuilt. Throws when this device cannot present.
    bool present(ANativeWindow* window,unsigned width,unsigned height,ScanoutCompose compose);
    // Before the window goes away: waits for the GPU and frees its surface.
    void detach();
    unsigned quarter_turns()const;
    // False once ScanoutDirect::image turned out not to be usable here;
    // samples still are.
    bool shows_images()const;
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}

#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "native_present_filter.hpp"
#include "native_vulkan_clear.hpp"
#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
namespace kon {
// Compact straight-alpha BGRA overlay (for example, the FPS/stats pill) drawn
// on top of a direct R5G6B5 frame in the same render pass.
struct OverlaySlice {
    // Straight (non-premultiplied) 32-bit BGRA pixels (B, G, R, A byte order).
    const std::uint32_t* bgra=nullptr;
    unsigned width=0,height=0,stride=0; // stride in pixels (0 => width)
    int dst_x=0,dst_y=0;
    unsigned dst_w=0,dst_h=0; // 0 => width, height
    // Monotonic content version; 0 always re-uploads. When unchanged (and the
    // dimensions match), the per-slot GPU texture is reused without memcpy.
    std::uint64_t version=0;
    // True: dst_* are in source image coordinates (0..image.width/height).
    // False: dst_* are in swapchain client pixel coordinates.
    bool in_source_space=false;
};
// Vulkan swapchain presentation for the native game window. It is owned and
// used only by the window's presentation thread.
// - Autonomous constructor: creates its own instance/device for CPU BGRA upload
//   and blit (used as fallback when no shared device can present).
// - Shared constructor: creates only a Win32 surface and swapchain on the
//   rasterizer's device so enlarged R5G6B5 images can be presented directly
//   with fused Edge-AA and optional RGBA overlay in a single render pass.
// Construction throws when no queue can present to the window; the caller then
// falls back to an autonomous presenter or GDI.
class NativeVulkanPresenter {
public:
    NativeVulkanPresenter(HWND window,const std::string& preferred_adapter);
    NativeVulkanPresenter(HWND window,const NativeVulkanShare& share);
    ~NativeVulkanPresenter();
    NativeVulkanPresenter(const NativeVulkanPresenter&)=delete;
    NativeVulkanPresenter& operator=(const NativeVulkanPresenter&)=delete;
    // True when borrowing the rasterizer's VkInstance/VkDevice/VkQueue.
    bool shared_device()const noexcept;
    // True only in shared mode with COLOR_ATTACHMENT_BIT and compiled direct pipeline.
    bool supports_direct()const noexcept;
    // True when the alpha-blended overlay pipeline is also available.
    bool supports_overlay()const noexcept;
    // Direct presentation of a finished R5G6B5 VkImageView (SHADER_READ_ONLY_OPTIMAL).
    // Holds `image.hold` until the presentation slot's fence completes.
    // Returns false when direct presentation is unavailable or the window has
    // no drawable area right now (minimized, resize, acquire timeout).
    bool present_image(const NativePresentImage& image,bool linear_filter,const OverlaySlice* overlay=nullptr);
    // Returns false when the window currently has no drawable area.
    bool present(const std::uint32_t* bgra,unsigned width,unsigned height,bool linear_filter);
    // Same as present, in two steps: the caller writes the image straight
    // into the returned upload memory (width*height BGRA words), then submits.
    std::uint32_t* begin_frame(unsigned width,unsigned height);
    bool end_frame(bool linear_filter);
    // The window changed size (full screen toggled): the next present rebuilds the swapchain.
    void resized();
    const std::string& adapter()const;
    const std::string& present_mode()const; // "mailbox", "immediate" or "fifo"
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}

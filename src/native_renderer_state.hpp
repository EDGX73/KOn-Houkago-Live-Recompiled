#pragma once
// Which renderer the runtime actually installed, for the Android app
// (GameActivity asks through extern "C" kon_renderer_name()). Static strings,
// lock-free: "unknown" until the renderer is chosen, then the same names the
// runtime prints in native_renderer=…
#include <atomic>
namespace kon {
enum class RendererKind { Unknown, VulkanResident, Vulkan, Cpu };
inline std::atomic<RendererKind>& renderer_kind() noexcept {
    static std::atomic<RendererKind> kind{RendererKind::Unknown};
    return kind;
}
inline void set_renderer_kind(RendererKind kind) noexcept { renderer_kind().store(kind, std::memory_order_release); }
inline const char* renderer_name() noexcept {
    switch (renderer_kind().load(std::memory_order_acquire)) {
    case RendererKind::VulkanResident: return "vulkan_resident";
    case RendererKind::Vulkan: return "vulkan";
    case RendererKind::Cpu: return "cpu";
    default: return "unknown";
    }
}
} // namespace kon

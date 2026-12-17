#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
namespace kon {
// Runtime side of the Android video settings (GameActivity.nativeSetVideo:
// fps, scale, fullscreen and showFps). android/ owns the JNI method; it packs
// what the player touched with request_video() and the runtime applies it at
// the next logic frame, so the values take effect without restarting the game.
//
// 0 in fps/scale and -1 in fullscreen/show_fps mean "leave unchanged". The
// runtime clamps every value and writes only what it can really honour into
// config/settings.ini (see BootstrapServices::apply_video_request).
struct VideoRequest {
    unsigned fps=0;       // 30 = original; 60/120/165 need the patched corpus
    unsigned scale=0;     // 1..4; the renderer decides whether it can honour it
    int fullscreen=-1;    // 0/1
    int show_fps=-1;      // 0/1
    bool empty() const noexcept { return !fps && !scale && fullscreen < 0 && show_fps < 0; }
};

// One pending request, lock-free: the app thread writes, the game thread reads.
inline std::atomic<std::uint64_t>& video_request_bits() noexcept {
    static std::atomic<std::uint64_t> bits{0};
    return bits;
}
inline void request_video(VideoRequest request) noexcept {
    if (request.empty()) return;
    const std::uint64_t fps = std::min<unsigned>(request.fps, 255u);
    const std::uint64_t scale = std::min<unsigned>(request.scale, 15u);
    const std::uint64_t fs = request.fullscreen < 0 ? 0u : (request.fullscreen ? 2u : 1u);
    const std::uint64_t sf = request.show_fps < 0 ? 0u : (request.show_fps ? 2u : 1u);
    auto& bits = video_request_bits();
    std::uint64_t cur = bits.load(std::memory_order_acquire);
    for (;;) {
        std::uint64_t next = cur;
        if (fps) next = (next & ~std::uint64_t(0xFFu)) | fps;
        if (scale) next = (next & ~(std::uint64_t(0xFu) << 8)) | (scale << 8);
        if (fs) next = (next & ~(std::uint64_t(0x3u) << 12)) | (fs << 12);
        if (sf) next = (next & ~(std::uint64_t(0x3u) << 14)) | (sf << 14);
        if (bits.compare_exchange_weak(cur, next, std::memory_order_release, std::memory_order_acquire)) break;
    }
}
inline bool take_video_request(VideoRequest& out) noexcept {
    const auto value = video_request_bits().exchange(0, std::memory_order_acquire);
    if (!value) return false;
    out.fps = static_cast<unsigned>(value & 0xFFu);
    out.scale = static_cast<unsigned>((value >> 8) & 0xFu);
    const auto fullscreen = static_cast<unsigned>((value >> 12) & 0x3u);
    const auto show_fps = static_cast<unsigned>((value >> 14) & 0x3u);
    out.fullscreen = fullscreen ? static_cast<int>(fullscreen - 1u) : -1;
    out.show_fps = show_fps ? static_cast<int>(show_fps - 1u) : -1;
    return true;
}
} // namespace kon

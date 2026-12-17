#pragma once
// Shader storage uses two chunks for the raster working set and a separate
// host-visible range for the images read by the presentation thread.
#include <cstdint>
namespace kon::vulkan_storage {
// 128 MiB, the minimum maxStorageBufferRange every Vulkan device guarantees.
inline constexpr std::uint32_t kChunkWords = 33'554'432u;
inline constexpr std::uint32_t kChunkBytes = kChunkWords * 4u;
struct Layout {
    static constexpr unsigned slot_words=8u*1024u*1024u,texture_base=2u*slot_words;
    static constexpr unsigned max_scale=4,plane_words=512u*272u*max_scale*max_scale,planes=4;
    // At most one current image per plane, two deferred window reads,
    // one GPU submission in flight and one being prepared.
    static constexpr unsigned images=planes+4,scanout_words=images*plane_words;
    unsigned texture_words,plane_base,raster_words,host_words;
    constexpr explicit Layout(bool mobile):
        texture_words((mobile?16u:32u)*1024u*1024u),plane_base(texture_base+texture_words),
        raster_words(plane_base+planes*plane_words),host_words(raster_words+scanout_words){}
    constexpr bool fits_shaders()const{
        return plane_base>=kChunkWords && raster_words<=2u*kChunkWords && scanout_words<=kChunkWords;
    }
};
static_assert(Layout(false).fits_shaders() && Layout(true).fits_shaders());
// Largest index a chunk can hold; the boundary belongs to the next chunk.
inline std::uint32_t chunk_of(std::uint64_t word) noexcept { return static_cast<std::uint32_t>(word / kChunkWords); }
inline std::uint32_t offset_in_chunk(std::uint64_t word) noexcept { return static_cast<std::uint32_t>(word % kChunkWords); }
// Words the chunk covers for a given capacity (0 for chunks past the end).
inline std::uint32_t chunk_words(std::uint64_t capacity, std::uint32_t chunk) noexcept {
    const std::uint64_t begin = std::uint64_t(chunk) * kChunkWords;
    if (begin >= capacity) return 0u;
    const auto remaining = capacity - begin;
    return static_cast<std::uint32_t>(remaining < kChunkWords ? remaining : kChunkWords);
}
inline std::uint32_t chunk_count(std::uint64_t capacity) noexcept {
    return static_cast<std::uint32_t>((capacity + kChunkWords - 1u) / kChunkWords);
}
// Descriptor offsets must be multiples of minStorageBufferOffsetAlignment. A
// chunk starts at a 128 MiB multiple, so it is aligned for every power-of-two
// alignment up to 128 MiB (the usual values are 16..256 bytes).
inline bool chunk_offset_aligned(std::uint32_t chunk, std::uint64_t alignment) noexcept {
    const std::uint64_t offset = std::uint64_t(chunk) * kChunkBytes;
    return alignment == 0u || offset % alignment == 0u;
}
} // namespace kon::vulkan_storage

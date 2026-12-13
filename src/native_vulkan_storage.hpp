#pragma once
// Storage layout of the Vulkan raster backend, in one place: a descriptor may
// map at most maxStorageBufferRange bytes (128 MiB guaranteed), so the 328 MiB
// of state split into fixed chunks addressed by (chunk, offset).
#include <cstdint>
namespace kon::vulkan_storage {
// 128 MiB, the minimum maxStorageBufferRange every Vulkan device guarantees.
inline constexpr std::uint32_t kChunkWords = 33'554'432u;
inline constexpr std::uint32_t kChunkBytes = kChunkWords * 4u;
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

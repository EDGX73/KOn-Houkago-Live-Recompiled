#pragma once
#include "native_save_container.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

// Unlock every marker counted by the game's clear-rate screen (924 bits in
// three fixed 9,992-byte slots).  Mirrors tools/unlock_save.py exactly:
//   * only a documented KONPCSV1 container with identity ULJM05709/SYSTEM00/
//     SYSTEM.DAT and known section 0 layout/header is accepted;
//   * every slot's flags are validated (low id bits, used bit, fixed bit 3,
//     no unknown high bits) and at least one slot must be used;
//   * only the 42 counted marker words (OR masks) of used slots change;
//   * everything else (scores, metadata, key, other sections, unused slots,
//     reserved bits inside marker words) is preserved byte for byte;
//   * the container CRC32 is recalculated by NativeSaveContainer::encode;
//   * the operation is idempotent and writes atomically through
//     NativeSaveContainer::write (validate previous file, durable replace).
namespace kon {

struct NativeSaveSlotReport {
    unsigned slot = 0; // 1..3
    std::uint32_t flags = 0;
    bool used = false;
    bool modified = false;
    unsigned markersBefore = 0;
    unsigned markersAfter = 0;
    int percentBefore = 0;
    int percentAfter = 0;
    float baselinePercent = 0.0f;
};

struct NativeSaveUnlockOutcome {
    std::vector<std::uint8_t> encoded;
    std::vector<NativeSaveSlotReport> slots;
    bool modified = false;
};

class SaveMissingError : public std::runtime_error {
public:
    explicit SaveMissingError(const std::string& message) : std::runtime_error(message) {}
};

class NoUsedSlotError : public std::runtime_error {
public:
    explicit NoUsedSlotError(const std::string& message) : std::runtime_error(message) {}
};

class NativeSaveUnlock {
public:
    static constexpr const char* kExpectedGame = "ULJM05709";
    static constexpr const char* kExpectedSlot = "SYSTEM00";
    static constexpr const char* kExpectedFile = "SYSTEM.DAT";
    static constexpr unsigned kSlotSize = 9992;
    static constexpr unsigned kSlotCount = 3;
    static constexpr unsigned kSection0Size = 16 + kSlotCount * kSlotSize;
    static constexpr unsigned kUnlockBase = 2108;
    static constexpr unsigned kMarkerTotal = 924;
    static constexpr unsigned kBaselineFloatOffset = 9984;
    static constexpr std::array<std::uint8_t, 16> kSection0Header{
        0x4E, 0x4F, 0x4B, 0x50, 0x00, 0x00, 0x0A, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

    struct MarkerMask {
        unsigned offset;
        std::uint32_t mask;
    };

    // Offset relative to kUnlockBase -> counted marker bits.  Derived from the
    // game's five counters (382 + 50 + 95 + 36 + 361 = 924 distinct bits).
    inline static constexpr std::array<MarkerMask, 42> kMarkerMasks{{
        {0, 0xFFFFFFFFu}, {4, 0xFFFFFFFFu}, {8, 0x000000FFu},
        {12, 0x0007FFFFu}, {16, 0x0007FFFFu},
        {24, 0x0007FFFFu}, {32, 0x0002FFFFu},
        {36, 0xFFFFFFFFu}, {40, 0xFFFFFFFFu}, {44, 0xFFFFFFFFu},
        {48, 0xFFFFFFFFu}, {52, 0xFFFFFFFFu}, {56, 0xFFFFFFFFu},
        {60, 0xFFFFFFFFu}, {64, 0xFFFFFFFFu}, {68, 0xFFFFFFFFu},
        {72, 0xFFFFFFFFu}, {76, 0xFFFFFFFFu}, {80, 0x000001FFu},
        {132, 0xF9FFE7FFu}, {136, 0xFF9FFE7Fu}, {140, 0xE00003E7u},
        {144, 0x0FFFFFFFu},
        {148, 0x003FFFFFu}, {152, 0x001FFFFFu}, {156, 0x001FFFFFu},
        {160, 0x001FFFFFu}, {164, 0x001FFFFFu},
        {168, 0x0000000Fu}, {172, 0x0000000Fu}, {176, 0x0000000Fu},
        {180, 0x0000000Fu}, {184, 0x0000000Fu},
        {188, 0xC7FFFFFFu}, {192, 0x00100FF1u}, {196, 0x000001F8u},
        {200, 0xFFFFFFFFu}, {204, 0xFFFFFFFFu}, {208, 0xFFFFFFFFu},
        {212, 0x0000001Fu},
        {232, 0xFFFFFFFFu}, {236, 0x0003FFFFu},
    }};

    static std::uint32_t read_word(std::span<const std::uint8_t> bytes, std::size_t offset) {
        if (offset > bytes.size() || bytes.size() - offset < 4)
            throw std::runtime_error("Truncated K-On save field");
        return std::uint32_t(bytes[offset]) | (std::uint32_t(bytes[offset + 1]) << 8u)
            | (std::uint32_t(bytes[offset + 2]) << 16u) | (std::uint32_t(bytes[offset + 3]) << 24u);
    }

    static void write_word(std::vector<std::uint8_t>& out, std::size_t offset, std::uint32_t value) {
        if (offset > out.size() || out.size() - offset < 4)
            throw std::runtime_error("Truncated K-On save field");
        for (unsigned n = 0; n < 4; ++n) out[offset + n] = static_cast<std::uint8_t>(value >> (n * 8u));
    }

    static unsigned marker_count_at(std::span<const std::uint8_t> data, std::size_t blockStart) {
        if (blockStart > data.size() || data.size() - blockStart < kSlotSize)
            throw std::runtime_error("Invalid save slot size");
        unsigned total = 0;
        for (const auto& marker : kMarkerMasks) {
            const auto word = read_word(data, blockStart + kUnlockBase + marker.offset);
            total += static_cast<unsigned>(std::popcount(word & marker.mask));
        }
        return total;
    }

    static unsigned marker_count(std::span<const std::uint8_t> block) {
        if (block.size() != kSlotSize) throw std::runtime_error("Invalid save slot size");
        return marker_count_at(block, 0);
    }

    static float baseline_percent_at(std::span<const std::uint8_t> data, std::size_t blockStart) {
        if (blockStart > data.size() || data.size() - blockStart < kSlotSize)
            throw std::runtime_error("Invalid save slot size");
        return std::bit_cast<float>(read_word(data, blockStart + kBaselineFloatOffset));
    }

    static float baseline_percent(std::span<const std::uint8_t> block) {
        if (block.size() != kSlotSize) throw std::runtime_error("Invalid save slot size");
        return baseline_percent_at(block, 0);
    }

    static int displayed_percent_at(std::span<const std::uint8_t> data, std::size_t blockStart) {
        const unsigned unlocked = marker_count_at(data, blockStart);
        const double baseline = static_cast<double>(baseline_percent_at(data, blockStart));
        const double total = static_cast<double>(kMarkerTotal);
        const double remaining = 1.0 - baseline * 0.01;
        double value = 0.0;
        if (remaining < 1.0 / total) {
            // The game clamps the denominator to 1.0 before dividing.
            const double raw = static_cast<double>(unlocked) - total * baseline * 0.01;
            value = raw * 100.0;
        } else {
            value = (static_cast<double>(unlocked) - total * baseline * 0.01)
                / (total * remaining) * 100.0;
        }
        if (value < 0.0) value = 0.0;
        if (value > 100.0) value = 100.0;
        return static_cast<int>(value);
    }

    static int displayed_percent(std::span<const std::uint8_t> block) {
        if (block.size() != kSlotSize) throw std::runtime_error("Invalid save slot size");
        return displayed_percent_at(block, 0);
    }

    static void validate_section0(std::span<const std::uint8_t> section0) {
        if (section0.size() != kSection0Size)
            throw std::runtime_error("Unsupported K-On save section 0 size " + std::to_string(section0.size())
                + "; expected " + std::to_string(kSection0Size));
        if (!std::equal(kSection0Header.begin(), kSection0Header.end(), section0.begin()))
            throw std::runtime_error("Unknown K-On save section 0 header");
    }

    struct SlotState {
        bool used = false;
        std::uint32_t flags = 0;
    };

    static SlotState slot_state(std::span<const std::uint8_t> section0, unsigned index) {
        const std::size_t start = 16 + std::size_t(index) * kSlotSize;
        const std::uint32_t flags = read_word(section0, start);
        if (flags & ~0x0Fu) {
            char buffer[96]{};
            std::snprintf(buffer, sizeof buffer, "Unknown flag bits in save slot %u: 0x%08X",
                index + 1, static_cast<unsigned>(flags));
            throw std::runtime_error(buffer);
        }
        if ((flags & 3u) != index)
            throw std::runtime_error("Save slot " + std::to_string(index + 1) + " has mismatched id "
                + std::to_string(flags & 3u));
        if (!(flags & 8u))
            throw std::runtime_error("Save slot " + std::to_string(index + 1) + " is missing the fixed flag bit");
        return SlotState{(flags & 4u) != 0, flags};
    }

    static std::pair<std::vector<std::uint8_t>, std::vector<NativeSaveSlotReport>>
    unlock_section0(std::span<const std::uint8_t> section0, std::span<const unsigned> slots = {}) {
        validate_section0(section0);
        bool selected[kSlotCount] = {false, false, false};
        if (slots.empty()) {
            selected[0] = selected[1] = selected[2] = true;
        } else {
            for (const unsigned number : slots) {
                if (number < 1 || number > kSlotCount)
                    throw std::runtime_error("Slot number must be 1, 2 or 3");
                selected[number - 1] = true;
            }
        }

        std::vector<std::uint8_t> out(section0.begin(), section0.end());
        std::vector<NativeSaveSlotReport> report;
        report.reserve(kSlotCount);
        bool any_used = false;
        for (unsigned index = 0; index < kSlotCount; ++index) {
            const std::size_t start = 16 + std::size_t(index) * kSlotSize;
            const auto block = section0.subspan(start, kSlotSize);
            const auto state = slot_state(section0, index);
            any_used = any_used || state.used;
            NativeSaveSlotReport entry;
            entry.slot = index + 1;
            entry.flags = state.flags;
            entry.used = state.used;
            if (state.used && selected[index]) {
                entry.baselinePercent = baseline_percent_at(section0, start);
                entry.markersBefore = marker_count_at(section0, start);
                entry.percentBefore = displayed_percent_at(section0, start);
                bool changed = false;
                for (const auto& marker : kMarkerMasks) {
                    const std::size_t absolute = start + kUnlockBase + marker.offset;
                    const auto word = read_word(out, absolute);
                    const auto new_word = word | marker.mask;
                    if (new_word != word) {
                        write_word(out, absolute, new_word);
                        changed = true;
                    }
                }
                entry.markersAfter = marker_count_at(out, start);
                entry.percentAfter = displayed_percent_at(out, start);
                entry.modified = changed;
            }
            report.push_back(entry);
        }
        if (!any_used) throw NoUsedSlotError("No used save slot found");
        return {std::move(out), std::move(report)};
    }

    static NativeSaveUnlockOutcome unlock_container(NativeSaveContainer container,
                                                     std::span<const unsigned> slots = {}) {
        if (container.game != kExpectedGame || container.slot != kExpectedSlot
            || container.file != kExpectedFile)
            throw std::runtime_error("Unexpected save identity inside the PC container");
        auto [section0, report] = unlock_section0(container.sections[0], slots);
        container.sections[0] = std::move(section0);
        NativeSaveUnlockOutcome outcome;
        outcome.encoded = container.encode();
        outcome.slots = std::move(report);
        for (const auto& row : outcome.slots) outcome.modified = outcome.modified || row.modified;
        return outcome;
    }

    static void validate_names(std::span<const std::uint8_t> data) {
        if (data.size() < 20 + 13 + 20 + 13) throw std::runtime_error("Truncated PC save body");
        const auto body = data.subspan(20);
        const auto check = [&](std::size_t offset, std::size_t limit, const char* label) {
            const auto raw = body.subspan(offset, limit);
            std::size_t end = 0;
            while (end < limit && raw[end] != 0) ++end;
            if (end == 0 || end >= limit)
                throw std::runtime_error(std::string("Invalid PC save ") + label);
            for (std::size_t i = end + 1; i < limit; ++i) {
                if (raw[i] != 0)
                    throw std::runtime_error(std::string("Trailing bytes in PC save ") + label);
            }
            for (std::size_t i = 0; i < end; ++i) {
                if (raw[i] < 0x20 || raw[i] > 0x7E)
                    throw std::runtime_error(std::string("Invalid PC save ") + label);
            }
        };
        check(0, 13, "game");
        check(13, 20, "slot");
        check(33, 13, "file");
    }

    static NativeSaveUnlockOutcome unlock_bytes(std::span<const std::uint8_t> data,
                                                std::span<const unsigned> slots = {}) {
        auto container = NativeSaveContainer::decode(data);
        validate_names(data);
        return unlock_container(std::move(container), slots);
    }

    static NativeSaveUnlockOutcome unlock_file(const std::filesystem::path& path,
                                               std::span<const unsigned> slots = {}) {
        return unlock_bytes(read_raw_file(path), slots);
    }

    static std::vector<std::uint8_t> read_raw_file(const std::filesystem::path& path) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec) || ec)
            throw SaveMissingError("Save file not found");
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        if (!input) throw std::runtime_error("Cannot open native save");
        const auto size = input.tellg();
        if (size < 0 || static_cast<std::uintmax_t>(size) > NativeSaveContainer::max_file)
            throw std::runtime_error("Invalid native save size");
        std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
        input.seekg(0);
        if (!data.empty() && !input.read(reinterpret_cast<char*>(data.data()),
                static_cast<std::streamsize>(data.size())))
            throw std::runtime_error("Cannot read complete native save");
        return data;
    }

    static std::vector<NativeSaveSlotReport> inspect_bytes(std::span<const std::uint8_t> data) {
        const auto container = NativeSaveContainer::decode(data);
        validate_names(data);
        if (container.game != kExpectedGame || container.slot != kExpectedSlot
            || container.file != kExpectedFile)
            throw std::runtime_error("Unexpected save identity inside the PC container");
        const auto section0 = std::span<const std::uint8_t>(container.sections[0]);
        validate_section0(section0);
        std::vector<NativeSaveSlotReport> rows;
        rows.reserve(kSlotCount);
        for (unsigned index = 0; index < kSlotCount; ++index) {
            const std::size_t start = 16 + std::size_t(index) * kSlotSize;
            const auto state = slot_state(section0, index);
            NativeSaveSlotReport row;
            row.slot = index + 1;
            row.flags = state.flags;
            row.used = state.used;
            if (state.used) {
                row.baselinePercent = baseline_percent_at(section0, start);
                row.markersBefore = row.markersAfter = marker_count_at(section0, start);
                row.percentBefore = row.percentAfter = displayed_percent_at(section0, start);
            }
            rows.push_back(row);
        }
        return rows;
    }

    static std::vector<NativeSaveSlotReport> inspect_file(const std::filesystem::path& path) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec) || ec)
            throw SaveMissingError("Save file not found");
        return inspect_bytes(read_raw_file(path));
    }

    // Atomic, durable replacement; refuses to overwrite an unknown/damaged file.
    static void write_file(const std::filesystem::path& path, const NativeSaveUnlockOutcome& outcome) {
        NativeSaveContainer::decode(outcome.encoded).write(path, true);
    }
};

} // namespace kon

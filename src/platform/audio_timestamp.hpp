#pragma once
// Device timestamp gate shared by the audio backends (no platform headers, so
// it can be unit tested on the host).
//
// AAudio returns AAUDIO_ERROR_INVALID_STATE until the stream presents its first
// frame. That is expected warm-up: the device estimate (frames already
// submitted) is used, and nothing is counted or logged. Any other failure, or
// INVALID_STATE after a valid mark, is a real clock failure.
#include <cstdint>
namespace kon::platform {
inline constexpr std::int32_t kTimestampInvalidState = -899; // AAUDIO_ERROR_INVALID_STATE
struct TimestampGate {
    bool seen = false;               // a valid mark arrived at least once
    bool invalid_state_ignored = false;
    std::uint64_t failures = 0;      // real errors (warm-up excluded)
    bool accept(std::int32_t result, long long position) noexcept {
        if (result == 0 && position >= 0) { seen = true; return true; }
        if (result == kTimestampInvalidState && !seen) { invalid_state_ignored = true; return false; }
        ++failures;
        return false;
    }
};
} // namespace kon::platform

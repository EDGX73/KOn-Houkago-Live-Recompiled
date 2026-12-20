#pragma once
#include <array>
#include <cstdio>
#include <optional>
#include <string>
// Version tag shared by the updater, the release board and the decisions of
// the Windows launcher. Pure standard C++: no Windows headers.
namespace kon {
struct Version {
    int major = 0, minor = 0, patch = 0;
    static std::optional<Version> parse(std::string s) {
        if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(0, 1);
        Version v;
        if (std::sscanf(s.c_str(), "%d.%d.%d", &v.major, &v.minor, &v.patch) < 2) return std::nullopt;
        return v;
    }
    bool operator<(const Version& o) const {
        return std::array{major, minor, patch} < std::array{o.major, o.minor, o.patch};
    }
    bool operator==(const Version& o) const {
        return major == o.major && minor == o.minor && patch == o.patch;
    }
};
} // namespace kon

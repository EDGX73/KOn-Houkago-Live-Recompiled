#pragma once

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace kon::test {

// Each run owns a new directory, even when two processes start on the same tick.
// Declare this before file handles so they close before cleanup on Windows.
class TestDirectory {
public:
    explicit TestDirectory(const std::filesystem::path& parent = std::filesystem::temp_directory_path()) {
        std::filesystem::create_directories(parent);
        const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto prefix = "kon-test-" + std::to_string(tick) + "-";
        for (unsigned attempt = 0; attempt < 64; ++attempt) {
            path_ = parent / (prefix + std::to_string(attempt));
            if (std::filesystem::create_directory(path_)) return;
        }
        throw std::runtime_error("Cannot allocate a unique test directory");
    }

    TestDirectory(const TestDirectory&) = delete;
    TestDirectory& operator=(const TestDirectory&) = delete;

    ~TestDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
        if (error) std::cerr << "Cannot clean up " << path_ << ": " << error.message() << '\n';
    }

    const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

} // namespace kon::test

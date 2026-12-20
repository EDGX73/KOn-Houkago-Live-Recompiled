#pragma once
// Player-facing game log: analysis/partida.log next to the game content.
// One line per event, "[+SSSS.mmm] text", UTF-8, written straight to the OS
// (no fsync) so a sudden close leaves what happened up to that point. It is
// capped at 1 MiB: when it grows past that, the first ~200 lines and the most
// recent part are kept. Thread-safe, short mutex, never used per frame.
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#endif
#include "bug_report.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>
#ifdef __ANDROID__
#include <link.h>
#include <signal.h>
#include <ucontext.h>
#endif

namespace kon {
inline constexpr std::size_t kSessionLogMaxBytes = 1024 * 1024;
inline constexpr std::size_t kSessionLogKeepHeadLines = 200;
inline constexpr std::size_t kSessionLogMaxLineBytes = 400;

namespace session_signal_detail {
inline char* append_text(char* p, const char* text) {
    while (*text) *p++ = *text++;
    return p;
}
inline char* append_uint(char* p, std::uint64_t value, unsigned min_digits) {
    char digits[24];
    unsigned count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10u);
        value /= 10u;
    } while (value);
    while (count < min_digits) digits[count++] = '0';
    while (count) *p++ = digits[--count];
    return p;
}
inline char* append_hex(char* p, std::uint64_t value) {
    static constexpr char digits[] = "0123456789abcdef";
    char reverse[16];
    unsigned count = 0;
    do {
        reverse[count++] = digits[value & 15u];
        value >>= 4u;
    } while (value);
    while (count) *p++ = reverse[--count];
    return p;
}

#ifdef _WIN32
inline std::atomic<void*> g_signal_handle{nullptr};
inline std::atomic<std::uint64_t> g_origin_ms{0};
inline std::atomic<bool> g_filter_attempted{false};
inline LPTOP_LEVEL_EXCEPTION_FILTER g_previous_filter = nullptr;

inline LONG WINAPI windows_unhandled_filter(EXCEPTION_POINTERS* info) {
    const auto raw = g_signal_handle.load(std::memory_order_relaxed);
    if (raw && info && info->ExceptionRecord) {
        const auto now = GetTickCount64();
        const auto origin = g_origin_ms.load(std::memory_order_relaxed);
        const auto elapsed = now >= origin ? now - origin : 0ull;
        const auto code = static_cast<std::uint64_t>(info->ExceptionRecord->ExceptionCode);
        const auto address = reinterpret_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionAddress);
        char buffer[256];
        char* p = buffer;
        p = append_text(p, "[+");
        p = append_uint(p, elapsed / 1000u, 4);
        p = append_text(p, ".");
        p = append_uint(p, elapsed % 1000u, 3);
        p = append_text(p, "] signal=exception code=0x");
        p = append_hex(p, code);
        p = append_text(p, " address=0x");
        p = append_hex(p, address);
        // Relative to its module: the load address changes on every run.
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(address), &module);
        p = append_text(p, !module ? " pc=unknown+0x" : module == GetModuleHandleW(nullptr) ? " pc=game+0x" : " pc=library+0x");
        p = append_hex(p, address - reinterpret_cast<std::uintptr_t>(module));
        *p++ = '\n';
        DWORD written = 0;
        WriteFile(static_cast<HANDLE>(raw), buffer, DWORD(p - buffer), &written, nullptr);
    }
    return g_previous_filter ? g_previous_filter(info) : EXCEPTION_CONTINUE_SEARCH;
}
// The C runtime already installs a filter of its own at startup: run it after ours.
inline void install_windows_crash_handler() {
    if (g_filter_attempted.exchange(true, std::memory_order_acq_rel)) return;
    g_previous_filter = SetUnhandledExceptionFilter(&windows_unhandled_filter);
}
#endif

#ifdef __ANDROID__
struct ModuleRange {
    std::uintptr_t base = 0, end = 0;
    char name[24]{};
};
inline ModuleRange g_modules[4];
inline std::atomic<unsigned> g_module_count{0};
inline std::atomic<int> g_signal_fd{-1};
inline timespec g_origin{};
inline volatile sig_atomic_t g_in_handler = 0;
inline struct sigaction g_previous[5]{};
inline std::atomic<bool> g_installed{false};

inline bool ends_with(const char* text, const char* suffix) {
    const std::size_t a = std::strlen(text), b = std::strlen(suffix);
    return a >= b && std::memcmp(text + a - b, suffix, b) == 0;
}
inline int collect_modules(dl_phdr_info* info, std::size_t, void* data) {
    if (!info || !info->dlpi_name) return 0;
    const char* short_name = nullptr;
    if (ends_with(info->dlpi_name, "libkon_runtime.so")) short_name = "libkon_runtime.so";
    else if (ends_with(info->dlpi_name, "libkon_game.so")) short_name = "libkon_game.so";
    else return 0;
    std::uintptr_t base = ~std::uintptr_t{0}, end = 0;
    for (unsigned i = 0; i < info->dlpi_phnum; ++i) {
        const auto& ph = info->dlpi_phdr[i];
        if (ph.p_type != PT_LOAD) continue;
        const auto b = static_cast<std::uintptr_t>(info->dlpi_addr + ph.p_vaddr);
        const auto e = b + static_cast<std::uintptr_t>(ph.p_memsz);
        base = std::min(base, b);
        end = std::max(end, e);
    }
    if (base == ~std::uintptr_t{0} || end <= base) return 0;
    auto* list = static_cast<ModuleRange*>(data);
    unsigned count = g_module_count.load(std::memory_order_relaxed);
    if (count >= 4) return 0;
    list[count].base = base;
    list[count].end = end;
    std::snprintf(list[count].name, sizeof list[count].name, "%s", short_name);
    g_module_count.store(count + 1, std::memory_order_relaxed);
    return 0;
}
inline void refresh_modules() {
    ModuleRange found[4];
    // collect into a local list: reset count, then copy out
    const unsigned previous = g_module_count.exchange(0, std::memory_order_acq_rel);
    (void)previous;
    dl_iterate_phdr(&collect_modules, found);
    unsigned count = g_module_count.load(std::memory_order_relaxed);
    if (count > 4) count = 4;
    for (unsigned i = 0; i < count; ++i) g_modules[i] = found[i];
    g_module_count.store(count, std::memory_order_release);
}
inline std::uintptr_t context_pc(const void* context) {
    if (!context) return 0;
    const auto* uc = static_cast<const ucontext_t*>(context);
#if defined(__aarch64__)
    return static_cast<std::uintptr_t>(uc->uc_mcontext.pc);
#elif defined(__arm__)
    return static_cast<std::uintptr_t>(uc->uc_mcontext.arm_pc);
#elif defined(__x86_64__)
    return static_cast<std::uintptr_t>(uc->uc_mcontext.gregs[REG_RIP]);
#elif defined(__i386__)
    return static_cast<std::uintptr_t>(uc->uc_mcontext.gregs[REG_EIP]);
#else
    (void)uc;
    return 0;
#endif
}
inline std::uintptr_t context_return(const void* context) {
#if defined(__aarch64__)
    return context ? static_cast<std::uintptr_t>(static_cast<const ucontext_t*>(context)->uc_mcontext.regs[30]) : 0;
#else
    (void)context;
    return 0;
#endif
}
inline char* append_code(char* p, const char* label, std::uintptr_t address) {
    const unsigned count = g_module_count.load(std::memory_order_acquire);
    p = append_text(p, label);
    for (unsigned i = 0; i < count && i < 4; ++i) {
        if (address < g_modules[i].base || address >= g_modules[i].end) continue;
        p = append_text(p, g_modules[i].name);
        p = append_text(p, "+0x");
        return append_hex(p, address - g_modules[i].base);
    }
    return append_text(p, "system");
}
inline int signal_index(int signal) {
    switch (signal) {
    case SIGSEGV: return 0;
    case SIGABRT: return 1;
    case SIGBUS: return 2;
    case SIGILL: return 3;
    case SIGFPE: return 4;
    default: return -1;
    }
}
inline const char* signal_name(int signal) {
    switch (signal) {
    case SIGSEGV: return "SIGSEGV";
    case SIGABRT: return "SIGABRT";
    case SIGBUS: return "SIGBUS";
    case SIGILL: return "SIGILL";
    case SIGFPE: return "SIGFPE";
    default: return "SIG";
    }
}
inline void raw_write(int fd, const char* data, std::size_t size) {
    while (size) {
        const auto written = ::write(fd, data, size);
        if (written > 0) { data += written; size -= std::size_t(written); continue; }
        if (written < 0 && errno == EINTR) continue;
        break;
    }
}
inline void chain_previous(int index, int signal, siginfo_t* info, void* context) {
    if (index < 0 || index >= 5) return;
    const auto& previous = g_previous[index];
    if (previous.sa_flags & SA_SIGINFO) {
        if (previous.sa_sigaction) { previous.sa_sigaction(signal, info, context); return; }
    } else if (previous.sa_handler && previous.sa_handler != SIG_IGN && previous.sa_handler != SIG_DFL) {
        previous.sa_handler(signal);
        return;
    }
    if (!(previous.sa_flags & SA_SIGINFO) && previous.sa_handler == SIG_IGN) return;
    struct sigaction fallback {};
    fallback.sa_handler = SIG_DFL;
    sigemptyset(&fallback.sa_mask);
    sigaction(signal, &fallback, nullptr);
    raise(signal);
}
inline void android_signal_handler(int signal, siginfo_t* info, void* context) {
    const int index = signal_index(signal);
    if (g_in_handler) { chain_previous(index, signal, info, context); return; }
    g_in_handler = 1;
    // ART handles its own faults before this handler is called, so whatever
    // arrives is a real failure. abort() and memcpy() fail inside a system
    // library: the return address then points to our code.
    const int fd = g_signal_fd.load(std::memory_order_relaxed);
    if (fd >= 0) {
        timespec now {};
        clock_gettime(CLOCK_MONOTONIC, &now);
        std::int64_t elapsed_ms = 0;
        if (now.tv_sec >= g_origin.tv_sec) {
            elapsed_ms = (now.tv_sec - g_origin.tv_sec) * 1000ll
                + (now.tv_nsec - g_origin.tv_nsec) / 1000000ll;
            if (elapsed_ms < 0) elapsed_ms = 0;
        }
        const auto address = (signal == SIGABRT || !info) ? std::uintptr_t{0}
            : reinterpret_cast<std::uintptr_t>(info->si_addr);
        char buffer[256];
        char* p = buffer;
        p = append_text(p, "[+");
        p = append_uint(p, std::uint64_t(elapsed_ms / 1000), 4);
        p = append_text(p, ".");
        p = append_uint(p, std::uint64_t(elapsed_ms % 1000), 3);
        p = append_text(p, "] signal=");
        p = append_uint(p, static_cast<std::uint64_t>(signal), 1);
        p = append_text(p, " name=");
        p = append_text(p, signal_name(signal));
        p = append_text(p, " address=0x");
        p = append_hex(p, address);
        p = append_code(p, " pc=", context_pc(context));
        p = append_code(p, " from=", context_return(context));
        *p++ = '\n';
        raw_write(fd, buffer, std::size_t(p - buffer));
    }
    g_in_handler = 0;
    chain_previous(index, signal, info, context);
}
inline void install_android_crash_handler() {
    if (g_installed.exchange(true, std::memory_order_acq_rel)) return;
    const int signals[5] = {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE};
    for (int i = 0; i < 5; ++i) {
        struct sigaction action {};
        action.sa_sigaction = &android_signal_handler;
        sigemptyset(&action.sa_mask);
        action.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigaction(signals[i], &action, &g_previous[i]);
    }
}
#endif
} // namespace session_signal_detail

class SessionLog {
public:
    explicit SessionLog(bool publish_signal = false) : publish_signal_(publish_signal) {}
    ~SessionLog() { stop(); }
    SessionLog(const SessionLog&) = delete;
    SessionLog& operator=(const SessionLog&) = delete;

    // Renames the previous log to partida_anterior.log (when rotate), creates
    // analysis/partida.log and starts counting time from zero.
    bool start(const std::filesystem::path& root, bool rotate = true) {
        std::lock_guard lock(mutex_);
        close_handle_locked();
        active_.store(false, std::memory_order_relaxed);
        root_ = root;
        const auto directory = root_ / "analysis";
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        path_ = directory / "partida.log";
        previous_path_ = directory / "partida_anterior.log";
        if (rotate && std::filesystem::is_regular_file(path_, error)) {
            std::error_code ignored;
            std::filesystem::remove(previous_path_, ignored);
            std::filesystem::rename(path_, previous_path_, ignored);
        }
        names_.clear();
        const auto add_name = [this](std::string name) {
            if (name.size() < 3) return;
            if (std::find(names_.begin(), names_.end(), name) != names_.end()) return;
            names_.push_back(std::move(name));
        };
        add_name(root_.string());
        add_name(path_.string());
        add_name(previous_path_.string());
        for (const char* key : {"USERPROFILE", "USERNAME", "COMPUTERNAME", "USERDOMAIN", "HOME", "USER", "LOGNAME"}) {
            if (const char* value = std::getenv(key)) add_name(value);
        }
        if (!open_handle_locked(true)) return false;
        size_ = 0;
        origin_ = std::chrono::steady_clock::now();
        once_keys_.clear();
        active_.store(true, std::memory_order_release);
        if (publish_signal_) {
#ifdef _WIN32
            session_signal_detail::g_origin_ms.store(GetTickCount64(), std::memory_order_relaxed);
            session_signal_detail::install_windows_crash_handler();
#elif defined(__ANDROID__)
            clock_gettime(CLOCK_MONOTONIC, &session_signal_detail::g_origin);
            session_signal_detail::refresh_modules();
            session_signal_detail::install_android_crash_handler();
#endif
        }
        return true;
    }

    // Ends the log with an explicit end line so a log without it means an
    // abrupt close.
    void finish(const std::string& reason) {
        if (!active_.load(std::memory_order_acquire)) return;
        std::lock_guard lock(mutex_);
        if (!active_.load(std::memory_order_relaxed)) return;
        std::string token;
        for (const char c : reason) {
            const auto value = static_cast<unsigned char>(c);
            token += (std::isalnum(value) || c == '-' || c == '_' || c == '.') ? c : '_';
        }
        if (token.empty()) token = "stopped";
        if (size_ + 96 > kSessionLogMaxBytes) compact_locked();
        append_line_locked("end reason=" + token);
        active_.store(false, std::memory_order_release);
        close_handle_locked();
    }

    void stop() {
        std::lock_guard lock(mutex_);
        active_.store(false, std::memory_order_release);
        close_handle_locked();
    }

    void write(const std::string& message) {
        if (!active_.load(std::memory_order_relaxed)) return;
        std::lock_guard lock(mutex_);
        if (!active_.load(std::memory_order_relaxed)) return;
        write_locked(message, true);
    }

    // Logs once per key (unimplemented imports, repeated warnings).
    void once(const std::string& key, const std::string& message) {
        if (!active_.load(std::memory_order_relaxed)) return;
        std::lock_guard lock(mutex_);
        if (!active_.load(std::memory_order_relaxed)) return;
        if (!once_keys_.insert(key).second) return;
        write_locked(message, true);
    }

    bool active() const { return active_.load(std::memory_order_acquire); }
    const std::filesystem::path& path() const { return path_; }
    const std::filesystem::path& previous_path() const { return previous_path_; }

private:
    bool publish_signal_ = false;
    std::atomic<bool> active_{false};
    mutable std::mutex mutex_;
    std::filesystem::path root_, path_, previous_path_;
    std::vector<std::string> names_;
    std::unordered_set<std::string> once_keys_;
    std::chrono::steady_clock::time_point origin_{};
    std::uint64_t size_ = 0;
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif

    bool open_handle_locked(bool truncate) {
#ifdef _WIN32
        const auto disposition = truncate ? CREATE_ALWAYS : OPEN_ALWAYS;
        handle_ = CreateFileW(path_.c_str(), FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            disposition, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) return false;
#else
        int flags = O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC;
        if (truncate) flags |= O_TRUNC;
        fd_ = ::open(path_.c_str(), flags, 0644);
        if (fd_ < 0) return false;
#endif
        publish_handle_locked();
        return true;
    }

    void publish_handle_locked() {
        if (!publish_signal_) return;
#ifdef _WIN32
        session_signal_detail::g_signal_handle.store(handle_ == INVALID_HANDLE_VALUE ? nullptr : static_cast<void*>(handle_), std::memory_order_relaxed);
#elif defined(__ANDROID__)
        session_signal_detail::g_signal_fd.store(fd_, std::memory_order_relaxed);
#endif
    }

    void close_handle_locked() {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) {
            if (publish_signal_) session_signal_detail::g_signal_handle.store(nullptr, std::memory_order_relaxed);
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
#else
        if (fd_ >= 0) {
#ifdef __ANDROID__
            if (publish_signal_) session_signal_detail::g_signal_fd.store(-1, std::memory_order_relaxed);
#endif
            ::close(fd_);
            fd_ = -1;
        }
#endif
    }

    void write_bytes_locked(const char* data, std::size_t size) {
        if (!size) return;
#ifdef _WIN32
        while (size) {
            DWORD written = 0;
            if (!WriteFile(handle_, data, DWORD(std::min<std::size_t>(size, 0x7fffffffu)), &written, nullptr) || !written) break;
            data += written;
            size -= written;
        }
#else
        while (size) {
            const auto written = ::write(fd_, data, size);
            if (written > 0) { data += written; size -= std::size_t(written); continue; }
            if (written < 0 && errno == EINTR) continue;
            break;
        }
#endif
    }

    std::string timestamp_prefix_locked() const {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - origin_).count();
        const auto value = elapsed > 0 ? static_cast<std::uint64_t>(elapsed) : 0ull;
        char buffer[32];
        std::snprintf(buffer, sizeof buffer, "[+%04llu.%03llu] ",
            static_cast<unsigned long long>(value / 1000u),
            static_cast<unsigned long long>(value % 1000u));
        return buffer;
    }

    void append_line_locked(const std::string& message) {
        const auto line = timestamp_prefix_locked() + message + '\n';
        write_bytes_locked(line.data(), line.size());
        size_ += line.size();
    }

    std::string sanitize_locked(const std::string& message) const {
        std::string clean;
        clean.reserve(message.size());
        for (const char c : message) {
            const auto value = static_cast<unsigned char>(c);
            clean += (value < 0x20u || value == 0x7fu) ? ' ' : c;
        }
        clean = clean_report(clean, names_);
        return utf8_prefix(clean, kSessionLogMaxLineBytes);
    }

    void write_locked(const std::string& message, bool sanitize) {
        std::string text = sanitize ? sanitize_locked(message) : message;
        if (text.empty()) return;
        append_line_locked(text);
        if (size_ > kSessionLogMaxBytes) compact_locked();
    }

    void compact_locked() {
        close_handle_locked();
        std::string data;
        {
            std::ifstream input(path_, std::ios::binary);
            if (!input) { open_handle_locked(false); return; }
            data.assign((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        }
        std::size_t head_end = data.size();
        std::size_t lines = 0;
        for (std::size_t i = 0; i < data.size(); ++i) {
            if (data[i] == '\n' && ++lines >= kSessionLogKeepHeadLines) { head_end = i + 1; break; }
        }
        const std::string head = data.substr(0, head_end);
        const std::string rest = head_end < data.size() ? data.substr(head_end) : std::string{};
        const std::size_t tail_target = std::min<std::size_t>(
            kSessionLogMaxBytes * 3 / 4,
            kSessionLogMaxBytes > head.size() + 4096 ? kSessionLogMaxBytes - head.size() - 4096 : 0);
        std::string tail;
        if (rest.size() > tail_target && tail_target) {
            std::size_t start = rest.size() - tail_target;
            const auto newline = rest.find('\n', start);
            start = newline != std::string::npos ? newline + 1 : rest.size();
            tail = rest.substr(start);
        } else if (tail_target) {
            tail = rest;
        }
        const std::string kept = head + tail;
        const auto temporary = path_.string() + ".tmp";
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            output.write(kept.data(), std::streamsize(kept.size()));
        }
        std::error_code error;
        std::filesystem::rename(temporary, path_, error);
        if (error) {
            std::error_code ignored;
            std::filesystem::remove(path_, ignored);
            std::filesystem::rename(temporary, path_, error);
        }
        if (error) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            open_handle_locked(false);
            return;
        }
        if (!open_handle_locked(false)) return;
        std::error_code size_error;
        const auto actual = std::filesystem::file_size(path_, size_error);
        size_ = size_error ? kept.size() : static_cast<std::uint64_t>(actual);
        append_line_locked("log compacted kept_head_lines=" + std::to_string(kSessionLogKeepHeadLines)
            + " recent_bytes=" + std::to_string(tail.size()));
    }
};

// Process-wide player log, used by the game, the presenter and the Android glue.
inline SessionLog& session_log() {
    static SessionLog instance(true);
    return instance;
}
} // namespace kon

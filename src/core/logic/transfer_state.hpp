#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace nox::logic {

// What the PC is copying right now. Files that follow each other closely are one batch: it has one window, one count
// and one speed. Times are in nanoseconds and never 0.
struct TransferState {
    static constexpr uint64_t BATCH_GAP_NS = 1'500'000'000ULL;
    static constexpr uint64_t SPEED_SAMPLE_NS = 1'000'000'000ULL;

    std::string path{};
    bool to_switch{true};
    bool open{false};
    bool cancelled{false};
    int64_t offset{0};
    int64_t size{0}; // 0 while unknown
    uint64_t files{0};
    int64_t bytes{0};
    int64_t speed{0};
    uint64_t began_ns{0};
    uint64_t last_ns{0};

    bool InBatch(uint64_t now) const {
        return began_ns && (open || now - last_ns < BATCH_GAP_NS);
    }

    void Begin(std::string_view file, bool to, int64_t file_size, uint64_t now) {
        if (!InBatch(now)) {
            *this = {};
            began_ns = now;
            m_sample_ns = now;
        }
        path = file;
        to_switch = to;
        open = true;
        offset = 0;
        size = std::max<int64_t>(0, file_size);
        last_ns = now;
    }

    // Only grows: a broken copy is cut to what has arrived, and must not look complete.
    void SetSize(int64_t file_size) { size = std::max(size, file_size); }

    void Progress(int64_t off, int64_t length, uint64_t now) {
        offset = std::max(offset, off + length);
        bytes += length;
        last_ns = now;
        if (const uint64_t passed = now - m_sample_ns; passed >= SPEED_SAMPLE_NS) {
            speed = static_cast<int64_t>(static_cast<double>(bytes - m_sample_bytes) * 1e9 / static_cast<double>(passed));
            m_sample_bytes = bytes;
            m_sample_ns = now;
        }
    }

    // Returns whether the whole file has passed.
    bool End(uint64_t now) {
        open = false;
        last_ns = now;
        const bool whole = offset >= size;
        files += whole;
        return whole;
    }

private:
    uint64_t m_sample_ns{0};
    int64_t m_sample_bytes{0};
};

inline std::string_view FileName(std::string_view path) {
    const auto slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

inline std::string_view ParentFolder(std::string_view path) {
    const auto slash = path.rfind('/');
    return slash == std::string_view::npos || slash == 0 ? std::string_view{"/"} : path.substr(0, slash);
}

} // namespace nox::logic

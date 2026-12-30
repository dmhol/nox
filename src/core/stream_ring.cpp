#include "core/stream_ring.hpp"
#include "log.hpp"

#include <algorithm>
#include <cstring>

namespace nox {
namespace {

constexpr size_t RING_CAP_FULL_RAM = 16ULL * 1024ULL * 1024ULL;
constexpr size_t RING_CAP_APPLET   = 4ULL * 1024ULL * 1024ULL;
constexpr u64 WAIT_TIMEOUT_NS      = 100'000'000ULL; // 100ms

} // namespace

StreamRing::StreamRing(const fs::FsPath& path, std::stop_token token, bool is_application)
: m_path{path}
, m_token{token}
, m_capacity{is_application ? RING_CAP_FULL_RAM : RING_CAP_APPLET} {
    m_buffer.resize(m_capacity);
    mutexInit(&m_mutex);
    condvarInit(&m_can_read);
    condvarInit(&m_can_write);
}

void StreamRing::Wait(CondVar* cv) {
    condvarWaitTimeout(cv, &m_mutex, WAIT_TIMEOUT_NS);
}

Result StreamRing::ReadChunk(void* _buf, s64 size, u64* bytes_read) {
    auto* buf = static_cast<u8*>(_buf);
    *bytes_read = 0;

    while (!m_token.stop_requested()) {
        SCOPED_MUTEX(&m_mutex);
        if (!m_size) {
            if (!m_active) {
                break;
            }
            Wait(&m_can_read);
            continue;
        }

        const size_t rsize = std::min<size_t>(static_cast<size_t>(size), m_size);
        const size_t first = std::min<size_t>(rsize, m_capacity - m_read_pos);
        std::memcpy(buf, m_buffer.data() + m_read_pos, first);
        if (rsize > first) {
            std::memcpy(buf + first, m_buffer.data(), rsize - first);
        }

        m_read_pos = (m_read_pos + rsize) % m_capacity;
        m_size -= rsize;
        condvarWakeAll(&m_can_write);

        size -= static_cast<s64>(rsize);
        buf += rsize;
        *bytes_read += rsize;
        if (!size) {
            R_SUCCEED();
        }
    }

    if (*bytes_read) {
        R_SUCCEED();
    }
    R_THROW(Result_TransferCancelled);
}

bool StreamRing::Push(const void* _buf, s64 size) {
    const auto* buf = static_cast<const u8*>(_buf);
    if (!size) {
        return true;
    }

    while (!m_token.stop_requested()) {
        SCOPED_MUTEX(&m_mutex);
        if (m_install_done) {
            return true;
        }
        if (!m_active) {
            return false;
        }
        if (m_size >= m_capacity) {
            Wait(&m_can_write);
            continue;
        }

        const size_t wsize = std::min<size_t>(static_cast<size_t>(size), m_capacity - m_size);
        const size_t first = std::min<size_t>(wsize, m_capacity - m_write_pos);
        std::memcpy(m_buffer.data() + m_write_pos, buf, first);
        if (wsize > first) {
            std::memcpy(m_buffer.data(), buf + first, wsize - first);
        }

        m_write_pos = (m_write_pos + wsize) % m_capacity;
        m_size += wsize;
        condvarWakeAll(&m_can_read);

        size -= static_cast<s64>(wsize);
        buf += wsize;
        if (!size) {
            return true;
        }
    }
    return false;
}

void StreamRing::FinishInput() {
    SCOPED_MUTEX(&m_mutex);
    m_active = false;
    condvarWakeAll(&m_can_read);
    condvarWakeAll(&m_can_write);
}

void StreamRing::SetInstallFinished() {
    SCOPED_MUTEX(&m_mutex);
    m_install_done = true;
    m_size = 0;
    m_read_pos = 0;
    m_write_pos = 0;
    condvarWakeAll(&m_can_write);
}

} // namespace nox

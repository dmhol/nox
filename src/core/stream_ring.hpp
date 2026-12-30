#pragma once

#include "yati/source/stream.hpp"
#include "defines.hpp"
#include "fs.hpp"
#include <stop_token>
#include <vector>
#include <switch.h>

namespace nox {

// Thread-safe circular ring buffer bridging incoming MTP / FTP writes
// directly into YATI's streaming NSP/NSZ/XCI/XCZ installer.
struct StreamRing final : sphaira::yati::source::Stream {
    StreamRing(const fs::FsPath& path, std::stop_token token, bool is_application);

    Result ReadChunk(void* buf, s64 size, u64* bytes_read) override;
    bool Push(const void* buf, s64 size);
    void FinishInput();
    void SetInstallFinished();

    const fs::FsPath& Path() const { return m_path; }

private:
    void Wait(CondVar* cv);

    fs::FsPath m_path{};
    std::stop_token m_token{};
    Mutex m_mutex{};
    CondVar m_can_read{};
    CondVar m_can_write{};
    std::vector<u8> m_buffer{};
    size_t m_capacity{};
    size_t m_read_pos{};
    size_t m_write_pos{};
    size_t m_size{};
    bool m_active{true};
    bool m_install_done{false};
};

} // namespace nox

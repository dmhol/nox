#pragma once

#include "core/services.hpp"
#include "core/stream_ring.hpp"

#include <memory>
#include <stop_token>
#include <string>
#include <switch.h>

namespace nox {

// Thread-safe coordinator for streaming game installations (NSP/NSZ/XCI/XCZ)
// fed from background network/USB workers (MTP / FTP) into YATI + ProgressBox.
class StreamInstallSession {
public:
    StreamInstallSession();

    // Starts a streaming install; blocks if a previous install is still winding down.
    bool Begin(Services& svc, const std::string& action_title, const char* filename, bool to_sd);

    // Pushes incoming bytes from the background transfer thread into the ring buffer.
    bool Write(const void* buf, size_t size);

    // Signals EOF and waits until YATI finishes installing; returns YATI Result.
    Result Finish();

    // Immediately aborts any in-flight install (called during server shutdown).
    void Cancel();

    std::string LastFile() const;

private:
    mutable Mutex m_mutex{};
    CondVar m_done_cv{};
    std::shared_ptr<StreamRing> m_stream{};
    std::stop_source m_stop{};
    bool m_busy{false};
    bool m_cancelled{false};
    Result m_last_rc{0};
    std::string m_last_file{};
};

} // namespace nox

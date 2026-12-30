#include "core/stream_installer.hpp"
#include "core/i18n.hpp"
#include "yati/yati.hpp"

#include <cstdio>

namespace nox {
namespace {

constexpr u64 WAIT_SLICE_NS = 100'000'000ULL;

} // namespace

StreamInstallSession::StreamInstallSession() {
    mutexInit(&m_mutex);
    condvarInit(&m_done_cv);
}

bool StreamInstallSession::Begin(Services& svc, const std::string& action_title, const char* filename, bool to_sd) {
    if (!filename || !filename[0]) {
        return false;
    }

    std::shared_ptr<StreamRing> stream;
    {
        SCOPED_MUTEX(&m_mutex);
        m_cancelled = false;
        while (m_busy && !m_cancelled) {
            condvarWaitTimeout(&m_done_cv, &m_mutex, WAIT_SLICE_NS);
        }
        if (m_cancelled) {
            return false;
        }

        m_stop = std::stop_source{};
        m_stream = std::make_shared<StreamRing>(fs::FsPath{filename}, m_stop.get_token(), svc.is_application);
        m_busy = true;
        m_last_rc = 0;
        m_last_file = filename;
        stream = m_stream;
    }

    const std::string display_name = filename;
    svc.PostUi([this, &svc, stream, action_title, display_name, to_sd]() {
        if (!svc.run_progress) {
            SCOPED_MUTEX(&m_mutex);
            m_last_rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
            m_busy = false;
            m_stream.reset();
            stream->SetInstallFinished();
            condvarWakeAll(&m_done_cv);
            return;
        }

        auto pbox = std::make_unique<sphaira::ui::ProgressBox>(
            0,
            action_title,
            display_name,
            [this, stream, display_name, to_sd](sphaira::ui::ProgressBox* p) -> Result {
                sphaira::yati::ConfigOverride ov{};
                ov.sd_card_install = to_sd;
                const Result rc = sphaira::yati::InstallFromSource(p, stream.get(), fs::FsPath{display_name}, ov);
                stream->SetInstallFinished();
                if (R_FAILED(rc)) {
                    m_stop.request_stop();
                }
                return rc;
            },
            [this, &svc](Result rc) {
                {
                    SCOPED_MUTEX(&m_mutex);
                    m_last_rc = rc;
                    m_busy = false;
                    m_stream.reset();
                    condvarWakeAll(&m_done_cv);
                }
                if (svc.refresh_space) {
                    svc.refresh_space();
                }
                if (R_SUCCEEDED(rc)) {
                    if (svc.toast) svc.toast(i18n::Get("Installed successfully!"));
                } else if (rc != Result_TransferCancelled) {
                    char buf[160];
                    std::snprintf(buf, sizeof(buf), "%s (0x%08X)", i18n::Get("Installation failed").c_str(), rc);
                    if (svc.toast) svc.toast(buf);
                }
            }
        );
        svc.run_progress(std::move(pbox));
    });

    return true;
}

bool StreamInstallSession::Write(const void* buf, size_t size) {
    std::shared_ptr<StreamRing> stream;
    {
        SCOPED_MUTEX(&m_mutex);
        stream = m_stream;
    }
    if (!stream) {
        return false;
    }
    return stream->Push(buf, static_cast<s64>(size));
}

Result StreamInstallSession::Finish() {
    std::shared_ptr<StreamRing> stream;
    {
        SCOPED_MUTEX(&m_mutex);
        stream = m_stream;
    }
    if (stream) {
        stream->FinishInput();
    }

    SCOPED_MUTEX(&m_mutex);
    while (m_busy && !m_cancelled) {
        condvarWaitTimeout(&m_done_cv, &m_mutex, WAIT_SLICE_NS);
    }
    return m_last_rc;
}

void StreamInstallSession::Cancel() {
    SCOPED_MUTEX(&m_mutex);
    m_cancelled = true;
    m_stop.request_stop();
    if (m_stream) {
        m_stream->FinishInput();
    }
    condvarWakeAll(&m_done_cv);
}

std::string StreamInstallSession::LastFile() const {
    SCOPED_MUTEX(&m_mutex);
    return m_last_file;
}

} // namespace nox

#include "core/progress.hpp"
#include "threaded_file_transfer.hpp"
#include "log.hpp"

#include <algorithm>
#include <cstdio>

namespace sphaira::ui {
namespace {

void ProgressThreadEntry(void* arg) {
    auto* data = static_cast<ProgressBox::ThreadData*>(arg);
    if (data && data->callback) {
        data->result = data->callback(data->pbox);
    }
    if (data && data->pbox) {
        data->pbox->RequestExit();
    }
}

} // namespace

ProgressBox::ProgressBox(
    int /*image*/,
    const std::string& action,
    const std::string& title,
    const ProgressBoxCallback& callback,
    const ProgressBoxDoneCallback& done
)
: m_done{done}
, m_action{action}
, m_title{title} {
    ueventCreate(&m_uevent, false);
    mutexInit(&m_mutex);

    m_thread_data.pbox = this;
    m_thread_data.callback = callback;
    m_thread_data.result = 0;

    if (callback) {
        if (R_SUCCEEDED(utils::CreateThread(&m_thread, ProgressThreadEntry, &m_thread_data, 1024 * 128))) {
            if (R_SUCCEEDED(threadStart(&m_thread))) {
                m_thread_created = true;
            } else {
                threadClose(&m_thread);
                m_thread_data.result = MAKERESULT(Module_Libnx, LibnxError_ShouldNotHappen);
                m_finished = true;
            }
        } else {
            m_thread_data.result = MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
            m_finished = true;
        }
    } else {
        m_finished = true;
    }
}

ProgressBox::~ProgressBox() {
    RequestExit();
    if (m_thread_created) {
        threadWaitForExit(&m_thread);
        threadClose(&m_thread);
        m_thread_created = false;
    }
}

auto ProgressBox::SetActionName(const std::string& action) -> ProgressBox& {
    SCOPED_MUTEX(&m_mutex);
    m_action = action;
    return *this;
}

auto ProgressBox::SetTitle(const std::string& title) -> ProgressBox& {
    SCOPED_MUTEX(&m_mutex);
    m_title = title;
    return *this;
}

auto ProgressBox::NewTransfer(const std::string& transfer) -> ProgressBox& {
    SCOPED_MUTEX(&m_mutex);
    m_transfer = transfer;
    m_offset = 0;
    m_size = 0;
    m_last_offset = 0;
    m_speed = 0;
    m_last_tick = armGetSystemTick();
    return *this;
}

auto ProgressBox::ResetTranfser() -> ProgressBox& {
    SCOPED_MUTEX(&m_mutex);
    m_offset = 0;
    m_last_offset = 0;
    m_speed = 0;
    m_last_tick = armGetSystemTick();
    return *this;
}

auto ProgressBox::UpdateTransfer(s64 offset, s64 size) -> ProgressBox& {
    SCOPED_MUTEX(&m_mutex);
    m_offset = offset;
    m_size = size;
    const u64 now = armGetSystemTick();
    const double secs = static_cast<double>(armTicksToNs(now - m_last_tick)) / 1e9;
    if (secs >= 0.5) {
        const s64 diff = m_offset - m_last_offset;
        if (diff >= 0) {
            m_speed = static_cast<s64>(static_cast<double>(diff) / secs);
        }
        m_last_offset = m_offset;
        m_last_tick = now;
    }
    return *this;
}

auto ProgressBox::SetFile(const std::string& title, const std::string& name, s64 offset, s64 size, s64 speed, const std::string& overall) -> ProgressBox& {
    SCOPED_MUTEX(&m_mutex);
    m_title = title;
    m_transfer = name;
    m_offset = offset;
    m_size = size;
    m_speed = speed;
    m_overall = overall;
    return *this;
}

auto ProgressBox::SetImage(int /*image*/) -> ProgressBox& {
    return *this;
}

auto ProgressBox::SetImageData(std::vector<u8>& /*data*/) -> ProgressBox& {
    return *this;
}

auto ProgressBox::SetImageDataConst(std::span<const u8> /*data*/) -> ProgressBox& {
    return *this;
}

auto ProgressBox::GetSnapshot() -> Snapshot {
    // Check if worker thread finished without blocking
    if (m_thread_created && !m_finished.load()) {
        if (R_SUCCEEDED(waitSingleHandle(m_thread.handle, 0))) {
            m_finished.store(true);
        }
    }

    SCOPED_MUTEX(&m_mutex);
    Snapshot snap;
    snap.action = m_action;
    snap.title = m_title;
    snap.transfer = m_transfer;
    snap.overall = m_overall;
    snap.offset = m_offset;
    snap.size = m_size;
    snap.speed = m_speed;
    snap.finished = m_finished.load();
    snap.result = m_thread_data.result;
    return snap;
}

auto ProgressBox::FormatEta(s64 left_bytes, s64 speed) -> std::string {
    if (left_bytes <= 0 || speed <= 0) {
        return "--:--";
    }
    const s64 secs = left_bytes / speed;
    const s64 mins = secs / 60;
    const s64 rem = secs % 60;
    char buf[32];
    if (mins >= 60) {
        std::snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld",
            (long long)(mins / 60), (long long)(mins % 60), (long long)rem);
    } else {
        std::snprintf(buf, sizeof(buf), "%02lld:%02lld", (long long)mins, (long long)rem);
    }
    return buf;
}

void ProgressBox::RequestExit() {
    ueventSignal(&m_uevent);
    SCOPED_MUTEX(&m_mutex);
    for (auto* ev : m_cancel_events) {
        if (ev) {
            ueventSignal(ev);
        }
    }
}

auto ProgressBox::ShouldExit() -> bool {
    return R_SUCCEEDED(waitSingle(waiterForUEvent(&m_uevent), 0));
}

auto ProgressBox::ShouldExitResult() -> Result {
    if (ShouldExit()) {
        R_THROW(Result_TransferCancelled);
    }
    R_SUCCEED();
}

void ProgressBox::FinishOnUiThread() {
    if (m_done_called || !m_finished.load()) {
        return;
    }
    m_done_called = true;
    if (m_thread_created) {
        threadWaitForExit(&m_thread);
        threadClose(&m_thread);
        m_thread_created = false;
    }
    if (m_done) {
        auto cb = std::move(m_done);
        cb(m_thread_data.result);
    }
}

void ProgressBox::AddCancelEvent(UEvent* event) {
    SCOPED_MUTEX(&m_mutex);
    m_cancel_events.push_back(event);
}

void ProgressBox::RemoveCancelEvent(const UEvent* event) {
    SCOPED_MUTEX(&m_mutex);
    std::erase(m_cancel_events, event);
}

auto ProgressBox::CopyFile(fs::Fs* fs_src, fs::Fs* fs_dst, const fs::FsPath& src, const fs::FsPath& dst, bool single_threaded) -> Result {
    fs::File f_src;
    R_TRY(fs_src->OpenFile(src, FsOpenMode_Read, &f_src));
    s64 size{};
    R_TRY(f_src.GetSize(&size));

    fs_dst->DeleteFile(dst);
    R_TRY(fs_dst->CreateFile(dst, size, 0));

    fs::File f_dst;
    R_TRY(fs_dst->OpenFile(dst, FsOpenMode_Write, &f_dst));

    const auto rc = thread::Transfer(
        this,
        size,
        [&](void* data, s64 off, s64 sz, u64* bytes_read) -> Result {
            return f_src.Read(off, data, sz, FsReadOption_None, bytes_read);
        },
        [&](const void* data, s64 off, s64 sz) -> Result {
            return f_dst.Write(off, data, sz, FsWriteOption_None);
        },
        single_threaded ? thread::Mode::SingleThreaded : thread::Mode::SingleThreadedIfSmaller
    );
    if (R_FAILED(rc)) {
        f_dst.Close();
        fs_dst->DeleteFile(dst);
        return rc;
    }
    f_dst.Close();
    R_SUCCEED();
}

auto ProgressBox::CopyFile(fs::Fs* fs, const fs::FsPath& src, const fs::FsPath& dst, bool single_threaded) -> Result {
    return CopyFile(fs, fs, src, dst, single_threaded);
}

auto ProgressBox::CopyFile(const fs::FsPath& src, const fs::FsPath& dst, bool single_threaded) -> Result {
    fs::FsNativeSd sd;
    R_TRY(sd.GetFsOpenResult());
    return CopyFile(&sd, &sd, src, dst, single_threaded);
}

void ProgressBox::Yield() {
    svcSleepThread(1'000'000);
}

} // namespace sphaira::ui

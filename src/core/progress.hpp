#pragma once

#include "defines.hpp"
#include "fs.hpp"
#include "utils/thread.hpp"
#include <functional>
#include <string>
#include <vector>
#include <span>
#include <atomic>
#include <switch.h>

namespace sphaira::ui {

struct ProgressBox;
using ProgressBoxCallback = std::function<Result(ProgressBox*)>;
using ProgressBoxDoneCallback = std::function<void(Result rc)>;

struct ProgressBox {
    ProgressBox(
        int image,
        const std::string& action,
        const std::string& title,
        const ProgressBoxCallback& callback,
        const ProgressBoxDoneCallback& done = nullptr
    );
    ~ProgressBox();

    auto SetActionName(const std::string& action) -> ProgressBox&;
    auto SetTitle(const std::string& title) -> ProgressBox&;
    auto NewTransfer(const std::string& transfer) -> ProgressBox&;
    auto ResetTranfser() -> ProgressBox&;
    auto UpdateTransfer(s64 offset, s64 size) -> ProgressBox&;
    // A batch of files counted elsewhere: the file in flight, the speed of all of them and a line about the whole.
    auto SetFile(const std::string& title, const std::string& name, s64 offset, s64 size, s64 speed, const std::string& overall) -> ProgressBox&;
    auto SetImage(int image) -> ProgressBox&;
    auto SetImageData(std::vector<u8>& data) -> ProgressBox&;
    auto SetImageDataConst(std::span<const u8> data) -> ProgressBox&;

    struct Snapshot {
        std::string action{};
        std::string title{};
        std::string transfer{};
        std::string overall{};
        s64 offset{};
        s64 size{};
        s64 speed{};
        bool finished{};
        Result result{};
    };

    auto GetSnapshot() -> Snapshot;
    static auto FormatEta(s64 left_bytes, s64 speed) -> std::string;

    void RequestExit();
    auto ShouldExit() -> bool;
    auto ShouldExitResult() -> Result;
    bool IsFinished() const { return m_finished.load(); }
    void FinishOnUiThread();

    void AddCancelEvent(UEvent* event);
    void RemoveCancelEvent(const UEvent* event);

    auto CopyFile(fs::Fs* fs_src, fs::Fs* fs_dst, const fs::FsPath& src, const fs::FsPath& dst, bool single_threaded = false) -> Result;
    auto CopyFile(fs::Fs* fs, const fs::FsPath& src, const fs::FsPath& dst, bool single_threaded = false) -> Result;
    auto CopyFile(const fs::FsPath& src, const fs::FsPath& dst, bool single_threaded = false) -> Result;
    void Yield();

    auto OnDownloadProgressCallback() {
        return [this](s64 dltotal, s64 dlnow, s64 ultotal, s64 ulnow) {
            if (this->ShouldExit()) {
                return false;
            }
            if (dltotal) {
                this->UpdateTransfer(dlnow, dltotal);
            } else {
                this->UpdateTransfer(ulnow, ultotal);
            }
            return true;
        };
    }

    auto GetCancelEvent() -> UEvent* {
        return &m_uevent;
    }

public:
    struct ThreadData {
        ProgressBox* pbox{};
        ProgressBoxCallback callback{};
        Result result{};
    };

private:
    UEvent m_uevent{};
    Mutex m_mutex{};
    Thread m_thread{};
    ThreadData m_thread_data{};
    ProgressBoxDoneCallback m_done{};
    std::vector<UEvent*> m_cancel_events{};

    std::string m_action{};
    std::string m_title{};
    std::string m_transfer{};
    std::string m_overall{};
    s64 m_size{};
    s64 m_offset{};
    s64 m_last_offset{};
    s64 m_speed{};
    u64 m_last_tick{};

    std::atomic_bool m_finished{false};
    bool m_done_called{false};
    bool m_thread_created{false};
};

} // namespace sphaira::ui

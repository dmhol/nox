#pragma once

#include "core/settings.hpp"
#include "core/app_groups.hpp"
#include "core/storage.hpp"
#include "core/progress.hpp"
#include "fs.hpp"
#include "utils/core.hpp"
#include "owo.hpp"

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <switch.h>

struct NVGcontext;

namespace nox {

struct ModalButton {
    std::string label;
    bool accent{false};
    bool danger{false};
    std::function<void()> on_click;
};

struct ModalRequest {
    std::string title;
    std::string body;
    std::vector<ModalButton> buttons;
    int default_index{0};
};

// Dependency container injected into every FeatureModule.
// Keeps modules decoupled from each other and avoids a God-object App.
struct Services {
    Settings settings{};
    AppGroups groups{};
    StorageService storage{};
    fs::FsPath exe_path{};
    bool is_application{false};
    bool can_set_cpu_cores{false};
    bool is_emummc{false};
    bool is_file_emummc{false};
    bool exit_requested{false};
    bool restart_requested{false};
    bool nro_launch_pending{false};

    NVGcontext* vg{nullptr};

    // Callbacks wired by Shell / App runtime:
    std::function<void(const std::string&)> toast;
    std::function<void(ModalRequest)> open_modal;
    std::function<void(std::unique_ptr<sphaira::ui::ProgressBox>)> run_progress;
    std::function<bool()> has_active_progress;
    std::function<void()> shutdown_modules;
    std::function<void(const std::string& path, sphaira::CpuCoreMode cores)> launch_nro;
    std::function<void(const std::string& path, sphaira::CpuCoreMode cores, bool to_sd)> install_forwarder;
    std::function<void()> refresh_apps;
    std::function<void()> refresh_files;
    std::function<void()> refresh_space;

    // Thread-safe queue for background services (MTP/FTP/curl) to run callbacks on the UI thread.
    void PostUi(std::function<void()> fn) {
        std::scoped_lock lock(m_ui_mutex);
        m_ui_queue.push_back(std::move(fn));
    }

    void DrainUiQueue() {
        std::vector<std::function<void()>> batch;
        {
            std::scoped_lock lock(m_ui_mutex);
            batch.swap(m_ui_queue);
        }
        for (auto& fn : batch) {
            if (fn) {
                fn();
            }
        }
    }

    void SyncYatiOptions();

private:
    std::mutex m_ui_mutex{};
    std::vector<std::function<void()>> m_ui_queue{};
};

} // namespace nox

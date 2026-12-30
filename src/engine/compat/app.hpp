#pragma once

#include "fs.hpp"
#include "owo.hpp"
#include "core/settings.hpp"
#include "core/progress.hpp"
#include <functional>
#include <memory>
#include <string>
#include <switch.h>

namespace nox {
struct Services;
}

// Minimal compatibility bridge so src/engine/* (YATI, owo, nro, download, threaded_file_transfer)
// integrates cleanly with Nox's modular Services without pulling in a God-object App.
namespace sphaira {

struct BoolOptionProxy {
    bool value{false};
    bool Get() const { return value; }
};

class App {
public:
    static App* GetApp();
    static void BindServices(nox::Services* services);

    static void Exit();
    static void ExitRestart();
    static auto GetExePath() -> fs::FsPath;
    static auto IsApplication() -> bool {
        const auto type = appletGetAppletType();
        return type == AppletType_Application || type == AppletType_SystemApplication;
    }
    static auto IsApplet() -> bool { return !IsApplication(); }
    static auto IsEmummc() -> bool;
    static auto IsFileBaseEmummc() -> bool;
    static auto CanSetCpuCores() -> bool;

    static void SetAutoSleepDisabled(bool enable);
    static void SetBoostMode(bool enable);
    static void Notify(const std::string& text);
    static void NotifyFlashLed();
    static Result PushErrorBox(Result rc, const std::string& message);

    static auto Install(ui::ProgressBox* pbox, OwoConfig& config, NcmStorageId storage_id) -> Result;

    template<typename T, typename... Args>
    static void Push(Args&&... args);

    // Synced from nox::Settings before YATI CaptureConfig() runs.
    BoolOptionProxy m_install_sd{true};
    BoolOptionProxy m_allow_downgrade{false};
    BoolOptionProxy m_skip_if_already_installed{true};
    BoolOptionProxy m_ticket_only{false};
    BoolOptionProxy m_skip_base{false};
    BoolOptionProxy m_skip_patch{false};
    BoolOptionProxy m_skip_addon{false};
    BoolOptionProxy m_skip_data_patch{false};
    BoolOptionProxy m_skip_ticket{false};
    BoolOptionProxy m_skip_nca_hash_verify{false};
    BoolOptionProxy m_skip_rsa_header_fixed_key_verify{false};
    BoolOptionProxy m_skip_rsa_npdm_fixed_key_verify{false};
    BoolOptionProxy m_ignore_distribution_bit{false};
    BoolOptionProxy m_convert_to_common_ticket{true};
    BoolOptionProxy m_convert_to_standard_crypto{false};
    BoolOptionProxy m_lower_master_key{false};
    BoolOptionProxy m_lower_system_version{true};

    void SyncFromSettings(const nox::Settings& s);

private:
    static void PushProgressBox(std::unique_ptr<ui::ProgressBox> pbox);
};

template<typename T, typename... Args>
inline void App::Push(Args&&... args) {
    if constexpr (std::is_same_v<T, ui::ProgressBox>) {
        PushProgressBox(std::make_unique<ui::ProgressBox>(std::forward<Args>(args)...));
    }
}

} // namespace sphaira

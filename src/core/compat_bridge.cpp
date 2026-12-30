#include "engine/compat/app.hpp"
#include "core/services.hpp"
#include "yati/yati.hpp"
#include "log.hpp"

#include <cstdio>

namespace sphaira {
namespace {

App g_app_proxy{};
nox::Services* g_services{nullptr};
Mutex g_sleep_mutex{};
int g_sleep_ref_count{0};
bool g_boost_active{false};

} // namespace

App* App::GetApp() {
    if (g_services) {
        g_app_proxy.SyncFromSettings(g_services->settings);
    }
    return &g_app_proxy;
}

void App::BindServices(nox::Services* services) {
    static bool sleep_mutex_init = false;
    if (!sleep_mutex_init) {
        mutexInit(&g_sleep_mutex);
        sleep_mutex_init = true;
    }
    g_services = services;
    if (g_services) {
        g_app_proxy.SyncFromSettings(g_services->settings);
    }
}

void App::SyncFromSettings(const nox::Settings& s) {
    m_install_sd.value                     = s.install_sd;
    m_allow_downgrade.value                = s.allow_downgrade;
    m_skip_if_already_installed.value      = s.skip_if_already_installed;
    m_skip_nca_hash_verify.value           = s.skip_nca_hash_verify;
    m_skip_rsa_header_fixed_key_verify.value = s.skip_rsa_header_fixed_key_verify;
    m_skip_rsa_npdm_fixed_key_verify.value = s.skip_rsa_npdm_fixed_key_verify;
    m_ignore_distribution_bit.value        = s.ignore_distribution_bit;
    m_convert_to_common_ticket.value       = s.convert_to_common_ticket;
    m_convert_to_standard_crypto.value     = s.convert_to_standard_crypto;
    m_lower_master_key.value               = s.lower_master_key;
    m_lower_system_version.value           = s.lower_system_version;
}

void App::Exit() {
    if (g_services) {
        g_services->exit_requested = true;
    }
}

void App::ExitRestart() {
    if (g_services) {
        g_services->restart_requested = true;
        g_services->exit_requested = true;
    }
}

auto App::GetExePath() -> fs::FsPath {
    return g_services ? g_services->exe_path : fs::FsPath{"/switch/nox/nox.nro"};
}

auto App::IsEmummc() -> bool {
    return g_services && g_services->is_emummc;
}

auto App::IsFileBaseEmummc() -> bool {
    return g_services && g_services->is_file_emummc;
}

auto App::CanSetCpuCores() -> bool {
    return g_services && g_services->can_set_cpu_cores;
}

void App::SetAutoSleepDisabled(bool enable) {
    SCOPED_MUTEX(&g_sleep_mutex);
    if (enable) {
        ++g_sleep_ref_count;
    } else if (g_sleep_ref_count > 0) {
        --g_sleep_ref_count;
    }
    appletSetAutoSleepDisabled(g_sleep_ref_count > 0);
}

void App::SetBoostMode(bool enable) {
    if (enable && !g_boost_active) {
        g_boost_active = R_SUCCEEDED(appletSetCpuBoostMode(ApmCpuBoostMode_FastLoad));
    } else if (!enable && g_boost_active) {
        g_boost_active = false;
        appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
    }
}

void App::Notify(const std::string& text) {
    if (g_services && g_services->toast) {
        g_services->PostUi([text]() {
            if (g_services && g_services->toast) {
                g_services->toast(text);
            }
        });
    }
}

void App::NotifyFlashLed() {
    // Kept quiet and non-intrusive.
}

Result App::PushErrorBox(Result rc, const std::string& message) {
    if (R_FAILED(rc) && rc != Result_TransferCancelled && g_services && g_services->toast) {
        char buf[256];
        std::snprintf(buf, sizeof(buf), "%s (0x%08X)", message.c_str(), rc);
        Notify(buf);
    }
    return rc;
}

auto App::Install(ui::ProgressBox* pbox, OwoConfig& config, NcmStorageId storage_id) -> Result {
    return install_forwarder(pbox, config, storage_id);
}

void App::PushProgressBox(std::unique_ptr<ui::ProgressBox> pbox) {
    if (g_services && g_services->run_progress) {
        g_services->run_progress(std::move(pbox));
    }
}

} // namespace sphaira

namespace nox {

void Services::SyncYatiOptions() {
    sphaira::App::GetApp()->SyncFromSettings(settings);
}

} // namespace nox

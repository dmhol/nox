#pragma once

#include "features/module.hpp"
#include "core/stream_installer.hpp"
#include <string>

namespace nox::features {

class FtpModule final : public FeatureModule {
public:
    enum class StorageShortcut { X, Y };

    explicit FtpModule(StorageShortcut storage_shortcut = StorageShortcut::X) : m_storage_shortcut{storage_shortcut} {}

    const char* Id() const override { return "ftp"; }
    const char* TitleKey() const override { return "FTP"; }

    void OnAppStart(Services& svc) override;
    void OnAppShutdown(Services& svc) override;
    void OnEnter(Services& svc) override;
    void TickBackground(Services& svc) override;

    void Update(const ui::InputState& in, const Rect& area, Services& svc) override;
    void Draw(NVGcontext* vg, const Rect& area, Services& svc) override;
    std::vector<HintItem> GetHints(const Services& svc) const override;

private:
    bool StartServer(Services& svc);
    void StopServer();
    void RefreshIpCache(bool force = false);

    const StorageShortcut m_storage_shortcut;
    Services* m_svc{nullptr};
    bool m_running{false};
    StreamInstallSession m_installer{};
    std::string m_cached_ip{};
    std::string m_cached_url{};
    u64 m_next_ip_poll_ns{0};

    Rect m_toggle_btn{};
    Rect m_sd_btn{};
    Rect m_nand_btn{};
};

} // namespace nox::features

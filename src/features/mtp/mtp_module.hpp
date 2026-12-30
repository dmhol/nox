#pragma once

#include "features/module.hpp"
#include "core/stream_installer.hpp"

namespace nox::features {

class MtpModule final : public FeatureModule {
public:
    const char* Id() const override { return "mtp"; }
    const char* TitleKey() const override { return "USB MTP"; }

    void OnAppStart(Services& svc) override;
    void OnAppShutdown(Services& svc) override;
    void TickBackground(Services& svc) override;

    void Update(const ui::InputState& in, const Rect& area, Services& svc) override;
    void Draw(NVGcontext* vg, const Rect& area, Services& svc) override;
    std::vector<HintItem> GetHints(const Services& svc) const override;

private:
    bool StartServer(Services& svc);
    void StopServer();

    Services* m_svc{nullptr};
    bool m_running{false};
    bool m_usb_connected{false};
    StreamInstallSession m_installer{};
    Rect m_toggle_btn{};
};

} // namespace nox::features

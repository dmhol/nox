#pragma once

#include "features/module.hpp"
#include "core/stream_installer.hpp"

#include <memory>

namespace nox::features {

namespace mtp_vfs { class Activity; }

class MtpModule final : public FeatureModule {
public:
    MtpModule();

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
    void ShowCopying(Services& svc);
    void DrawDeleted(NVGcontext* vg, const Rect& r);

    Services* m_svc{nullptr};
    bool m_running{false};
    bool m_usb_connected{false};
    StreamInstallSession m_installer{};
    std::shared_ptr<mtp_vfs::Activity> m_activity;
    Rect m_toggle_btn{};
};

} // namespace nox::features

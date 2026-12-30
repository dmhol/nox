#pragma once

#include "features/ftp/ftp_module.hpp"
#include "features/mtp/mtp_module.hpp"

namespace nox::features {

class TransfersModule final : public FeatureModule {
public:
    const char* Id() const override { return "transfers"; }
    const char* TitleKey() const override { return "Transfers"; }

    void OnAppStart(Services& svc) override;
    void OnAppShutdown(Services& svc) override;
    void OnEnter(Services& svc) override;
    void OnLeave(Services& svc) override;
    void TickBackground(Services& svc) override;

    void Update(const ui::InputState& in, const Rect& area, Services& svc) override;
    void Draw(NVGcontext* vg, const Rect& area, Services& svc) override;
    std::vector<HintItem> GetHints(const Services& svc) const override;

private:
    FeatureModule& Active();
    const FeatureModule& Active() const;
    void SelectProtocol(Services& svc, bool show_ftp);

    MtpModule m_mtp;
    FtpModule m_ftp{FtpModule::StorageShortcut::Y};
    bool m_show_ftp{false};
};

} // namespace nox::features

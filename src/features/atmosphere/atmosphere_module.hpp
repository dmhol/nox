#pragma once

#include "features/module.hpp"
#include <stop_token>
#include <string>

namespace nox::features {

class AtmosphereModule final : public FeatureModule {
public:
    const char* Id() const override { return "atmosphere"; }
    const char* TitleKey() const override { return "Atmosphère"; }

    void OnAppStart(Services& svc) override;
    void OnAppShutdown(Services& svc) override;
    void OnEnter(Services& svc) override;

    void Update(const ui::InputState& in, const Rect& area, Services& svc) override;
    void Draw(NVGcontext* vg, const Rect& area, Services& svc) override;
    std::vector<HintItem> GetHints(const Services& svc) const override;

private:
    void ReadInstalledVersion();
    void RecoverHekateIniIfNeeded();
    void CheckLatestAsync(Services& svc);
    void RequestUpdate(Services& svc);
    void StartUpdate(Services& svc);

    std::string m_installed_ver{"Unknown"};
    std::string m_latest_tag{};
    std::string m_release_notes{};
    std::string m_zip_url{};
    std::string m_fusee_url{};
    std::string m_status_text{};
    bool m_checking{false};
    bool m_checked_once{false};
    bool m_update_available{false};
    int m_focused_btn{0}; // 0 = Check Updates, 1 = Update Atmosphere
    std::stop_source m_stop{};

    Rect m_check_btn{};
    Rect m_update_btn{};
};

} // namespace nox::features

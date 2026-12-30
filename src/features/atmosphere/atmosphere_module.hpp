#pragma once

#include "features/module.hpp"
#include <stop_token>
#include <string>

namespace nox::features {

class AtmosphereModule final : public FeatureModule {
public:
    const char* Id() const override { return "updates"; }
    const char* TitleKey() const override { return "Updates"; }

    void OnAppStart(Services& svc) override;
    void OnAppShutdown(Services& svc) override;
    void OnEnter(Services& svc) override;

    void Update(const ui::InputState& in, const Rect& area, Services& svc) override;
    void Draw(NVGcontext* vg, const Rect& area, Services& svc) override;
    std::vector<HintItem> GetHints(const Services& svc) const override;

private:
    enum class Target : int {
        Atmosphere = 0,
        Nox = 1,
    };

    struct ReleaseState {
        std::string installed_ver{"Unknown"};
        std::string latest_tag{};
        std::string release_notes{};
        std::string primary_url{};   // atmosphere-*.zip or nox.nro
        std::string secondary_url{}; // fusee.bin (Atmosphere only)
        std::string status_text{};
        bool checking{false};
        bool checked_once{false};
        bool update_available{false};
        float scroll_y{0.0f};
        float max_scroll{0.0f};
        float notes_width_cached{0.0f};
        bool notes_dirty{true};
    };

    ReleaseState& ActiveState() { return m_states[static_cast<int>(m_target)]; }
    const ReleaseState& ActiveState() const { return m_states[static_cast<int>(m_target)]; }

    void SwitchTarget(Target target);
    void ReadInstalledVersions();
    void RecoverHekateIniIfNeeded();
    void CheckTargetAsync(Target target, Services& svc);
    void RequestUpdate(Services& svc);
    void StartAtmosphereUpdate(Services& svc);
    void StartNoxUpdate(Services& svc);

    Target m_target{Target::Atmosphere};
    ReleaseState m_states[2]{};
    int m_focused_btn{0}; // 0 = Check Updates, 1 = Update
    std::stop_source m_stop{};

    Rect m_tab_ams_btn{};
    Rect m_tab_nox_btn{};
    Rect m_check_btn{};
    Rect m_update_btn{};
    Rect m_notes_rect{};
    bool m_touch_scrolling{false};
    float m_touch_last_y{0.0f};
};

} // namespace nox::features

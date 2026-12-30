#pragma once

#include "core/services.hpp"
#include "ui/input.hpp"
#include <string>
#include <utility>
#include <vector>

struct NVGcontext;

namespace nox {

struct Rect {
    float x{0};
    float y{0};
    float w{0};
    float h{0};

    bool Contains(float px, float py) const {
        return px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
};

struct HintItem {
    std::string key;
    std::string label;
};

// Every top-level tab in Nox implements this modular contract.
// Modules never reference each other directly; all shared capabilities come via Services&.
class FeatureModule {
public:
    virtual ~FeatureModule() = default;

    virtual const char* Id() const = 0;
    virtual const char* TitleKey() const = 0;
    // Optional dynamic label for the top tab (e.g. "Apps / Tools" while inside a folder).
    virtual std::string TabTitleOverride(const Services& /*svc*/) const { return {}; }

    // Lifecycle hooks called once on app boot / exit (and before launching an .nro).
    virtual void OnAppStart(Services& svc) {}
    virtual void OnAppShutdown(Services& svc) {}

    // Called when this tab becomes active / inactive.
    virtual void OnEnter(Services& svc) {}
    virtual void OnLeave(Services& svc) {}

    // Background tick called every frame even when another tab is active (for MTP/FTP events).
    virtual void TickBackground(Services& svc) {}

    // Active tab update & render.
    virtual void Update(const ui::InputState& in, const Rect& area, Services& svc) = 0;
    virtual void Draw(NVGcontext* vg, const Rect& area, Services& svc) = 0;

    // Bottom bar button hints for this tab.
    virtual std::vector<HintItem> GetHints(const Services& svc) const = 0;
};

} // namespace nox

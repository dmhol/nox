#pragma once

#include "features/module.hpp"
#include <string>
#include <vector>

namespace nox::features {

class OptionsModule final : public FeatureModule {
public:
    const char* Id() const override { return "options"; }
    const char* TitleKey() const override { return "Options"; }

    void Update(const ui::InputState& in, const Rect& area, Services& svc) override;
    void Draw(NVGcontext* vg, const Rect& area, Services& svc) override;
    std::vector<HintItem> GetHints(const Services& svc) const override;

private:
    void ActivateRow(Services& svc, int row);
    void RunSelfUpdate(Services& svc);
    void PromptNoxForwarder(Services& svc, sphaira::CpuCoreMode cores);

    static constexpr int ROW_COUNT = 8;
    int m_selected{0};
    std::vector<Rect> m_row_rects{};
};

} // namespace nox::features

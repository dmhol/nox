#include "features/transfers/transfers_module.hpp"
#include "ui/widgets.hpp"

namespace nox::features {
namespace {

constexpr const char* MTP_LABEL = "USB MTP";
constexpr const char* FTP_LABEL = "FTP";

struct TransfersLayout {
    Rect mtp;
    Rect ftp;
    Rect panel;
};

TransfersLayout MakeLayout(const Rect& area) {
    constexpr float SELECTOR_W = 112.0f;
    constexpr float SELECTOR_H = 44.0f;
    constexpr float PANEL_OFFSET = SELECTOR_H + 16.0f;
    return {
        {area.x, area.y, SELECTOR_W, SELECTOR_H},
        {area.x + SELECTOR_W, area.y, SELECTOR_W, SELECTOR_H},
        {area.x, area.y + PANEL_OFFSET, area.w, area.h - PANEL_OFFSET},
    };
}

} // namespace

FeatureModule& TransfersModule::Active() {
    return m_show_ftp ? static_cast<FeatureModule&>(m_ftp) : m_mtp;
}

const FeatureModule& TransfersModule::Active() const {
    return m_show_ftp ? static_cast<const FeatureModule&>(m_ftp) : m_mtp;
}

void TransfersModule::OnAppStart(Services& svc) {
    m_mtp.OnAppStart(svc);
    m_ftp.OnAppStart(svc);
}

void TransfersModule::OnAppShutdown(Services& svc) {
    m_ftp.OnAppShutdown(svc);
    m_mtp.OnAppShutdown(svc);
}

void TransfersModule::OnEnter(Services& svc) {
    Active().OnEnter(svc);
}

void TransfersModule::OnLeave(Services& svc) {
    Active().OnLeave(svc);
}

void TransfersModule::TickBackground(Services& svc) {
    m_mtp.TickBackground(svc);
    m_ftp.TickBackground(svc);
}

void TransfersModule::SelectProtocol(Services& svc, bool show_ftp) {
    if (m_show_ftp == show_ftp) {
        return;
    }
    OnLeave(svc);
    m_show_ftp = show_ftp;
    OnEnter(svc);
}

void TransfersModule::Update(const ui::InputState& in, const Rect& area, Services& svc) {
    if (in.PressedOnce(HidNpadButton_X)) {
        SelectProtocol(svc, !m_show_ftp);
        return;
    }

    const auto layout = MakeLayout(area);
    if (in.touch_tap) {
        if (layout.mtp.Contains(in.touch_x, in.touch_y)) {
            SelectProtocol(svc, false);
            return;
        }
        if (layout.ftp.Contains(in.touch_x, in.touch_y)) {
            SelectProtocol(svc, true);
            return;
        }
    }
    Active().Update(in, layout.panel, svc);
}

void TransfersModule::Draw(NVGcontext* vg, const Rect& area, Services& svc) {
    const auto [mtp, ftp, panel] = MakeLayout(area);
    const float center_y = mtp.y + mtp.h * 0.5f;
    constexpr int ALIGN = NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE;
    ui::DrawText(vg, mtp.x + mtp.w * 0.5f, center_y, 16.0f, m_show_ftp ? theme::TextTab() : theme::Text(),
                 MTP_LABEL, ALIGN, ui::TextFont::Navigation);
    ui::DrawText(vg, ftp.x + ftp.w * 0.5f, center_y, 16.0f, m_show_ftp ? theme::Text() : theme::TextTab(),
                 FTP_LABEL, ALIGN, ui::TextFont::Navigation);
    const float divider_y = mtp.y + mtp.h;
    ui::DrawLine(vg, area.x, divider_y, area.x + area.w, divider_y, 1.0f, theme::Divider());
    Active().Draw(vg, panel, svc);
}

std::vector<HintItem> TransfersModule::GetHints(const Services& svc) const {
    auto hints = Active().GetHints(svc);
    hints.insert(hints.begin() + 1, HintItem{"X", m_show_ftp ? MTP_LABEL : FTP_LABEL});
    return hints;
}

} // namespace nox::features

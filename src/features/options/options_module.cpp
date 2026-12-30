#include "features/options/options_module.hpp"
#include "core/i18n.hpp"
#include "core/reboot.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <algorithm>

namespace nox::features {
namespace {

enum RowId : int {
    Row_Forwarder3 = 0,
    Row_Forwarder4 = 1,
    Row_DefaultTarget = 2,
    Row_FtpAuto = 3,
    Row_MtpAuto = 4,
    Row_Language = 5,
    Row_HddRo = 6,
};

} // namespace

void OptionsModule::PromptNoxForwarder(Services& svc, sphaira::CpuCoreMode cores) {
    const std::string path = svc.exe_path.toString();
    ModalRequest req;
    req.title = cores == sphaira::CpuCoreMode::Four
        ? i18n::Get("Install Nox Forwarder (4 Cores)")
        : i18n::Get("Install Nox Forwarder (3 Cores)");
    req.body = i18n::Get("Choose destination storage:");
    req.default_index = svc.settings.install_sd ? 0 : 1;
    req.buttons.push_back({i18n::Get("Install to microSD"), svc.settings.install_sd, false, [&svc, path, cores]() {
        svc.install_forwarder(path, cores, true);
    }});
    req.buttons.push_back({i18n::Get("Install to Switch NAND"), !svc.settings.install_sd, false, [&svc, path, cores]() {
        svc.install_forwarder(path, cores, false);
    }});
    req.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
    svc.open_modal(std::move(req));
}

void OptionsModule::ActivateRow(Services& svc, int row) {
    switch (row) {
        case Row_Forwarder3:
            PromptNoxForwarder(svc, sphaira::CpuCoreMode::Three);
            break;
        case Row_Forwarder4:
            PromptNoxForwarder(svc, sphaira::CpuCoreMode::Four);
            break;
        case Row_DefaultTarget:
            svc.settings.install_sd = !svc.settings.install_sd;
            svc.settings.Save();
            svc.SyncYatiOptions();
            break;
        case Row_FtpAuto:
            svc.settings.ftp_autostart = !svc.settings.ftp_autostart;
            svc.settings.Save();
            break;
        case Row_MtpAuto:
            svc.settings.mtp_autostart = !svc.settings.mtp_autostart;
            svc.settings.Save();
            break;
        case Row_Language:
            svc.settings.language = (svc.settings.language == Language::English) ? Language::Ukrainian : Language::English;
            i18n::SetLanguage(svc.settings.language);
            svc.settings.Save();
            break;
        case Row_HddRo:
            svc.settings.hdd_readonly = !svc.settings.hdd_readonly;
            svc.settings.Save();
            svc.storage.ApplyHddReadOnly(svc.settings.hdd_readonly);
            break;
        default:
            break;
    }
}

void OptionsModule::Update(const ui::InputState& in, const Rect& /*area*/, Services& svc) {
    if (in.Pressed(HidNpadButton_Down)) {
        m_selected = (m_selected + 1) % ROW_COUNT;
    } else if (in.Pressed(HidNpadButton_Up)) {
        m_selected = (m_selected - 1 + ROW_COUNT) % ROW_COUNT;
    } else if (in.PressedOnce(HidNpadButton_A) || in.PressedOnce(HidNpadButton_Right) || in.PressedOnce(HidNpadButton_Left)) {
        ActivateRow(svc, m_selected);
    } else if (in.PressedOnce(HidNpadButton_X)) {
        ModalRequest req;
        req.title = i18n::Get("Reboot Console");
        req.body = i18n::Get("Reboot Now") + "?";
        req.default_index = 1;
        req.buttons.push_back({i18n::Get("Reboot Now"), false, true, [&svc]() {
            if (svc.shutdown_modules) svc.shutdown_modules();
            reboot::RequestForcedReboot();
        }});
        req.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
        svc.open_modal(std::move(req));
    } else if (in.touch_tap) {
        for (int i = 0; i < static_cast<int>(m_row_rects.size()); ++i) {
            if (m_row_rects[i].Contains(in.touch_x, in.touch_y)) {
                m_selected = i;
                ActivateRow(svc, i);
                return;
            }
        }
    }
}

void OptionsModule::Draw(NVGcontext* vg, const Rect& area, Services& svc) {
    struct RowDesc {
        const char* title;
        const char* value;
        bool action;   // true: accent action label, false: setting value
        bool on_off;   // true: value is ON/OFF (accent when ON, muted when OFF)
        bool is_on;
    };

    const RowDesc rows[ROW_COUNT] = {
        { i18n::Tr("Install Nox Forwarder (3 Cores)"), i18n::Tr("Install"), true,  false, false },
        { i18n::Tr("Install Nox Forwarder (4 Cores)"), i18n::Tr("Install"), true,  false, false },
        { i18n::Tr("Default install target"),
          svc.settings.install_sd ? i18n::Tr("microSD") : i18n::Tr("Switch NAND"), false, false, false },
        { i18n::Tr("Auto-start FTP on launch"),
          svc.settings.ftp_autostart ? i18n::Tr("ON") : i18n::Tr("OFF"), false, true, svc.settings.ftp_autostart },
        { i18n::Tr("Auto-start USB MTP"),
          svc.settings.mtp_autostart ? i18n::Tr("ON") : i18n::Tr("OFF"), false, true, svc.settings.mtp_autostart },
        { i18n::Tr("Language"),
          svc.settings.language == Language::English ? "English" : "Українська", false, false, false },
        { i18n::Tr("USB HDD read-only"),
          svc.settings.hdd_readonly ? i18n::Tr("ON") : i18n::Tr("OFF"), false, true, svc.settings.hdd_readonly },
    };

    // Single flat panel: no per-row borders, no value buttons — only hairline dividers.
    const float row_h = std::min(60.0f, area.h / static_cast<float>(ROW_COUNT));
    const float panel_h = row_h * ROW_COUNT;
    ui::DrawRectFill(vg, area.x, area.y, area.w, panel_h, theme::CardBg());
    ui::DrawRectStroke(vg, area.x, area.y, area.w, panel_h, 1.0f, theme::Border());

    m_row_rects.clear();
    for (int i = 0; i < ROW_COUNT; ++i) {
        const Rect rr{area.x, area.y + i * row_h, area.w, row_h};
        m_row_rects.push_back(rr);

        const bool focused = (i == m_selected);
        if (focused) {
            ui::DrawRectFill(vg, rr.x + 1.0f, rr.y + 1.0f, rr.w - 2.0f, rr.h - 2.0f, theme::AccentBg());
            ui::DrawFocusFrame(vg, rr.x + 1.0f, rr.y + 1.0f, rr.w - 2.0f, rr.h - 2.0f, false, 0);
        } else if (i > 0 && (i - 1) != m_selected) {
            ui::DrawLine(vg, rr.x + 18.0f, rr.y, rr.x + rr.w - 18.0f, rr.y, 1.0f, theme::Divider());
        }

        const auto& rd = rows[i];
        const float cy = rr.y + rr.h * 0.5f;
        ui::DrawText(vg, rr.x + 24.0f, cy, 18.0f, theme::Text(), rd.title);

        NVGcolor vcol = theme::Text();
        if (rd.action) vcol = theme::Accent();
        else if (rd.on_off) vcol = rd.is_on ? theme::Accent() : theme::TextMuted();
        ui::DrawText(vg, rr.x + rr.w - 24.0f, cy, 18.0f, vcol, rd.value, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
    }
}

std::vector<HintItem> OptionsModule::GetHints(const Services& /*svc*/) const {
    return {
        {"L/R", i18n::Get("Tabs")},
        {"A",   i18n::Get("Select")},
        {"X",   i18n::Get("Reboot Console")},
        {"+",   i18n::Get("Exit")},
    };
}

} // namespace nox::features

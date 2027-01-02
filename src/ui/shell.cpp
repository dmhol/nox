#include "ui/shell.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"
#include "core/i18n.hpp"
#include "utils/utils.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <numbers>

namespace nox::ui {
namespace {

constexpr u64 IDLE_SCREEN_DELAY_NS = 120'000'000'000ULL;
constexpr u64 PROGRESS_SCREEN_DELAY_NS = 5'000'000'000ULL;
constexpr float TAB_TEXT_SIZE = 17.0f;
constexpr float SHOULDER_TEXT_SIZE = 14.0f;
constexpr float TAB_TEXT_INSET = 4.0f;
constexpr auto TAB_FONT = TextFont::Navigation;

float AnimationPhase(u64 elapsed_ns, u64 period_ns) {
    return 2.0f * std::numbers::pi_v<float> * static_cast<float>(elapsed_ns % period_ns) / period_ns;
}

} // namespace

Shell::Shell(Services& svc) : m_svc{svc} {
    ResetIdleTimer(armTicksToNs(armGetSystemTick()));
}

void Shell::RegisterModule(std::unique_ptr<FeatureModule> mod) {
    m_modules.push_back(std::move(mod));
    m_tab_layout_valid = false;
}

void Shell::StartAllModules() {
    for (auto& m : m_modules) {
        m->OnAppStart(m_svc);
    }
    if (!m_modules.empty()) {
        m_modules[m_active_tab]->OnEnter(m_svc);
    }
    UpdateStatusCache();
}

void Shell::ShutdownAllModules() {
    if (!m_modules.empty() && m_active_tab >= 0 && m_active_tab < static_cast<int>(m_modules.size())) {
        m_modules[m_active_tab]->OnLeave(m_svc);
    }
    for (auto it = m_modules.rbegin(); it != m_modules.rend(); ++it) {
        (*it)->OnAppShutdown(m_svc);
    }
}

void Shell::ShowToast(const std::string& msg) {
    m_toast_text = msg;
    m_toast_until_ns = armTicksToNs(armGetSystemTick()) + 2'800'000'000ULL;
}

void Shell::OpenModal(ModalRequest req) {
    ResetIdleTimer(armTicksToNs(armGetSystemTick()));
    m_modal_sel = std::clamp(req.default_index, 0, std::max(0, static_cast<int>(req.buttons.size()) - 1));
    m_modal_scroll_y = 0.0f;
    m_modal_max_scroll = 0.0f;
    m_modal_wide = false;
    m_modal_touch_scrolling = false;
    m_modal = std::move(req);
}

void Shell::RunProgress(std::unique_ptr<sphaira::ui::ProgressBox> pbox) {
    m_progress_started_ns = armTicksToNs(armGetSystemTick());
    ResetIdleTimer(m_progress_started_ns);
    m_progress_cancel_rect = {};
    m_progress = std::move(pbox);
}

void Shell::SwitchTab(int index) {
    if (m_modules.empty()) {
        return;
    }
    const int count = static_cast<int>(m_modules.size());
    index = (index % count + count) % count;
    if (index == m_active_tab) {
        return;
    }
    m_modules[m_active_tab]->OnLeave(m_svc);
    m_active_tab = index;
    m_modules[m_active_tab]->OnEnter(m_svc);
}

Rect Shell::ContentArea() const {
    return Rect{
        theme::PAD_X,
        theme::TOP_BAR_H + theme::PAD_Y,
        theme::SCREEN_W - theme::PAD_X * 2.0f,
        theme::SCREEN_H - theme::TOP_BAR_H - theme::FOOTER_H - theme::PAD_Y * 2.0f
    };
}

void Shell::UpdateStatusCache() {
    const u64 now = armTicksToNs(armGetSystemTick());
    if (now < m_next_status_poll_ns) {
        return;
    }
    m_next_status_poll_ns = now + 5'000'000'000ULL;

    psmGetBatteryChargePercentage(&m_battery_pct);
    std::snprintf(m_battery_str, sizeof(m_battery_str), "%u%%", m_battery_pct);

    const std::time_t t = std::time(nullptr);
    if (const auto* tm = std::localtime(&t)) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%02d:%02d", tm->tm_hour, tm->tm_min);
        m_clock_str = buf;
    }

    if (!m_progress) {
        m_svc.storage.RefreshSpace();
    }
    const std::string sd_str = sphaira::utils::formatSizeStorage(static_cast<u64>(std::max<s64>(0, m_svc.storage.SdFree())));
    const std::string nand_str = sphaira::utils::formatSizeStorage(static_cast<u64>(std::max<s64>(0, m_svc.storage.NandFree())));
    m_space_str = "SD " + sd_str + "  ·  NAND " + nand_str;
}

void Shell::Update(const InputState& in) {
    m_svc.DrainUiQueue();
    UpdateStatusCache();

    for (auto& m : m_modules) {
        m->TickBackground(m_svc);
    }

    const bool consumed = UpdateIdleScreen(in, armTicksToNs(armGetSystemTick()));
    if (m_progress) {
        m_pressed_footer_idx = -1;
        UpdateProgress(consumed ? InputState{} : in);
        return;
    }

    if (consumed) {
        m_pressed_footer_idx = -1;
        return;
    }

    if (m_modal) {
        m_pressed_footer_idx = -1;
        UpdateModal(in);
        return;
    }

    // Track finger press highlight on footer hints
    m_pressed_footer_idx = -1;
    if (in.touch_down) {
        for (size_t i = 0; i < m_footer_hits.size(); ++i) {
            if (m_footer_hits[i].rect.Contains(in.touch_x, in.touch_y)) {
                m_pressed_footer_idx = static_cast<int>(i);
                break;
            }
        }
    }

    // Global Plus -> Exit
    if (in.PressedOnce(HidNpadButton_Plus)) {
        m_svc.exit_requested = true;
        return;
    }

    // L / R switch top tabs
    if (in.PressedOnce(HidNpadButton_L)) {
        SwitchTab(m_active_tab - 1);
        return;
    }
    if (in.PressedOnce(HidNpadButton_R)) {
        SwitchTab(m_active_tab + 1);
        return;
    }

    // Touch tap on top tab bar
    if (in.touch_tap && in.touch_y < theme::TOP_BAR_H && !m_tab_rects.empty()) {
        if (m_previous_tab_rect.Contains(in.touch_x, in.touch_y)) {
            SwitchTab(m_active_tab - 1);
            return;
        }
        if (m_next_tab_rect.Contains(in.touch_x, in.touch_y)) {
            SwitchTab(m_active_tab + 1);
            return;
        }
        for (size_t i = 0; i < m_tab_rects.size(); ++i) {
            if (m_tab_rects[i].Contains(in.touch_x, in.touch_y)) {
                SwitchTab(static_cast<int>(i));
                return;
            }
        }
    }

    // Touch tap on bottom footer hints -> synthesize corresponding gamepad button
    if (in.touch_tap) {
        for (const auto& hit : m_footer_hits) {
            if (!hit.rect.Contains(in.touch_x, in.touch_y)) {
                continue;
            }
            if (hit.key == "L/R") {
                SwitchTab(m_active_tab + 1);
                return;
            }
            if (hit.key == "+") {
                m_svc.exit_requested = true;
                return;
            }
            u64 btn = 0;
            if (hit.key == "A")      btn = HidNpadButton_A;
            else if (hit.key == "B") btn = HidNpadButton_B;
            else if (hit.key == "X") btn = HidNpadButton_X;
            else if (hit.key == "Y") btn = HidNpadButton_Y;
            else if (hit.key == "-") btn = HidNpadButton_Minus;
            if (btn != 0 && !m_modules.empty()) {
                InputState synth{};
                synth.down = btn;
                synth.down_raw = btn;
                m_modules[m_active_tab]->Update(synth, ContentArea(), m_svc);
                return;
            }
        }
    }

    if (!m_modules.empty()) {
        m_modules[m_active_tab]->Update(in, ContentArea(), m_svc);
    }
}

void Shell::UpdateModal(const InputState& in) {
    if (!m_modal) {
        return;
    }
    const int n = static_cast<int>(m_modal->buttons.size());
    if (in.PressedOnce(HidNpadButton_B)) {
        m_modal.reset();
        return;
    }

    // Touch drag scrolling inside modal body when scrollable
    if (m_modal_max_scroll > 0.0f) {
        if (in.touch_down) {
            if (!m_modal_touch_scrolling && m_modal_body_rect.Contains(in.touch_x, in.touch_y)) {
                m_modal_touch_scrolling = true;
                m_modal_touch_last_y = in.touch_y;
            } else if (m_modal_touch_scrolling) {
                const float dy = in.touch_y - m_modal_touch_last_y;
                m_modal_touch_last_y = in.touch_y;
                m_modal_scroll_y = std::clamp(m_modal_scroll_y - dy, 0.0f, m_modal_max_scroll);
            }
        } else {
            m_modal_touch_scrolling = false;
        }

        constexpr float SCROLL_SPEED = 7.5f;
        const float page_step = std::max(80.0f, m_modal_body_rect.h * 0.8f);
        if (in.held & (HidNpadButton_Down | HidNpadButton_StickRDown)) {
            m_modal_scroll_y = std::min(m_modal_max_scroll, m_modal_scroll_y + SCROLL_SPEED);
        } else if (in.held & (HidNpadButton_Up | HidNpadButton_StickRUp)) {
            m_modal_scroll_y = std::max(0.0f, m_modal_scroll_y - SCROLL_SPEED);
        }
        if (in.Pressed(HidNpadButton_ZR)) {
            m_modal_scroll_y = std::min(m_modal_max_scroll, m_modal_scroll_y + page_step);
        } else if (in.Pressed(HidNpadButton_ZL)) {
            m_modal_scroll_y = std::max(0.0f, m_modal_scroll_y - page_step);
        }
    } else {
        m_modal_touch_scrolling = false;
    }

    if (n > 0) {
        const bool horiz_buttons = m_modal_wide && n == 2;
        if (horiz_buttons) {
            if (in.Pressed(HidNpadButton_Left)) {
                m_modal_sel = (m_modal_sel - 1 + n) % n;
            } else if (in.Pressed(HidNpadButton_Right)) {
                m_modal_sel = (m_modal_sel + 1) % n;
            }
        } else {
            if (in.Pressed(HidNpadButton_Up) || in.Pressed(HidNpadButton_Left)) {
                m_modal_sel = (m_modal_sel - 1 + n) % n;
            } else if (in.Pressed(HidNpadButton_Down) || in.Pressed(HidNpadButton_Right)) {
                m_modal_sel = (m_modal_sel + 1) % n;
            }
        }

        if (in.PressedOnce(HidNpadButton_A)) {
            auto cb = m_modal->buttons[m_modal_sel].on_click;
            m_modal.reset();
            if (cb) {
                cb();
            }
            return;
        } else if (in.touch_tap) {
            for (int i = 0; i < n && i < static_cast<int>(m_modal_btn_rects.size()); ++i) {
                if (m_modal_btn_rects[i].Contains(in.touch_x, in.touch_y)) {
                    auto cb = m_modal->buttons[i].on_click;
                    m_modal.reset();
                    if (cb) {
                        cb();
                    }
                    return;
                }
            }
        }
    }
}

void Shell::ResetIdleTimer(u64 now_ns) {
    m_idle_deadline_ns = now_ns + IDLE_SCREEN_DELAY_NS;
    m_idle_started_ns.reset();
}

bool Shell::UpdateIdleScreen(const InputState& in, u64 now_ns) {
    const bool active_input = in.held || in.down_raw || in.touch_down || in.touch_tap;
    if (m_idle_started_ns && active_input) {
        m_waiting_for_wake_release = true;
    }
    if (active_input || m_progress) {
        ResetIdleTimer(now_ns);
    }
    if (m_waiting_for_wake_release) {
        // Consume the wake gesture through its release, including the tap event.
        m_waiting_for_wake_release = active_input;
        return true;
    }
    if (!m_idle_started_ns && now_ns >= m_idle_deadline_ns) {
        m_idle_started_ns = now_ns;
    }
    return m_idle_started_ns.has_value();
}

void Shell::DrawIdleScreen(NVGcontext* vg, u64 elapsed_ns) {
    const float x = theme::SCREEN_W * 0.5f + 184.0f * std::sin(AnimationPhase(elapsed_ns, 53'000'000'000ULL));
    const float y = theme::SCREEN_H * 0.5f + 104.0f * std::sin(AnimationPhase(elapsed_ns, 41'000'000'000ULL));
    DrawRectFill(vg, 0, 0, theme::SCREEN_W, theme::SCREEN_H, nvgRGB(0, 0, 0));
    DrawText(vg, x, y, 76.0f, theme::TextMuted(), "nox", NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
}

void Shell::UpdateProgress(const InputState& in) {
    if (!m_progress) {
        return;
    }
    const auto snap = m_progress->GetSnapshot();
    if (snap.finished) {
        auto pbox = std::move(m_progress);
        pbox->FinishOnUiThread();
        m_svc.storage.RefreshSpace();
        m_next_status_poll_ns = 0; // refresh cached SD/NAND string immediately
        return;
    }
    if (in.PressedOnce(HidNpadButton_B) ||
        (in.touch_tap && m_progress_cancel_rect.w > 0 && m_progress_cancel_rect.Contains(in.touch_x, in.touch_y))) {
        m_progress->RequestExit();
    }
}

void Shell::Draw(NVGcontext* vg) {
    FocusRingBeginFrame();
    const u64 now_ns = armTicksToNs(armGetSystemTick());
    if (m_idle_started_ns) {
        DrawIdleScreen(vg, now_ns - *m_idle_started_ns);
        return;
    }

    const u64 progress_elapsed_ns = now_ns - m_progress_started_ns;
    if (m_progress && progress_elapsed_ns >= PROGRESS_SCREEN_DELAY_NS) {
        DrawProgress(vg, progress_elapsed_ns);
        return;
    }

    DrawTopBar(vg);

    if (!m_modules.empty()) {
        nvgSave(vg);
        nvgScissor(vg, 0, theme::TOP_BAR_H, theme::SCREEN_W, theme::SCREEN_H - theme::TOP_BAR_H - theme::FOOTER_H);
        m_modules[m_active_tab]->Draw(vg, ContentArea(), m_svc);
        nvgRestore(vg);
    }

    DrawFooter(vg);
    DrawToast(vg);

    if (m_modal) {
        DrawModal(vg);
    }
    if (m_progress) {
        DrawProgress(vg, progress_elapsed_ns);
    }
}

void Shell::DrawTopBar(NVGcontext* vg) {
    DrawRectFill(vg, 0, 0, theme::SCREEN_W, theme::TOP_BAR_H, theme::BarBg());
    DrawLine(vg, 0, theme::TOP_BAR_H - 0.5f, theme::SCREEN_W, theme::TOP_BAR_H - 0.5f, 1.0f, theme::Divider());
    const float status_left = DrawTopStatus(vg);
    if (m_modules.empty()) {
        return;
    }

    const Language cur_lang = i18n::GetLanguage();
    bool layout_dirty = !m_tab_layout_valid || m_cached_lang != cur_lang || m_tab_labels.size() != m_modules.size();
    if (!layout_dirty) {
        for (size_t i = 0; i < m_modules.size(); ++i) {
            const std::string ov = m_modules[i]->TabTitleOverride(m_svc);
            const char* wanted = ov.empty() ? i18n::Tr(m_modules[i]->TitleKey()) : ov.c_str();
            if (m_tab_labels[i] != wanted) {
                layout_dirty = true;
                break;
            }
        }
    }

    if (layout_dirty) {
        m_cached_lang = cur_lang;
        m_tab_layout_valid = true;
        LayoutTopTabs(status_left);
    }

    const float center_y = theme::TOP_BAR_H * 0.5f;
    constexpr int CENTER = NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE;
    DrawText(vg, m_previous_tab_rect.x + m_previous_tab_rect.w * 0.5f, center_y, SHOULDER_TEXT_SIZE,
             theme::TextMuted(), "L", CENTER, TAB_FONT);
    for (int i = 0; i < static_cast<int>(m_tab_rects.size()); ++i) {
        const Rect& r = m_tab_rects[i];
        const bool active = i == m_active_tab;
        DrawTextTruncated(vg, r.x + r.w * 0.5f, center_y, r.w - 2.0f * TAB_TEXT_INSET, TAB_TEXT_SIZE,
                          active ? theme::Text() : theme::TextTab(), m_tab_labels[i], CENTER,
                          active ? TextFont::NavigationEmphasis : TAB_FONT);
    }
    DrawText(vg, m_next_tab_rect.x + m_next_tab_rect.w * 0.5f, center_y, SHOULDER_TEXT_SIZE,
             theme::TextMuted(), "R", CENTER, TAB_FONT);
}

void Shell::LayoutTopTabs(float status_left) {
    constexpr float SHOULDER_W = 44.0f;
    constexpr float TAB_GAP = 4.0f;
    constexpr float TAB_W = 100.0f;
    constexpr float STATUS_GAP = 16.0f;
    const float center_x = theme::SCREEN_W * 0.5f;
    const float tab_count = static_cast<float>(m_modules.size());
    const float fixed_w = 2.0f * SHOULDER_W + TAB_GAP * (tab_count + 1.0f);
    const float max_tabs_w = std::max(0.0f, 2.0f * (status_left - STATUS_GAP - center_x) - fixed_w);
    const float tab_w = std::min(TAB_W, max_tabs_w / tab_count);
    const float start_x = center_x - (fixed_w + tab_count * tab_w) * 0.5f;
    m_previous_tab_rect = {start_x, 0.0f, SHOULDER_W, theme::TOP_BAR_H};
    float tab_x = start_x + SHOULDER_W + TAB_GAP;

    m_tab_rects.clear();
    m_tab_labels.clear();
    for (const auto& module : m_modules) {
        std::string title = module->TabTitleOverride(m_svc);
        if (title.empty()) {
            title = i18n::Tr(module->TitleKey());
        }
        m_tab_rects.push_back({tab_x, 0.0f, tab_w, theme::TOP_BAR_H});
        m_tab_labels.push_back(std::move(title));
        tab_x += tab_w + TAB_GAP;
    }
    m_next_tab_rect = {tab_x, 0.0f, SHOULDER_W, theme::TOP_BAR_H};
}

float Shell::DrawTopStatus(NVGcontext* vg) {
    float rx = theme::SCREEN_W - theme::PAD_X;
    DrawText(vg, rx, theme::TOP_BAR_H * 0.5f, 16.0f, theme::TextTab(), m_battery_str, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
    rx -= 58.0f;

    DrawText(vg, rx, theme::TOP_BAR_H * 0.5f, 16.0f, theme::TextTab(), m_clock_str.c_str(), NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
    rx -= 68.0f;

    const char* mode_lbl = m_svc.is_application ? nox::i18n::Tr("Full RAM") : nox::i18n::Tr("Applet");
    nvgFontSize(vg, 14.0f);
    const float mw = nvgTextBounds(vg, 0, 0, mode_lbl, nullptr, nullptr) + 18.0f;
    const Rect mr{rx - mw, (theme::TOP_BAR_H - 24.0f) * 0.5f, mw, 24.0f};
    DrawRectFill(vg, mr.x, mr.y, mr.w, mr.h, m_svc.is_application ? theme::ModalBg() : theme::AmberBg());
    DrawRectStroke(vg, mr.x, mr.y, mr.w, mr.h, 1.0f, m_svc.is_application ? theme::BorderStrong() : theme::AmberBorder());
    DrawText(vg, mr.x + mr.w * 0.5f, mr.y + mr.h * 0.5f, 14.0f,
             m_svc.is_application ? theme::TextTab() : theme::Amber(), mode_lbl,
             NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    return mr.x;
}

void Shell::DrawFooter(NVGcontext* vg) {
    const float fy = theme::SCREEN_H - theme::FOOTER_H;
    DrawRectFill(vg, 0, fy, theme::SCREEN_W, theme::FOOTER_H, theme::BarBg());
    DrawLine(vg, 0, fy + 0.5f, theme::SCREEN_W, fy + 0.5f, 1.0f, theme::Divider());

    const float cy = fy + theme::FOOTER_H * 0.5f;
    float hx = theme::PAD_X;
    m_footer_hits.clear();

    if (!m_modules.empty()) {
        const auto hints = m_modules[m_active_tab]->GetHints(m_svc);
        BindTextFont(vg);
        nvgFontSize(vg, 14.0f);
        char key_buf[32];
        for (size_t i = 0; i < hints.size(); ++i) {
            const auto& h = hints[i];
            std::snprintf(key_buf, sizeof(key_buf), "[%s]", h.key.c_str());
            const float kw = nvgTextBounds(vg, 0, 0, key_buf, nullptr, nullptr);
            const float lw = nvgTextBounds(vg, 0, 0, h.label.c_str(), nullptr, nullptr);
            const float item_start = hx;
            const float item_w = kw + 6.0f + lw;

            // Generous touch hitbox (40px tall) while keeping footer visually compact (30px)
            m_footer_hits.push_back(FooterHit{
                Rect{item_start - 8.0f, fy - 10.0f, item_w + 16.0f, theme::FOOTER_H + 10.0f},
                h.key
            });

            const bool pressed = (static_cast<int>(i) == m_pressed_footer_idx);
            if (pressed) {
                DrawRectFill(vg, item_start - 6.0f, fy + 1.0f, item_w + 12.0f, theme::FOOTER_H - 1.0f, theme::AccentBg());
            }

            DrawText(vg, hx, cy, 14.0f, pressed ? theme::Accent() : theme::Text(), key_buf, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
            hx += kw + 6.0f;
            DrawText(vg, hx, cy, 14.0f, pressed ? theme::Accent() : theme::TextMuted(), h.label.c_str(), NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
            hx += lw + 20.0f;
        }
    }

    // Right: cached SD & NAND free space string (updated every 5s or after transfers)
    DrawText(vg, theme::SCREEN_W - theme::PAD_X, cy, 14.0f, theme::TextTab(), m_space_str.c_str(), NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
}

void Shell::DrawModal(NVGcontext* vg) {
    if (!m_modal) {
        return;
    }
    DrawRectFill(vg, 0, 0, theme::SCREEN_W, theme::SCREEN_H, theme::Scrim());

    const int n = static_cast<int>(m_modal->buttons.size());
    const float btn_h = 44.0f;
    const float btn_gap = 10.0f;

    BindTextFont(vg);
    nvgFontSize(vg, 15.5f);
    nvgTextLineHeight(vg, 1.35f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);

    // Measure body height to decide between compact modal and wide scrollable changelog modal
    float measured_h = 0.0f;
    float w = 560.0f;
    if (!m_modal->body.empty()) {
        float bounds[4] = {};
        nvgTextBoxBounds(vg, 0.0f, 0.0f, w - 48.0f, m_modal->body.c_str(), nullptr, bounds);
        measured_h = bounds[3] - bounds[1];
        if (measured_h > 96.0f) {
            w = 760.0f;
            nvgTextBoxBounds(vg, 0.0f, 0.0f, w - 64.0f, m_modal->body.c_str(), nullptr, bounds);
            measured_h = bounds[3] - bounds[1];
        }
    }

    m_modal_wide = (w > 600.0f);
    const bool horiz_buttons = m_modal_wide && n == 2;
    const float buttons_total_h = horiz_buttons ? (btn_h + btn_gap) : (n * (btn_h + btn_gap));

    const float max_body_h = 340.0f;
    const float body_h = m_modal->body.empty()
        ? 0.0f
        : std::clamp(measured_h + 14.0f, 54.0f, max_body_h);
    m_modal_max_scroll = m_modal->body.empty()
        ? 0.0f
        : std::max(0.0f, measured_h + 14.0f - body_h);
    m_modal_scroll_y = std::clamp(m_modal_scroll_y, 0.0f, m_modal_max_scroll);

    const float h = 76.0f + body_h + (m_modal->body.empty() ? 0.0f : 14.0f) + buttons_total_h + 18.0f;
    const float x = (theme::SCREEN_W - w) * 0.5f;
    const float y = (theme::SCREEN_H - h) * 0.5f;

    DrawRectFill(vg, x, y, w, h, theme::ModalBg());
    DrawRectStroke(vg, x, y, w, h, 2.0f, theme::Accent());

    DrawTextTruncated(vg, x + 24.0f, y + 34.0f, w - 48.0f, 22.0f, theme::Text(), m_modal->title);
    DrawLine(vg, x + 24.0f, y + 56.0f, x + w - 24.0f, y + 56.0f, 1.0f, theme::Divider());

    float cy = y + 70.0f;
    if (!m_modal->body.empty()) {
        const float text_w = m_modal_max_scroll > 1.0f ? (w - 64.0f) : (w - 48.0f);
        m_modal_body_rect = Rect{x + 24.0f, cy, text_w, body_h};

        nvgSave(vg);
        nvgScissor(vg, m_modal_body_rect.x, m_modal_body_rect.y, m_modal_body_rect.w, m_modal_body_rect.h);
        BindTextFont(vg);
        nvgFontSize(vg, 15.5f);
        nvgTextLineHeight(vg, 1.35f);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
        nvgFillColor(vg, theme::TextTab());
        nvgTextBox(vg, m_modal_body_rect.x, m_modal_body_rect.y + 2.0f - m_modal_scroll_y,
                   m_modal_body_rect.w, m_modal->body.c_str(), nullptr);
        nvgRestore(vg);

        if (m_modal_max_scroll > 1.0f) {
            const float sb_x = x + w - 20.0f;
            const float sb_y = m_modal_body_rect.y + 2.0f;
            const float sb_h = m_modal_body_rect.h - 4.0f;
            const float total_h = m_modal_body_rect.h + m_modal_max_scroll;
            const float thumb_h = std::max(28.0f, sb_h * (m_modal_body_rect.h / total_h));
            const float ratio = m_modal_scroll_y / m_modal_max_scroll;
            const float thumb_y = sb_y + ratio * (sb_h - thumb_h);

            DrawRectFill(vg, sb_x, sb_y, 4.0f, sb_h, theme::Divider());
            DrawRectFill(vg, sb_x, thumb_y, 4.0f, thumb_h, theme::Accent());
        }

        cy += body_h + 14.0f;
    } else {
        m_modal_body_rect = Rect{};
    }

    m_modal_btn_rects.clear();
    if (horiz_buttons) {
        const float bw = (w - 48.0f - 12.0f) * 0.5f;
        for (int i = 0; i < n; ++i) {
            const Rect br{x + 24.0f + i * (bw + 12.0f), cy, bw, btn_h};
            m_modal_btn_rects.push_back(br);
            const auto& b = m_modal->buttons[i];
            ButtonStyle st = ButtonStyle::Default;
            if (b.danger) st = ButtonStyle::Danger;
            else if (b.accent) st = ButtonStyle::Accent;
            DrawButton(vg, br, b.label.c_str(), st, i == m_modal_sel, 2);
        }
    } else {
        for (int i = 0; i < n; ++i) {
            const Rect br{x + 24.0f, cy, w - 48.0f, btn_h};
            m_modal_btn_rects.push_back(br);
            const auto& b = m_modal->buttons[i];
            ButtonStyle st = ButtonStyle::Default;
            if (b.danger) st = ButtonStyle::Danger;
            else if (b.accent) st = ButtonStyle::Accent;
            DrawButton(vg, br, b.label.c_str(), st, i == m_modal_sel, 2);
            cy += btn_h + btn_gap;
        }
    }
}

void Shell::DrawProgress(NVGcontext* vg, u64 elapsed_ns) {
    const auto snap = m_progress->GetSnapshot();
    const bool full_screen = elapsed_ns >= PROGRESS_SCREEN_DELAY_NS;
    const float w = full_screen ? 680.0f : 620.0f;
    const float h = 230.0f;
    const float x = (theme::SCREEN_W - w) * 0.5f;
    const float y = (theme::SCREEN_H - h) * 0.5f + (full_screen ? 44.0f : 0.0f);

    if (full_screen) {
        DrawRectFill(vg, 0, 0, theme::SCREEN_W, theme::SCREEN_H, theme::Bg());
        DrawText(vg, theme::SCREEN_W * 0.5f, y - 80.0f, 76.0f, theme::Text(), "nox", NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    } else {
        DrawRectFill(vg, 0, 0, theme::SCREEN_W, theme::SCREEN_H, theme::Scrim());
        DrawRectFill(vg, x, y, w, h, theme::ModalBg());
        DrawRectStroke(vg, x, y, w, h, 2.0f, theme::Accent());
    }

    DrawTextTruncated(vg, x + 24.0f, y + 34.0f, w - 48.0f, 22.0f, theme::Text(), snap.action);
    DrawTextTruncated(vg, x + 24.0f, y + 66.0f, w - 48.0f, 16.0f, theme::TextTab(), snap.title);
    DrawTextTruncated(vg, x + 24.0f, y + 96.0f, w - 48.0f, 15.0f, theme::TextMuted(), snap.transfer);

    const float bar_x = x + 24.0f;
    const float bar_y = y + 122.0f;
    const float bar_w = w - 48.0f;
    constexpr float BAR_H = 8.0f;
    char left_buf[64];
    const char* progress_text = i18n::Tr("Working...");
    if (snap.size > 0) {
        const float ratio = std::clamp(static_cast<float>(snap.offset) / static_cast<float>(snap.size), 0.0f, 1.0f);
        DrawProgressBar(vg, bar_x, bar_y, bar_w, BAR_H, ratio);
        std::snprintf(left_buf, sizeof(left_buf), "%d%%", static_cast<int>(ratio * 100.0f));
        progress_text = left_buf;
    } else {
        DrawProgressBar(vg, bar_x, bar_y, bar_w, BAR_H, 0.0f);
        const float segment_w = bar_w * 0.18f;
        const float travel = (1.0f - std::cos(AnimationPhase(elapsed_ns, 2'200'000'000ULL))) * 0.5f;
        DrawRectFill(vg, bar_x + (bar_w - segment_w) * travel, bar_y, segment_w, BAR_H, theme::Accent());
    }
    DrawText(vg, x + 24.0f, y + 148.0f, 15.0f, theme::Accent(), progress_text, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);

    std::string right_str;
    if (snap.speed > 0) {
        right_str = sphaira::utils::formatSizeStorage(static_cast<u64>(snap.speed)) + "/s";
        if (snap.size - snap.offset >= snap.speed) { // no flicker of 00:00 on small files
            right_str += "  ·  ETA " + sphaira::ui::ProgressBox::FormatEta(snap.size - snap.offset, snap.speed);
        }
    }
    DrawText(vg, x + w - 24.0f, y + 148.0f, 15.0f, theme::TextMuted(), right_str.c_str(), NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);

    m_progress_cancel_rect = Rect{x + w - 164.0f, y + h - 54.0f, 140.0f, 36.0f};
    if (!snap.overall.empty()) {
        DrawTextTruncated(vg, x + 24.0f, y + h - 36.0f, w - 212.0f, 15.0f, theme::TextTab(), snap.overall);
    }
    DrawButton(vg, m_progress_cancel_rect, nox::i18n::Get("Cancel").c_str(), ButtonStyle::Danger, true, 3);
}

void Shell::DrawToast(NVGcontext* vg) {
    const u64 now = armTicksToNs(armGetSystemTick());
    if (m_toast_text.empty() || now >= m_toast_until_ns) {
        return;
    }
    BindTextFont(vg);
    nvgFontSize(vg, 16.0f);
    const float tw = nvgTextBounds(vg, 0, 0, m_toast_text.c_str(), nullptr, nullptr);
    const float bw = std::min(560.0f, tw + 32.0f);
    const float bh = 36.0f;
    const float bx = theme::SCREEN_W - theme::PAD_X - bw;
    const float by = theme::SCREEN_H - theme::FOOTER_H - bh - 12.0f;

    DrawRectFill(vg, bx, by, bw, bh, theme::CardBg());
    DrawRectStroke(vg, bx, by, bw, bh, 2.0f, theme::Accent());
    DrawTextTruncated(vg, bx + 16.0f, by + bh * 0.5f, bw - 32.0f, 16.0f, theme::Text(), m_toast_text);
}

} // namespace nox::ui

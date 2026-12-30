#pragma once

#include "core/services.hpp"
#include "features/module.hpp"
#include "ui/input.hpp"
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct NVGcontext;

namespace nox::ui {

class Shell {
public:
    explicit Shell(Services& svc);

    void RegisterModule(std::unique_ptr<FeatureModule> mod);
    void StartAllModules();
    void ShutdownAllModules();

    void ShowToast(const std::string& msg);
    void OpenModal(ModalRequest req);
    void RunProgress(std::unique_ptr<sphaira::ui::ProgressBox> pbox);
    bool HasActiveProgress() const { return m_progress != nullptr; }

    void SwitchTab(int index);
    void Update(const InputState& in);
    void Draw(NVGcontext* vg);

private:
    Rect ContentArea() const;
    void UpdateStatusCache();
    void UpdateModal(const InputState& in);
    void DrawModal(NVGcontext* vg);
    void ResetIdleTimer(u64 now_ns);
    bool UpdateIdleScreen(const InputState& in, u64 now_ns);
    void DrawIdleScreen(NVGcontext* vg, u64 elapsed_ns);
    void UpdateProgress(const InputState& in);
    void DrawProgress(NVGcontext* vg, u64 elapsed_ns);
    void DrawTopBar(NVGcontext* vg);
    float DrawTopStatus(NVGcontext* vg);
    void LayoutTopTabs(float status_left);
    void DrawFooter(NVGcontext* vg);
    void DrawToast(NVGcontext* vg);

    Services& m_svc;
    std::vector<std::unique_ptr<FeatureModule>> m_modules{};
    int m_active_tab{0};

    std::optional<ModalRequest> m_modal{};
    int m_modal_sel{0};
    std::vector<Rect> m_modal_btn_rects{};
    Rect m_modal_body_rect{};
    float m_modal_scroll_y{0.0f};
    float m_modal_max_scroll{0.0f};
    bool m_modal_wide{false};
    bool m_modal_touch_scrolling{false};
    float m_modal_touch_last_y{0.0f};

    std::unique_ptr<sphaira::ui::ProgressBox> m_progress{};
    Rect m_progress_cancel_rect{};
    u64 m_progress_started_ns{0};

    u64 m_idle_deadline_ns{0};
    std::optional<u64> m_idle_started_ns{};
    bool m_waiting_for_wake_release{false};

    std::string m_toast_text{};
    u64 m_toast_until_ns{0};

    // Cached header/footer info (polled every ~5s so main loop stays 60fps with zero per-frame allocs)
    u64 m_next_status_poll_ns{0};
    u32 m_battery_pct{100};
    char m_battery_str[16]{"100%"};
    std::string m_clock_str{"--:--"};
    std::string m_space_str{"SD --  ·  NAND --"};
    Language m_cached_lang{Language::English};
    bool m_tab_layout_valid{false};
    struct FooterHit {
        Rect rect{};
        std::string key{};
    };

    Rect m_previous_tab_rect{};
    Rect m_next_tab_rect{};
    std::vector<Rect> m_tab_rects{};
    std::vector<std::string> m_tab_labels{};
    std::vector<FooterHit> m_footer_hits{};
    int m_pressed_footer_idx{-1};
};

} // namespace nox::ui

#pragma once

#include "features/module.hpp"
#include "nro.hpp"
#include <string>
#include <vector>

namespace nox::features {

class AppsModule final : public FeatureModule {
public:
    const char* Id() const override { return "apps"; }
    const char* TitleKey() const override { return "Apps"; }
    std::string TabTitleOverride(const Services& svc) const override;

    void OnAppStart(Services& svc) override;
    void OnAppShutdown(Services& svc) override;
    void OnEnter(Services& svc) override;
    void TickBackground(Services& svc) override;

    void RequestRescan();

    void Update(const ui::InputState& in, const Rect& area, Services& svc) override;
    void Draw(NVGcontext* vg, const Rect& area, Services& svc) override;
    std::vector<HintItem> GetHints(const Services& svc) const override;

private:
    struct AppItem {
        sphaira::NroEntry entry{};
        std::string norm_path{};
        int nvg_image{0};
        bool icon_tried{false};
        std::string fallback_code{};
    };

    enum class SlotKind {
        Back,
        Folder,
        App,
    };

    struct Slot {
        SlotKind kind{SlotKind::App};
        int app_index{-1};
        std::string folder_name{};
        std::string count_str{};
    };

    struct CardHit {
        Rect rect;
        int slot_index;
    };

    void Scan(Services& svc);
    void RebuildView(const Services& svc);
    void KeepSelectionVisible(int columns);
    void FreeIcons(NVGcontext* vg);
    void TrimIconCache(NVGcontext* vg, int first_visible, int end_visible);
    void EnsureIconLoaded(NVGcontext* vg, AppItem& item);

    void ActivateSlot(Services& svc, int slot_idx);
    void CloseFolder(const Services& svc);
    void LaunchApp(Services& svc, int app_idx);
    void PromptCreateFolder(Services& svc, const std::string& auto_move_path = {});
    void OpenFolderModal(Services& svc, const std::string& folder_name);
    void OpenAppModal(Services& svc, int app_idx);
    void OpenMoveToFolderModal(Services& svc, int app_idx);
    void PromptForwarderStorage(Services& svc, const AppItem& item, sphaira::CpuCoreMode cores);

    std::vector<AppItem> m_all_apps{};
    std::vector<Slot> m_slots{};
    std::string m_open_folder{};
    int m_selected{0};
    int m_scroll_row{0};
    int m_root_selected{0};
    int m_root_scroll_row{0};
    bool m_needs_scan{true};
    std::vector<CardHit> m_card_hits{};
};

} // namespace nox::features

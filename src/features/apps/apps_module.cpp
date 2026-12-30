#include "features/apps/apps_module.hpp"
#include "core/i18n.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"
#include "fs.hpp"
#include "swkbd.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <strings.h>

namespace nox::features {
namespace {

std::string MakeFallbackCode(const std::string& name) {
    std::string out;
    bool take_next = true;
    for (char c : name) {
        if (std::isalnum(static_cast<unsigned char>(c))) {
            if (take_next) {
                out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
                take_next = false;
                if (out.size() == 2) {
                    return out;
                }
            }
        } else {
            take_next = true;
        }
    }
    if (out.size() < 2) {
        out.clear();
        for (char c : name) {
            if (std::isalnum(static_cast<unsigned char>(c))) {
                out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
                if (out.size() == 2) break;
            }
        }
    }
    return out.empty() ? "HB" : out;
}

// Crisp cyan vector folder outline centered inside square art + quiet count in top-right corner.
void DrawFolderArt(NVGcontext* vg, float ax, float ay, float art_size, const char* count_str) {
    ui::DrawRectFill(vg, ax, ay, art_size, art_size, theme::ArtBg());

    // Quiet count in top-right corner (no badge, no box)
    ui::DrawText(vg, ax + art_size - 16.0f, ay + 14.0f, 16.0f,
                 nvgRGB(0xA4, 0xA4, 0xA4), count_str, NVG_ALIGN_RIGHT | NVG_ALIGN_TOP);

    // Classic angled-tab folder outline strictly in Hekate cyan (#1BD7C4)
    const float fw = 88.0f;
    const float fh = 64.0f;
    const float fx = ax + (art_size - fw) * 0.5f;
    const float fy = ay + (art_size - fh) * 0.5f;

    nvgBeginPath(vg);
    nvgMoveTo(vg, fx, fy);
    nvgLineTo(vg, fx + fw * 0.36f, fy);
    nvgLineTo(vg, fx + fw * 0.49f, fy + fh * 0.19f);
    nvgLineTo(vg, fx + fw,         fy + fh * 0.19f);
    nvgLineTo(vg, fx + fw,         fy + fh);
    nvgLineTo(vg, fx,              fy + fh);
    nvgClosePath(vg);
    nvgLineJoin(vg, NVG_MITER);
    nvgStrokeWidth(vg, 3.0f);
    nvgStrokeColor(vg, theme::Accent());
    nvgStroke(vg);
}

void DrawBackArt(NVGcontext* vg, float ax, float ay, float art_size) {
    ui::DrawRectFill(vg, ax, ay, art_size, art_size, theme::ArtBg());

    // Crisp geometric left arrow in Hekate cyan
    const float cx = ax + art_size * 0.5f;
    const float cy = ay + art_size * 0.5f;
    const float half = 24.0f;
    const float head = 14.0f;

    nvgBeginPath(vg);
    nvgMoveTo(vg, cx + half, cy);
    nvgLineTo(vg, cx - half, cy);
    nvgMoveTo(vg, cx - half + head, cy - head);
    nvgLineTo(vg, cx - half, cy);
    nvgLineTo(vg, cx - half + head, cy + head);
    nvgLineJoin(vg, NVG_MITER);
    nvgLineCap(vg, NVG_SQUARE);
    nvgStrokeWidth(vg, 3.0f);
    nvgStrokeColor(vg, theme::Accent());
    nvgStroke(vg);
}

} // namespace

std::string AppsModule::TabTitleOverride(const Services& /*svc*/) const {
    if (m_open_folder.empty()) {
        return {};
    }
    return std::string{i18n::Tr("Apps")} + " / " + m_open_folder;
}

void AppsModule::OnAppStart(Services& /*svc*/) {
    m_needs_scan = true;
}

void AppsModule::OnAppShutdown(Services& svc) {
    FreeIcons(svc.vg);
}

void AppsModule::OnEnter(Services& svc) {
    if (m_needs_scan) {
        Scan(svc);
        m_needs_scan = false;
    }
}

void AppsModule::TickBackground(Services& svc) {
    if (m_needs_scan && svc.vg && !svc.has_active_progress()) {
        Scan(svc);
        m_needs_scan = false;
    }
}

void AppsModule::RequestRescan() {
    m_needs_scan = true;
}

void AppsModule::FreeIcons(NVGcontext* vg) {
    if (vg) {
        for (auto& item : m_all_apps) {
            if (item.nvg_image > 0) {
                nvgDeleteImage(vg, item.nvg_image);
                item.nvg_image = 0;
            }
        }
    }
    m_all_apps.clear();
    m_slots.clear();
}

void AppsModule::Scan(Services& svc) {
    FreeIcons(svc.vg);

    std::vector<sphaira::NroEntry> raw;
    sphaira::nro_scan("/switch", raw, true, false);

    const std::string self_path = sphaira::nro_normalise_path(svc.exe_path.toString());

    for (auto& e : raw) {
        const std::string norm = sphaira::nro_normalise_path(e.path.toString());
        if (!strcasecmp(norm.c_str(), self_path.c_str()) || !strcasecmp(e.GetName(), "Nox")) {
            continue;
        }
        AppItem item{};
        item.entry = std::move(e);
        item.norm_path = norm;
        item.fallback_code = MakeFallbackCode(item.entry.GetName());
        m_all_apps.push_back(std::move(item));
    }

    std::sort(m_all_apps.begin(), m_all_apps.end(), [](const AppItem& a, const AppItem& b) {
        return strcasecmp(a.entry.GetName(), b.entry.GetName()) < 0;
    });

    RebuildView(svc);
}

void AppsModule::RebuildView(const Services& svc) {
    m_slots.clear();

    if (!m_open_folder.empty() && !svc.groups.HasFolder(m_open_folder)) {
        m_open_folder.clear();
    }

    if (m_open_folder.empty()) {
        // Root view: virtual folders first, then ungrouped apps
        for (const auto& folder : svc.groups.Folders()) {
            int present_count = 0;
            for (const auto& app : m_all_apps) {
                if (strcasecmp(svc.groups.FindFolderOfApp(app.norm_path).c_str(), folder.name.c_str()) == 0) {
                    ++present_count;
                }
            }
            Slot s{};
            s.kind = SlotKind::Folder;
            s.folder_name = folder.name;
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%d", present_count);
            s.count_str = buf;
            m_slots.push_back(std::move(s));
        }

        for (int i = 0; i < static_cast<int>(m_all_apps.size()); ++i) {
            if (svc.groups.FindFolderOfApp(m_all_apps[i].norm_path).empty()) {
                Slot s{};
                s.kind = SlotKind::App;
                s.app_index = i;
                m_slots.push_back(std::move(s));
            }
        }
    } else {
        // Folder view: Back card first, then all apps assigned to this folder
        Slot back{};
        back.kind = SlotKind::Back;
        m_slots.push_back(std::move(back));

        for (int i = 0; i < static_cast<int>(m_all_apps.size()); ++i) {
            const std::string assigned = svc.groups.FindFolderOfApp(m_all_apps[i].norm_path);
            if (!assigned.empty() && strcasecmp(assigned.c_str(), m_open_folder.c_str()) == 0) {
                Slot s{};
                s.kind = SlotKind::App;
                s.app_index = i;
                m_slots.push_back(std::move(s));
            }
        }
    }

    const int n = static_cast<int>(m_slots.size());
    if (m_selected >= n) {
        m_selected = std::max(0, n - 1);
    }
    const int max_scroll = std::max(0, ((n + COLS - 1) / COLS) - VISIBLE_ROWS);
    m_scroll_row = std::clamp(m_scroll_row, 0, max_scroll);
}

void AppsModule::EnsureIconLoaded(NVGcontext* vg, AppItem& item) {
    if (!vg || item.icon_tried) {
        return;
    }
    item.icon_tried = true;
    if (item.entry.icon_size == 0) {
        return;
    }
    const auto bytes = sphaira::nro_get_icon(item.entry.path, item.entry.icon_size, item.entry.icon_offset);
    if (!bytes.empty()) {
        item.nvg_image = nvgCreateImageMem(vg, 0, const_cast<unsigned char*>(bytes.data()), static_cast<int>(bytes.size()));
    }
}

void AppsModule::CloseFolder(const Services& svc) {
    if (m_open_folder.empty()) return;
    m_open_folder.clear();
    m_selected = m_root_selected;
    m_scroll_row = m_root_scroll_row;
    RebuildView(svc);
}

void AppsModule::LaunchApp(Services& svc, int app_idx) {
    if (app_idx < 0 || app_idx >= static_cast<int>(m_all_apps.size())) {
        return;
    }
    const auto& entry = m_all_apps[app_idx].entry;
    const std::string path = entry.path.toString();
    const bool wants_4 = svc.settings.WantsFourCores(path);
    const auto mode = wants_4 ? sphaira::CpuCoreMode::Four : sphaira::CpuCoreMode::Three;

    if (wants_4 && !svc.can_set_cpu_cores && !entry.is_32bit) {
        svc.toast(i18n::Get("4-core launch requires Nox Forwarder"));
    }
    svc.launch_nro(path, mode);
}

void AppsModule::ActivateSlot(Services& svc, int slot_idx) {
    if (slot_idx < 0 || slot_idx >= static_cast<int>(m_slots.size())) {
        return;
    }
    const auto slot = m_slots[slot_idx];
    switch (slot.kind) {
        case SlotKind::Back:
            CloseFolder(svc);
            break;
        case SlotKind::Folder:
            m_root_selected = m_selected;
            m_root_scroll_row = m_scroll_row;
            m_open_folder = slot.folder_name;
            m_selected = 0;
            m_scroll_row = 0;
            RebuildView(svc);
            break;
        case SlotKind::App:
            LaunchApp(svc, slot.app_index);
            break;
    }
}

void AppsModule::PromptCreateFolder(Services& svc, const std::string& auto_move_path) {
    std::string name;
    if (R_FAILED(sphaira::swkbd::ShowText(name, i18n::Tr("New Folder"), i18n::Tr("Folder name"), "", 1, 48))) {
        return;
    }
    if (!svc.groups.CreateFolder(name)) {
        svc.toast(i18n::Get("Folder already exists"));
        return;
    }
    if (!auto_move_path.empty()) {
        svc.groups.MoveAppToFolder(auto_move_path, name);
        svc.toast(i18n::Get("Moved to folder") + ": " + name);
    } else {
        svc.toast(i18n::Get("Folder created") + ": " + name);
    }
    RebuildView(svc);
}

void AppsModule::OpenFolderModal(Services& svc, const std::string& folder_name) {
    ModalRequest req;
    req.title = folder_name;
    req.body = "/config/nox/groups.json";
    req.default_index = 0;

    req.buttons.push_back({i18n::Get("Open Folder"), true, false, [this, &svc, folder_name]() {
        m_root_selected = m_selected;
        m_root_scroll_row = m_scroll_row;
        m_open_folder = folder_name;
        m_selected = 0;
        m_scroll_row = 0;
        RebuildView(svc);
    }});
    req.buttons.push_back({i18n::Get("Rename Folder"), false, false, [this, &svc, folder_name]() {
        std::string new_name;
        if (R_SUCCEEDED(sphaira::swkbd::ShowText(new_name, i18n::Tr("Rename Folder"), i18n::Tr("Folder name"), folder_name.c_str(), 1, 48))) {
            if (svc.groups.RenameFolder(folder_name, new_name)) {
                if (strcasecmp(m_open_folder.c_str(), folder_name.c_str()) == 0) {
                    m_open_folder = new_name;
                }
                RebuildView(svc);
                svc.toast(i18n::Get("Folder renamed"));
            } else {
                svc.toast(i18n::Get("Folder already exists"));
            }
        }
    }});
    req.buttons.push_back({i18n::Get("Delete Folder"), false, true, [this, &svc, folder_name]() {
        ModalRequest confirm;
        confirm.title = i18n::Get("Delete Folder") + " — " + folder_name;
        confirm.body = i18n::Get("Delete this folder? Apps inside will stay in Apps.");
        confirm.default_index = 1;
        confirm.buttons.push_back({i18n::Get("Delete"), false, true, [this, &svc, folder_name]() {
            svc.groups.DeleteFolder(folder_name);
            if (strcasecmp(m_open_folder.c_str(), folder_name.c_str()) == 0) {
                m_open_folder.clear();
            }
            RebuildView(svc);
            svc.toast(i18n::Get("Folder deleted"));
        }});
        confirm.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
        svc.open_modal(std::move(confirm));
    }});
    req.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
    svc.open_modal(std::move(req));
}

void AppsModule::OpenMoveToFolderModal(Services& svc, int app_idx) {
    if (app_idx < 0 || app_idx >= static_cast<int>(m_all_apps.size())) return;
    const std::string app_name = m_all_apps[app_idx].entry.GetName();
    const std::string norm_path = m_all_apps[app_idx].norm_path;
    const std::string cur_folder = svc.groups.FindFolderOfApp(norm_path);

    ModalRequest req;
    req.title = i18n::Get("Move to Folder");
    req.body = app_name;
    req.default_index = 0;

    for (const auto& f : svc.groups.Folders()) {
        const bool is_cur = !cur_folder.empty() && strcasecmp(cur_folder.c_str(), f.name.c_str()) == 0;
        const std::string fname = f.name;
        req.buttons.push_back({is_cur ? ("[" + fname + "]") : fname, is_cur, false, [this, &svc, norm_path, fname]() {
            svc.groups.MoveAppToFolder(norm_path, fname);
            RebuildView(svc);
            svc.toast(i18n::Get("Moved to folder") + ": " + fname);
        }});
    }

    req.buttons.push_back({i18n::Get("+ New Folder"), svc.groups.Folders().empty(), false, [this, &svc, norm_path]() {
        PromptCreateFolder(svc, norm_path);
    }});

    if (!cur_folder.empty()) {
        req.buttons.push_back({i18n::Get("Remove from Folder"), false, true, [this, &svc, norm_path]() {
            svc.groups.RemoveAppFromFolders(norm_path);
            RebuildView(svc);
            svc.toast(i18n::Get("Removed from folder"));
        }});
    }

    req.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
    svc.open_modal(std::move(req));
}

void AppsModule::PromptForwarderStorage(Services& svc, const AppItem& item, sphaira::CpuCoreMode cores) {
    const std::string path = item.entry.path.toString();
    ModalRequest req;
    req.title = i18n::Get("Create Forwarder") + " — " + item.entry.GetName();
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

void AppsModule::OpenAppModal(Services& svc, int app_idx) {
    if (app_idx < 0 || app_idx >= static_cast<int>(m_all_apps.size())) {
        return;
    }
    const auto item = m_all_apps[app_idx];
    const std::string path = item.entry.path.toString();
    const std::string norm_path = item.norm_path;
    const bool is_4 = svc.settings.WantsFourCores(path);
    const auto cores = is_4 ? sphaira::CpuCoreMode::Four : sphaira::CpuCoreMode::Three;

    ModalRequest req;
    req.title = std::string{item.entry.GetName()} + "  v" + item.entry.GetDisplayVersion();
    req.body = std::string{item.entry.GetAuthor()} + "  ·  " +
               (item.entry.is_32bit ? "32-bit (hbl32)" : "64-bit") + "  ·  " +
               (is_4 ? i18n::Get("4 Cores") : i18n::Get("3 Cores")) + "\n" + path;
    req.default_index = 0;

    req.buttons.push_back({i18n::Get("Launch"), true, false, [this, &svc, app_idx]() {
        LaunchApp(svc, app_idx);
    }});
    req.buttons.push_back({is_4 ? (i18n::Get("3 Cores") + " / [4 Cores]") : ("[3 Cores] / " + i18n::Get("4 Cores")),
        false, false, [this, &svc, app_idx, path]() {
            svc.settings.ToggleFourCores(path);
            OpenAppModal(svc, app_idx);
        }});
    req.buttons.push_back({i18n::Get("Move to Folder"), false, false, [this, &svc, app_idx]() {
        OpenMoveToFolderModal(svc, app_idx);
    }});
    req.buttons.push_back({i18n::Get("Create Forwarder"), false, false, [this, &svc, item, cores]() {
        PromptForwarderStorage(svc, item, cores);
    }});
    req.buttons.push_back({i18n::Get("Delete"), false, true, [this, &svc, path, norm_path]() {
        ModalRequest confirm;
        confirm.title = i18n::Get("Delete Homebrew");
        confirm.body = i18n::Get("Delete this .nro file from microSD?") + "\n" + path;
        confirm.default_index = 1;
        confirm.buttons.push_back({i18n::Get("Delete"), false, true, [this, &svc, path, norm_path]() {
            fs::FsNativeSd sd;
            sd.DeleteFile(path);
            sd.Commit();
            svc.groups.RemoveAppFromFolders(norm_path);
            Scan(svc);
            svc.storage.RefreshSpace();
        }});
        confirm.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
        svc.open_modal(std::move(confirm));
    }});
    req.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
    svc.open_modal(std::move(req));
}

void AppsModule::Update(const ui::InputState& in, const Rect& /*area*/, Services& svc) {
    if (in.PressedOnce(HidNpadButton_Minus)) {
        Scan(svc);
        svc.toast(i18n::Get("Refresh"));
        return;
    }
    if (in.PressedOnce(HidNpadButton_Y)) {
        PromptCreateFolder(svc);
        return;
    }
    if (in.PressedOnce(HidNpadButton_B) && !m_open_folder.empty()) {
        CloseFolder(svc);
        return;
    }

    const int n = static_cast<int>(m_slots.size());
    if (n == 0) {
        return;
    }

    if (in.Pressed(HidNpadButton_Right) && m_selected + 1 < n) {
        ++m_selected;
    } else if (in.Pressed(HidNpadButton_Left) && m_selected > 0) {
        --m_selected;
    } else if (in.Pressed(HidNpadButton_Down)) {
        m_selected = std::min(n - 1, m_selected + COLS);
    } else if (in.Pressed(HidNpadButton_Up)) {
        m_selected = std::max(0, m_selected - COLS);
    }

    const int row = m_selected / COLS;
    if (row < m_scroll_row) {
        m_scroll_row = row;
    } else if (row >= m_scroll_row + VISIBLE_ROWS) {
        m_scroll_row = row - VISIBLE_ROWS + 1;
    }

    if (in.PressedOnce(HidNpadButton_A)) {
        ActivateSlot(svc, m_selected);
        return;
    }
    if (in.PressedOnce(HidNpadButton_X)) {
        const auto& slot = m_slots[m_selected];
        if (slot.kind == SlotKind::Folder) {
            OpenFolderModal(svc, slot.folder_name);
        } else if (slot.kind == SlotKind::App) {
            OpenAppModal(svc, slot.app_index);
        } else if (slot.kind == SlotKind::Back && !m_open_folder.empty()) {
            OpenFolderModal(svc, m_open_folder);
        }
        return;
    }

    if (in.touch_tap) {
        const int first_idx = m_scroll_row * COLS;
        for (size_t k = 0; k < m_card_rects.size(); ++k) {
            if (m_card_rects[k].Contains(in.touch_x, in.touch_y)) {
                const int idx = first_idx + static_cast<int>(k);
                if (idx < n) {
                    if (m_selected == idx) {
                        ActivateSlot(svc, idx);
                    } else {
                        m_selected = idx;
                    }
                }
                return;
            }
        }
    }
}

void AppsModule::Draw(NVGcontext* vg, const Rect& area, Services& /*svc*/) {
    m_card_rects.clear();
    if (m_slots.empty()) {
        ui::DrawText(vg, area.x + area.w * 0.5f, area.y + area.h * 0.5f, 20.0f,
                     theme::TextMuted(), i18n::Tr("No homebrew apps found in /switch"),
                     NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        return;
    }

    // Evict GPU textures not referenced within ±4 rows of visible slots to keep VRAM bounded
    if (vg) {
        const int keep_min = std::max(0, (m_scroll_row - 4) * COLS);
        const int keep_max = std::min(static_cast<int>(m_slots.size()), (m_scroll_row + VISIBLE_ROWS + 4) * COLS);
        std::vector<uint8_t> keep(m_all_apps.size(), 0);
        for (int i = keep_min; i < keep_max; ++i) {
            if (m_slots[i].kind == SlotKind::App && m_slots[i].app_index >= 0) {
                keep[m_slots[i].app_index] = 1;
            }
        }
        for (size_t i = 0; i < m_all_apps.size(); ++i) {
            if (!keep[i] && m_all_apps[i].nvg_image > 0) {
                nvgDeleteImage(vg, m_all_apps[i].nvg_image);
                m_all_apps[i].nvg_image = 0;
                m_all_apps[i].icon_tried = false;
            }
        }
    }

    // 5x2 clean Hekate Nyx grid
    constexpr float GAP_X = 18.0f;
    constexpr float GAP_Y = 18.0f;
    constexpr float NAME_H = 38.0f;
    const float card_w = (area.w - GAP_X * (COLS - 1)) / static_cast<float>(COLS);
    const float max_card_h = (area.h - GAP_Y * (VISIBLE_ROWS - 1)) / static_cast<float>(VISIBLE_ROWS);
    const float art_size = std::min(card_w, max_card_h - NAME_H);
    const float card_h = art_size + NAME_H;
    const float total_grid_w = COLS * card_w + (COLS - 1) * GAP_X;
    const float start_x = area.x + (area.w - total_grid_w) * 0.5f;
    const float start_y = area.y + (area.h - (VISIBLE_ROWS * card_h + GAP_Y)) * 0.5f;

    const int first_idx = m_scroll_row * COLS;
    const int max_vis = VISIBLE_ROWS * COLS;
    int icons_loaded_this_frame = 0;
    bool has_focused_rect = false;
    Rect focused_rect{};

    for (int k = 0; k < max_vis; ++k) {
        const int idx = first_idx + k;
        if (idx >= static_cast<int>(m_slots.size())) {
            break;
        }
        const auto& slot = m_slots[idx];

        const int c = k % COLS;
        const int r = k / COLS;
        const float cx = start_x + c * (card_w + GAP_X);
        const float cy = start_y + r * (card_h + GAP_Y);
        const Rect cr{cx, cy, card_w, card_h};
        m_card_rects.push_back(cr);

        const bool focused = (idx == m_selected);
        ui::DrawRectFill(vg, cr.x, cr.y, cr.w, cr.h, focused ? theme::CardHover() : theme::CardBg());

        const float ax = cr.x + (cr.w - art_size) * 0.5f;
        const float ay = cr.y;

        if (slot.kind == SlotKind::Folder) {
            DrawFolderArt(vg, ax, ay, art_size, slot.count_str.c_str());
            ui::DrawTextTruncated(vg, cr.x + cr.w * 0.5f, cr.y + art_size + NAME_H * 0.5f,
                                  cr.w - 14.0f, 16.0f, theme::Text(), slot.folder_name,
                                  NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        } else if (slot.kind == SlotKind::Back) {
            DrawBackArt(vg, ax, ay, art_size);
            ui::DrawTextTruncated(vg, cr.x + cr.w * 0.5f, cr.y + art_size + NAME_H * 0.5f,
                                  cr.w - 14.0f, 16.0f, theme::TextTab(), i18n::Tr("Back"),
                                  NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        } else {
            auto& item = m_all_apps[slot.app_index];
            if (!item.icon_tried && icons_loaded_this_frame < 1) {
                EnsureIconLoaded(vg, item);
                ++icons_loaded_this_frame;
            }

            ui::DrawRectFill(vg, ax, ay, art_size, art_size, theme::ArtBg());
            if (item.nvg_image > 0) {
                NVGpaint img = nvgImagePattern(vg, ax, ay, art_size, art_size, 0.0f, item.nvg_image, 1.0f);
                nvgBeginPath(vg);
                nvgRect(vg, ax, ay, art_size, art_size);
                nvgFillPaint(vg, img);
                nvgFill(vg);
            } else {
                ui::DrawText(vg, ax + art_size * 0.5f, ay + art_size * 0.5f, 38.0f,
                             theme::Accent(), item.fallback_code.c_str(), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
            }

            ui::DrawTextTruncated(vg, cr.x + cr.w * 0.5f, cr.y + art_size + NAME_H * 0.5f,
                                  cr.w - 14.0f, 16.0f, theme::Text(), item.entry.GetName(),
                                  NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        }

        if (focused) {
            has_focused_rect = true;
            focused_rect = cr;
        } else {
            ui::DrawRectStroke(vg, cr.x, cr.y, cr.w, cr.h, 1.0f, theme::Border());
        }
    }

    if (has_focused_rect) {
        ui::DrawFocusFrame(vg, focused_rect.x, focused_rect.y, focused_rect.w, focused_rect.h, true);
    }
}

std::vector<HintItem> AppsModule::GetHints(const Services& /*svc*/) const {
    if (!m_open_folder.empty()) {
        return {
            {"L/R", i18n::Get("Tabs")},
            {"A",   i18n::Get("Launch")},
            {"B",   i18n::Get("Back")},
            {"X",   i18n::Get("Actions")},
            {"Y",   i18n::Get("New Folder")},
        };
    }
    const bool on_folder = (m_selected >= 0 && m_selected < static_cast<int>(m_slots.size()) &&
                            m_slots[m_selected].kind == SlotKind::Folder);
    return {
        {"L/R", i18n::Get("Tabs")},
        {"A",   on_folder ? i18n::Get("Open") : i18n::Get("Launch")},
        {"X",   i18n::Get("Actions")},
        {"Y",   i18n::Get("New Folder")},
        {"-",   i18n::Get("Refresh")},
    };
}

} // namespace nox::features

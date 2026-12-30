#include "features/files/files_module.hpp"
#include "core/i18n.hpp"
#include "core/logic/nox_logic.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"
#include "swkbd.hpp"
#include "threaded_file_transfer.hpp"
#include "utils/utils.hpp"
#include "yati/yati.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace nox::features {
namespace {

constexpr int VISIBLE_ROWS = 11;
constexpr float SUBBAR_H = 44.0f;

Result CopyTreeRecursive(sphaira::ui::ProgressBox* pbox, fs::Fs* src_fs, fs::Fs* dst_fs,
                         const fs::FsPath& src, const fs::FsPath& dst) {
    R_TRY(pbox->ShouldExitResult());
    if (src_fs->DirExists(src)) {
        R_TRY(dst_fs->CreateDirectoryRecursively(dst));
        fs::Dir dir;
        R_TRY(src_fs->OpenDirectory(src, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &dir));
        std::vector<FsDirectoryEntry> entries;
        R_TRY(dir.ReadAll(entries));
        for (const auto& e : entries) {
            const fs::FsPath child_src = fs::AppendPath(src, e.name);
            const fs::FsPath child_dst = fs::AppendPath(dst, e.name);
            R_TRY(CopyTreeRecursive(pbox, src_fs, dst_fs, child_src, child_dst));
        }
        R_SUCCEED();
    }
    pbox->NewTransfer(src.toString());
    return pbox->CopyFile(src_fs, dst_fs, src, dst);
}

} // namespace

void FilesModule::OnEnter(Services& svc) {
    m_rescan_pending = false;
    RefreshDrives(svc);
    ScanDir();
}

void FilesModule::RefreshDrives(Services& svc) {
    m_usb_drives = svc.storage.ListUsbDrives();
    if (!m_using_sd && m_usb_drives.empty()) {
        m_using_sd = true;
        m_cwd = "/";
    } else if (!m_using_sd && m_usb_index >= static_cast<int>(m_usb_drives.size())) {
        m_usb_index = 0;
        m_cwd = m_usb_drives[0].mount_name;
    }
}

std::unique_ptr<fs::Fs> FilesModule::OpenActiveFs() const {
    if (m_using_sd) {
        return std::make_unique<fs::FsNativeSd>();
    }
    return std::make_unique<fs::FsStdio>(true, m_usb_drives[m_usb_index].mount_name);
}

std::string FilesModule::JoinPath(const std::string& dir, const std::string& name) const {
    if (dir.empty()) {
        return "/" + name;
    }
    if (dir.back() == '/') {
        return dir + name;
    }
    return dir + "/" + name;
}

void FilesModule::ScanDir() {
    m_entries.clear();
    auto active = OpenActiveFs();
    if (!active || R_FAILED(active->GetFsOpenResult())) {
        return;
    }

    fs::Dir dir;
    if (R_FAILED(active->OpenDirectory(m_cwd, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &dir))) {
        return;
    }

    std::vector<FsDirectoryEntry> raw;
    if (R_SUCCEEDED(dir.ReadAll(raw))) {
        m_entries.reserve(raw.size());
        for (const auto& e : raw) {
            Entry item;
            item.name = e.name;
            item.is_dir = (e.type == FsDirEntryType_Dir);
            item.size = e.file_size;
            item.display_name = item.is_dir ? (item.name + "/") : item.name;
            item.is_game = !item.is_dir && logic::IsInstallableGameExt(item.name);
            item.is_zip  = !item.is_dir && logic::EndsWithIC(item.name, ".zip");
            if (item.is_dir) item.tag = "DIR";
            else if (logic::EndsWithIC(item.name, ".nsp")) item.tag = "NSP";
            else if (logic::EndsWithIC(item.name, ".nsz")) item.tag = "NSZ";
            else if (logic::EndsWithIC(item.name, ".xci")) item.tag = "XCI";
            else if (logic::EndsWithIC(item.name, ".xcz")) item.tag = "XCZ";
            else if (logic::EndsWithIC(item.name, ".nro")) item.tag = "NRO";
            else if (item.is_zip) item.tag = "ZIP";
            else item.tag = "FILE";
            if (!item.is_dir) {
                item.size_str = sphaira::utils::formatSizeStorage(static_cast<u64>(std::max<s64>(0, item.size)));
            }
            m_entries.push_back(std::move(item));
        }
    }

    std::sort(m_entries.begin(), m_entries.end(), [](const Entry& a, const Entry& b) {
        if (a.is_dir != b.is_dir) return a.is_dir > b.is_dir;
        return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
    });

    if (m_selected >= static_cast<int>(m_entries.size())) {
        m_selected = std::max(0, static_cast<int>(m_entries.size()) - 1);
    }
    m_scroll = std::clamp(m_scroll, 0, std::max(0, static_cast<int>(m_entries.size()) - VISIBLE_ROWS));
}

void FilesModule::GoUp() {
    const std::string root = m_using_sd ? "/" : m_usb_drives[m_usb_index].mount_name;
    if (m_cwd == root) {
        return;
    }
    std::string p = m_cwd;
    while (p.size() > root.size() && p.back() == '/') {
        p.pop_back();
    }
    const auto pos = p.find_last_of('/');
    if (pos == std::string::npos || pos < root.size()) {
        m_cwd = root;
    } else {
        m_cwd = p.substr(0, pos == 0 ? 1 : pos);
    }
    m_selected = 0;
    m_scroll = 0;
    ScanDir();
}

void FilesModule::StartYatiInstall(Services& svc, const std::string& full_path, const std::string& name, bool to_sd) {
    svc.SyncYatiOptions();
    const bool using_sd = m_using_sd;
    const std::string usb_root = (!using_sd && !m_usb_drives.empty()) ? m_usb_drives[m_usb_index].mount_name : "";

    auto pbox = std::make_unique<sphaira::ui::ProgressBox>(
        0,
        i18n::Get("Install Game") + " (" + (to_sd ? "microSD" : "NAND") + ")",
        name,
        [using_sd, usb_root, full_path, to_sd](sphaira::ui::ProgressBox* p) -> Result {
            std::unique_ptr<fs::Fs> src = using_sd
                ? std::unique_ptr<fs::Fs>(std::make_unique<fs::FsNativeSd>())
                : std::unique_ptr<fs::Fs>(std::make_unique<fs::FsStdio>(true, usb_root));
            R_TRY(src->GetFsOpenResult());
            sphaira::yati::ConfigOverride ov{};
            ov.sd_card_install = to_sd;
            return sphaira::yati::InstallFromFile(p, src.get(), full_path, ov);
        },
        [&svc](Result rc) {
            if (R_SUCCEEDED(rc)) {
                svc.toast(i18n::Get("Installed successfully!"));
            } else if (rc != Result_TransferCancelled) {
                char buf[160];
                std::snprintf(buf, sizeof(buf), "%s (0x%08X)", i18n::Get("Installation failed").c_str(), rc);
                svc.toast(buf);
            }
        }
    );
    svc.run_progress(std::move(pbox));
}

void FilesModule::PromptInstallGame(Services& svc, const Entry& e) {
    const std::string full = JoinPath(m_cwd, e.name);
    const std::string sd_free = sphaira::utils::formatSizeStorage(static_cast<u64>(std::max<s64>(0, svc.storage.SdFree())));
    const std::string nand_free = sphaira::utils::formatSizeStorage(static_cast<u64>(std::max<s64>(0, svc.storage.NandFree())));

    ModalRequest req;
    req.title = i18n::Get("Install Game");
    req.body = i18n::Get("Choose destination storage:") + "\n" + e.name;
    req.default_index = svc.settings.install_sd ? 0 : 1;
    req.buttons.push_back({i18n::Get("Install to microSD") + " (" + sd_free + ")", svc.settings.install_sd, false,
        [this, &svc, full, name = e.name]() { StartYatiInstall(svc, full, name, true); }});
    req.buttons.push_back({i18n::Get("Install to Switch NAND") + " (" + nand_free + ")", !svc.settings.install_sd, false,
        [this, &svc, full, name = e.name]() { StartYatiInstall(svc, full, name, false); }});
    req.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
    svc.open_modal(std::move(req));
}

void FilesModule::StartExtractZip(Services& svc, const std::string& full_path, const std::string& name) {
    std::string folder = name;
    if (const auto dot = folder.find_last_of('.'); dot != std::string::npos) {
        folder.resize(dot);
    }
    const std::string dst_dir = JoinPath(m_cwd, folder);
    const bool using_sd = m_using_sd;
    const std::string usb_root = (!using_sd && !m_usb_drives.empty()) ? m_usb_drives[m_usb_index].mount_name : "";

    auto pbox = std::make_unique<sphaira::ui::ProgressBox>(
        0,
        i18n::Get("Extracting ZIP..."),
        name,
        [using_sd, usb_root, full_path, dst_dir](sphaira::ui::ProgressBox* p) -> Result {
            std::unique_ptr<fs::Fs> f = using_sd
                ? std::unique_ptr<fs::Fs>(std::make_unique<fs::FsNativeSd>())
                : std::unique_ptr<fs::Fs>(std::make_unique<fs::FsStdio>(true, usb_root));
            R_TRY(f->GetFsOpenResult());
            R_TRY(f->CreateDirectoryRecursively(dst_dir));
            return sphaira::thread::TransferUnzipAll(p, full_path, f.get(), dst_dir);
        },
        [this, &svc](Result rc) {
            if (R_SUCCEEDED(rc)) {
                ScanDir();
                svc.toast("ZIP extracted");
            } else if (rc != Result_TransferCancelled) {
                svc.toast("ZIP extract failed");
            }
        }
    );
    svc.run_progress(std::move(pbox));
}

void FilesModule::StartPaste(Services& svc) {
    if (m_clip.op == ClipOp::None) {
        return;
    }
    if (!m_using_sd && svc.settings.hdd_readonly) {
        svc.toast(i18n::Get("Read-only USB drive"));
        return;
    }

    const Clipboard clip = m_clip;
    const bool dst_sd = m_using_sd;
    const std::string dst_usb = (!dst_sd && !m_usb_drives.empty()) ? m_usb_drives[m_usb_index].mount_name : "";
    const std::string dst_path = JoinPath(m_cwd, clip.name);

    auto pbox = std::make_unique<sphaira::ui::ProgressBox>(
        0,
        clip.op == ClipOp::Move ? i18n::Get("Moving...") : i18n::Get("Pasting..."),
        clip.name,
        [clip, dst_sd, dst_usb, dst_path](sphaira::ui::ProgressBox* p) -> Result {
            std::unique_ptr<fs::Fs> src_fs = clip.from_sd
                ? std::unique_ptr<fs::Fs>(std::make_unique<fs::FsNativeSd>())
                : std::unique_ptr<fs::Fs>(std::make_unique<fs::FsStdio>(true, clip.root_mount));
            std::unique_ptr<fs::Fs> dst_fs = dst_sd
                ? std::unique_ptr<fs::Fs>(std::make_unique<fs::FsNativeSd>())
                : std::unique_ptr<fs::Fs>(std::make_unique<fs::FsStdio>(true, dst_usb));
            R_TRY(src_fs->GetFsOpenResult());
            R_TRY(dst_fs->GetFsOpenResult());

            // Fast rename on same filesystem for Move
            if (clip.op == ClipOp::Move && clip.from_sd == dst_sd && clip.root_mount == dst_usb) {
                if (clip.is_dir) {
                    R_TRY(dst_fs->RenameDirectory(clip.path, dst_path));
                } else {
                    R_TRY(dst_fs->RenameFile(clip.path, dst_path));
                }
                R_SUCCEED();
            }

            R_TRY(CopyTreeRecursive(p, src_fs.get(), dst_fs.get(), clip.path, dst_path));
            if (clip.op == ClipOp::Move) {
                if (clip.is_dir) {
                    src_fs->DeleteDirectoryRecursively(clip.path);
                } else {
                    src_fs->DeleteFile(clip.path);
                }
            }
            if (dst_sd) {
                dst_fs->Commit();
            }
            R_SUCCEED();
        },
        [this, &svc](Result rc) {
            if (R_SUCCEEDED(rc)) {
                if (m_clip.op == ClipOp::Move) {
                    m_clip.op = ClipOp::None;
                }
                ScanDir();
                svc.toast("Done");
            } else if (rc != Result_TransferCancelled) {
                svc.toast("Transfer failed");
            }
        }
    );
    svc.run_progress(std::move(pbox));
}

void FilesModule::EnterSelected(Services& svc) {
    if (m_entries.empty()) {
        return;
    }
    const auto& e = m_entries[m_selected];
    const std::string full = JoinPath(m_cwd, e.name);
    if (e.is_dir) {
        m_cwd = full;
        m_selected = 0;
        m_scroll = 0;
        ScanDir();
        return;
    }
    if (logic::IsInstallableGameExt(e.name)) {
        PromptInstallGame(svc, e);
        return;
    }
    if (m_using_sd && logic::EndsWithIC(e.name, ".nro")) {
        const auto mode = svc.settings.WantsFourCores(full) ? sphaira::CpuCoreMode::Four : sphaira::CpuCoreMode::Three;
        svc.launch_nro(full, mode);
        return;
    }
    if (logic::EndsWithIC(e.name, ".zip")) {
        ModalRequest req;
        req.title = i18n::Get("Extract ZIP");
        req.body = e.name;
        req.buttons.push_back({i18n::Get("Extract ZIP"), true, false, [this, &svc, full, name = e.name]() {
            StartExtractZip(svc, full, name);
        }});
        req.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
        svc.open_modal(std::move(req));
    }
}

void FilesModule::OpenActionsModal(Services& svc) {
    ModalRequest req;
    req.title = i18n::Get("File Actions");
    const bool has_item = !m_entries.empty();
    const bool writable = m_using_sd || !svc.settings.hdd_readonly;

    if (has_item) {
        const Entry e = m_entries[m_selected];
        const std::string full = JoinPath(m_cwd, e.name);
        req.body = e.name;

        if (!e.is_dir && logic::IsInstallableGameExt(e.name)) {
            req.buttons.push_back({i18n::Get("Install Game"), true, false, [this, &svc, e]() {
                PromptInstallGame(svc, e);
            }});
        }
        if (!e.is_dir && m_using_sd && logic::EndsWithIC(e.name, ".nro")) {
            req.buttons.push_back({i18n::Get("Create Forwarder"), false, false, [&svc, full]() {
                const auto mode = svc.settings.WantsFourCores(full) ? sphaira::CpuCoreMode::Four : sphaira::CpuCoreMode::Three;
                svc.install_forwarder(full, mode, svc.settings.install_sd);
            }});
        }
        req.buttons.push_back({i18n::Get("Copy"), false, false, [this, &svc, e, full]() {
            m_clip = {ClipOp::Copy, m_using_sd, m_using_sd ? "" : m_usb_drives[m_usb_index].mount_name, full, e.name, e.is_dir};
            svc.toast(i18n::Get("Copy") + ": " + e.name);
        }});
        if (writable) {
            req.buttons.push_back({i18n::Get("Move"), false, false, [this, &svc, e, full]() {
                m_clip = {ClipOp::Move, m_using_sd, m_using_sd ? "" : m_usb_drives[m_usb_index].mount_name, full, e.name, e.is_dir};
                svc.toast(i18n::Get("Move") + ": " + e.name);
            }});
            req.buttons.push_back({i18n::Get("Rename"), false, false, [this, &svc, e, full]() {
                std::string new_name;
                if (R_SUCCEEDED(sphaira::swkbd::ShowText(new_name, i18n::Get("Rename").c_str(), e.name.c_str(), e.name.c_str(), 1, 255)) && !new_name.empty()) {
                    auto f = OpenActiveFs();
                    const std::string dst = JoinPath(m_cwd, new_name);
                    const Result rc = e.is_dir ? f->RenameDirectory(full, dst) : f->RenameFile(full, dst);
                    if (R_SUCCEEDED(rc)) {
                        f->Commit();
                        ScanDir();
                    } else {
                        svc.toast("Rename failed");
                    }
                }
            }});
            req.buttons.push_back({i18n::Get("Delete"), false, true, [this, &svc, e, full]() {
                ModalRequest confirm;
                confirm.title = i18n::Get("Delete");
                confirm.body = i18n::Get("Delete item?") + "\n" + e.name;
                confirm.default_index = 1;
                confirm.buttons.push_back({i18n::Get("Delete"), false, true, [this, &svc, e, full]() {
                    auto f = OpenActiveFs();
                    if (e.is_dir) f->DeleteDirectoryRecursively(full);
                    else f->DeleteFile(full);
                    f->Commit();
                    ScanDir();
                    svc.storage.RefreshSpace();
                }});
                confirm.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
                svc.open_modal(std::move(confirm));
            }});
        }
    }

    if (m_clip.op != ClipOp::None && writable) {
        req.buttons.push_back({i18n::Get("Paste") + " (" + m_clip.name + ")", true, false, [this, &svc]() {
            StartPaste(svc);
        }});
    }
    if (writable) {
        req.buttons.push_back({i18n::Get("New Folder"), false, false, [this, &svc]() {
            std::string name;
            if (R_SUCCEEDED(sphaira::swkbd::ShowText(name, i18n::Get("New Folder").c_str(), i18n::Get("Enter name").c_str(), "", 1, 255)) && !name.empty()) {
                auto f = OpenActiveFs();
                if (R_SUCCEEDED(f->CreateDirectory(JoinPath(m_cwd, name)))) {
                    f->Commit();
                    ScanDir();
                }
            }
        }});
    }
    req.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
    svc.open_modal(std::move(req));
}

void FilesModule::Update(const ui::InputState& in, const Rect& /*area*/, Services& svc) {
    if (m_rescan_pending) {
        m_rescan_pending = false;
        RefreshDrives(svc);
        ScanDir();
    }

    if (in.PressedOnce(HidNpadButton_Y)) {
        RefreshDrives(svc);
        if (m_using_sd) {
            if (!m_usb_drives.empty()) {
                m_using_sd = false;
                m_usb_index = 0;
                m_cwd = m_usb_drives[0].mount_name;
                m_selected = 0;
                m_scroll = 0;
                ScanDir();
            } else {
                svc.toast(i18n::Get("No USB drive connected"));
            }
        } else {
            m_using_sd = true;
            m_cwd = "/";
            m_selected = 0;
            m_scroll = 0;
            ScanDir();
        }
        return;
    }

    if (in.PressedOnce(HidNpadButton_B)) {
        GoUp();
        return;
    }
    if (in.PressedOnce(HidNpadButton_X)) {
        OpenActionsModal(svc);
        return;
    }

    const int n = static_cast<int>(m_entries.size());
    if (n > 0) {
        if (in.Pressed(HidNpadButton_Down) && m_selected + 1 < n) {
            ++m_selected;
        } else if (in.Pressed(HidNpadButton_Up) && m_selected > 0) {
            --m_selected;
        } else if (in.Pressed(HidNpadButton_ZR)) {
            m_selected = std::min(n - 1, m_selected + VISIBLE_ROWS);
        } else if (in.Pressed(HidNpadButton_ZL)) {
            m_selected = std::max(0, m_selected - VISIBLE_ROWS);
        }
        if (m_selected < m_scroll) m_scroll = m_selected;
        if (m_selected >= m_scroll + VISIBLE_ROWS) m_scroll = m_selected - VISIBLE_ROWS + 1;

        if (in.PressedOnce(HidNpadButton_A)) {
            EnterSelected(svc);
            return;
        }
    }

    if (in.touch_tap) {
        if (m_sd_btn_rect.Contains(in.touch_x, in.touch_y)) {
            m_using_sd = true;
            m_cwd = "/";
            m_selected = 0;
            m_scroll = 0;
            ScanDir();
            return;
        }
        if (m_usb_btn_rect.Contains(in.touch_x, in.touch_y)) {
            RefreshDrives(svc);
            if (!m_usb_drives.empty()) {
                m_using_sd = false;
                m_usb_index = 0;
                m_cwd = m_usb_drives[0].mount_name;
                m_selected = 0;
                m_scroll = 0;
                ScanDir();
            } else {
                svc.toast(i18n::Get("No USB drive connected"));
            }
            return;
        }
        for (size_t k = 0; k < m_row_rects.size(); ++k) {
            if (m_row_rects[k].Contains(in.touch_x, in.touch_y)) {
                const int idx = m_scroll + static_cast<int>(k);
                if (idx < n) {
                    if (m_selected == idx) EnterSelected(svc);
                    else m_selected = idx;
                }
                return;
            }
        }
    }
}

void FilesModule::Draw(NVGcontext* vg, const Rect& area, Services& /*svc*/) {
    // Sub-bar: storage switchers + current path
    m_sd_btn_rect = Rect{area.x, area.y, 118.0f, 34.0f};
    m_usb_btn_rect = Rect{area.x + 128.0f, area.y, 130.0f, 34.0f};

    ui::DrawButton(vg, m_sd_btn_rect, "sdmc:/", m_using_sd ? ui::ButtonStyle::Selected : ui::ButtonStyle::Default);
    const std::string usb_lbl = m_usb_drives.empty() ? "USB (-)" : m_usb_drives[m_usb_index].mount_name;
    ui::DrawButton(vg, m_usb_btn_rect, usb_lbl.c_str(), !m_using_sd ? ui::ButtonStyle::Selected : ui::ButtonStyle::Default);

    const float path_x = area.x + 276.0f;
    ui::DrawTextTruncated(vg, path_x, area.y + 17.0f, area.w - 280.0f, 16.0f, theme::TextTab(), m_cwd);
    ui::DrawLine(vg, area.x, area.y + SUBBAR_H, area.x + area.w, area.y + SUBBAR_H, 1.0f, theme::Divider());

    const float list_y = area.y + SUBBAR_H + 8.0f;
    const float list_h = area.h - SUBBAR_H - 8.0f;
    const float row_h = list_h / static_cast<float>(VISIBLE_ROWS);

    m_row_rects.clear();
    if (m_entries.empty()) {
        ui::DrawText(vg, area.x + area.w * 0.5f, list_y + list_h * 0.5f, 18.0f,
                     theme::TextMuted(), i18n::Tr("Empty folder"), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        return;
    }

    for (int k = 0; k < VISIBLE_ROWS; ++k) {
        const int idx = m_scroll + k;
        if (idx >= static_cast<int>(m_entries.size())) {
            break;
        }
        const auto& e = m_entries[idx];
        const Rect rr{area.x, list_y + k * row_h, area.w, row_h - 2.0f};
        m_row_rects.push_back(rr);

        const bool focused = (idx == m_selected);
        if (focused) {
            ui::DrawRectFill(vg, rr.x, rr.y, rr.w, rr.h, theme::CardHover());
            ui::DrawFocusFrame(vg, rr.x, rr.y, rr.w, rr.h, false);
        } else {
            ui::DrawLine(vg, rr.x, rr.y + rr.h, rr.x + rr.w, rr.y + rr.h, 1.0f, theme::Divider());
        }

        NVGcolor tag_col = theme::TextMuted();
        if (e.is_game) tag_col = theme::Accent();
        else if (e.is_zip) tag_col = theme::Amber();

        const float cy = rr.y + rr.h * 0.5f;
        ui::DrawText(vg, rr.x + 14.0f, cy, 13.0f, tag_col, e.tag);
        ui::DrawTextTruncated(vg, rr.x + 76.0f, cy, rr.w - 220.0f, 17.0f, theme::Text(), e.display_name);

        if (!e.is_dir) {
            ui::DrawText(vg, rr.x + rr.w - 14.0f, cy, 14.0f, theme::TextMuted(), e.size_str.c_str(), NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
        }
    }
}

std::vector<HintItem> FilesModule::GetHints(const Services& /*svc*/) const {
    return {
        {"L/R", i18n::Get("Tabs")},
        {"A",   i18n::Get("Open")},
        {"B",   i18n::Get("Back")},
        {"X",   i18n::Get("Actions")},
        {"Y",   "SD / USB"},
    };
}

} // namespace nox::features

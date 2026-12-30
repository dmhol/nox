#include "features/options/options_module.hpp"
#include "app_config.hpp"
#include "core/i18n.hpp"
#include "core/logic/nox_logic.hpp"
#include "core/reboot.hpp"
#include "download.hpp"
#include "fs.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <yyjson.h>
#include <cstdio>
#include <cstring>

namespace nox::features {
namespace {

enum RowId : int {
    Row_SelfUpdate = 0,
    Row_Forwarder3 = 1,
    Row_Forwarder4 = 2,
    Row_DefaultTarget = 3,
    Row_FtpAuto = 4,
    Row_MtpAuto = 5,
    Row_Language = 6,
    Row_HddRo = 7,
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

void OptionsModule::RunSelfUpdate(Services& svc) {
    if (std::string_view{config::SELF_GITHUB_OWNER} == "YOUR_GITHUB_USER") {
        svc.toast(i18n::Get("Configure GitHub repo in app_config.hpp"));
        return;
    }

    const std::string dest_path = logic::ResolveSelfUpdateDest(svc.exe_path.toString(), config::DEFAULT_NRO_PATH);
    auto new_tag = std::make_shared<std::string>();
    auto updated_flag = std::make_shared<bool>(false);

    auto pbox = std::make_unique<sphaira::ui::ProgressBox>(
        0,
        i18n::Get("Nox Self-Updater"),
        config::SELF_GITHUB_REPO,
        [dest_path, new_tag, updated_flag](sphaira::ui::ProgressBox* p) -> Result {
            p->NewTransfer(i18n::Get("Checking GitHub..."));
            const auto meta = sphaira::curl::Api().ToMemory(sphaira::curl::Url{config::SELF_LATEST_API_URL});
            if (!meta.success || meta.data.empty()) {
                R_THROW(MAKERESULT(Module_Libnx, LibnxError_IoError));
            }

            yyjson_doc* doc = yyjson_read(reinterpret_cast<const char*>(meta.data.data()), meta.data.size(), 0);
            if (!doc) {
                R_THROW(MAKERESULT(Module_Libnx, LibnxError_BadInput));
            }
            ON_SCOPE_EXIT(yyjson_doc_free(doc));

            yyjson_val* root = yyjson_doc_get_root(doc);
            const char* tag = yyjson_get_str(yyjson_obj_get(root, "tag_name"));
            if (!tag || !tag[0]) {
                R_THROW(MAKERESULT(Module_Libnx, LibnxError_NotFound));
            }
            *new_tag = tag;

            if (!logic::IsVersionNewer(config::APP_VERSION_STR, *new_tag)) {
                R_SUCCEED();
            }

            std::string nro_url;
            yyjson_val* assets = yyjson_obj_get(root, "assets");
            size_t idx = 0, max = 0;
            yyjson_val* val = nullptr;
            yyjson_arr_foreach(assets, idx, max, val) {
                const char* aname = yyjson_get_str(yyjson_obj_get(val, "name"));
                const char* aurl  = yyjson_get_str(yyjson_obj_get(val, "browser_download_url"));
                if (aname && aurl && logic::EndsWithIC(aname, ".nro")) {
                    nro_url = aurl;
                    break;
                }
            }
            if (nro_url.empty()) {
                R_THROW(MAKERESULT(Module_Libnx, LibnxError_NotFound));
            }

            const fs::FsPath staging = std::string{config::CACHE_DIR} + "/nox_update.nro.tmp";
            fs::FsNativeSd sd;
            R_TRY(sd.GetFsOpenResult());
            sd.CreateDirectoryRecursively(config::CACHE_DIR);
            sd.DeleteFile(staging);

            p->NewTransfer(i18n::Get("Downloading Nox update..."));
            const auto dl = sphaira::curl::Api().ToFile(
                sphaira::curl::Url{nro_url},
                sphaira::curl::Path{staging},
                sphaira::curl::OnProgress{p->OnDownloadProgressCallback()}
            );
            if (p->ShouldExit()) {
                sd.DeleteFile(staging);
                R_THROW(Result_TransferCancelled);
            }
            if (!dl.success) {
                sd.DeleteFile(staging);
                R_THROW(MAKERESULT(Module_Libnx, LibnxError_IoError));
            }

            // Atomic swap over currently running binary (/hbmenu.nro or /switch/nox/nox.nro)
            const fs::FsPath backup = dest_path + ".old";
            sd.DeleteFile(backup);
            const bool had_old = sd.FileExists(dest_path);
            if (had_old) {
                R_TRY(sd.RenameFile(dest_path, backup));
            }
            const Result mv = sd.RenameFile(staging, dest_path);
            if (R_FAILED(mv)) {
                if (had_old) {
                    sd.RenameFile(backup, dest_path);
                }
                sd.DeleteFile(staging);
                return mv;
            }
            sd.DeleteFile(backup);
            sd.Commit();
            *updated_flag = true;
            R_SUCCEED();
        },
        [&svc, dest_path, updated_flag](Result rc) {
            if (rc == Result_TransferCancelled) return;
            if (R_FAILED(rc)) {
                svc.toast(i18n::Get("Self-update failed"));
                return;
            }
            if (!*updated_flag) {
                svc.toast(i18n::Get("Nox is up to date"));
                return;
            }
            svc.toast(i18n::Get("Nox updated! Restarting..."));
            svc.launch_nro(dest_path, sphaira::CpuCoreMode::Three);
        }
    );
    svc.run_progress(std::move(pbox));
}

void OptionsModule::ActivateRow(Services& svc, int row) {
    switch (row) {
        case Row_SelfUpdate:
            RunSelfUpdate(svc);
            break;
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
        const char* sub;
        const char* value;
        bool accent;
    };

    static const std::string kVersionSub =
        std::string{"v"} + config::APP_DISPLAY_VERSION_STR + "  ·  " + config::SELF_GITHUB_OWNER + "/" + config::SELF_GITHUB_REPO;

    const RowDesc rows[ROW_COUNT] = {
        { i18n::Tr("Nox Self-Updater"),
          kVersionSub.c_str(),
          i18n::Tr("Check & Update"), true },
        { i18n::Tr("Install Nox Forwarder (3 Cores)"),
          i18n::Tr("Launches Nox from HOME Menu in Full RAM"),
          i18n::Tr("Install"), false },
        { i18n::Tr("Install Nox Forwarder (4 Cores)"),
          "HOME Menu Full RAM + hbl32 + 4 CPU Cores",
          i18n::Tr("Install"), false },
        { i18n::Tr("Default install target"), nullptr,
          svc.settings.install_sd ? i18n::Tr("microSD") : i18n::Tr("Switch NAND"), false },
        { i18n::Tr("Auto-start FTP on launch"), nullptr,
          svc.settings.ftp_autostart ? i18n::Tr("ON") : i18n::Tr("OFF"), false },
        { i18n::Tr("Auto-start USB MTP"), nullptr,
          svc.settings.mtp_autostart ? i18n::Tr("ON") : i18n::Tr("OFF"), false },
        { i18n::Tr("Language"), nullptr,
          svc.settings.language == Language::English ? "English" : "Українська", false },
        { i18n::Tr("USB HDD read-only"), nullptr,
          svc.settings.hdd_readonly ? i18n::Tr("ON") : i18n::Tr("OFF"), false },
    };

    const float row_h = std::min(72.0f, area.h / static_cast<float>(ROW_COUNT));
    m_row_rects.clear();

    for (int i = 0; i < ROW_COUNT; ++i) {
        const Rect rr{area.x, area.y + i * row_h, area.w, row_h - 4.0f};
        m_row_rects.push_back(rr);

        const bool focused = (i == m_selected);
        ui::DrawRectFill(vg, rr.x, rr.y, rr.w, rr.h, focused ? theme::CardHover() : theme::CardBg());
        if (focused) {
            ui::DrawFocusFrame(vg, rr.x, rr.y, rr.w, rr.h, false);
        } else {
            ui::DrawRectStroke(vg, rr.x, rr.y, rr.w, rr.h, 1.0f, theme::Border());
        }

        const auto& rd = rows[i];
        if (rd.sub && rd.sub[0]) {
            ui::DrawText(vg, rr.x + 18.0f, rr.y + rr.h * 0.36f, 18.0f, theme::Text(), rd.title);
            ui::DrawTextTruncated(vg, rr.x + 18.0f, rr.y + rr.h * 0.72f, rr.w - 280.0f, 14.0f, theme::TextMuted(), rd.sub);
        } else {
            ui::DrawText(vg, rr.x + 18.0f, rr.y + rr.h * 0.5f, 18.0f, theme::Text(), rd.title);
        }

        const Rect vr{rr.x + rr.w - 210.0f, rr.y + (rr.h - 36.0f) * 0.5f, 192.0f, 36.0f};
        ui::DrawButton(vg, vr, rd.value, rd.accent ? ui::ButtonStyle::Accent : ui::ButtonStyle::Selected);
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

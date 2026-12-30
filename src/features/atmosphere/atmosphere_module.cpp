#include "features/atmosphere/atmosphere_module.hpp"
#include "app_config.hpp"
#include "core/i18n.hpp"
#include "core/logic/nox_logic.hpp"
#include "core/reboot.hpp"
#include "download.hpp"
#include "fs.hpp"
#include "log.hpp"
#include "threaded_file_transfer.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

#include <yyjson.h>
#include <cstdio>
#include <cstring>
#include <memory>
#include <span>
#include <vector>

namespace nox::features {
namespace {

constexpr s64 MIN_AMS_FREE_BYTES = 150LL * 1024LL * 1024LL; // 150 MB safety margin

#ifdef NOX_HAS_UPDATER_PAYLOAD
constexpr u8 NOX_UPDATER_PAYLOAD[] = {
    #embed "nox_updater.bin"
};
#endif

Result WriteFileAtomic(fs::FsNativeSd& sd, const fs::FsPath& dst, std::span<const u8> data) {
    R_TRY(sd.CreateDirectoryRecursivelyWithPath(dst));
    const fs::FsPath tmp = dst + ".tmp";
    sd.DeleteFile(tmp);
    R_TRY(sd.write_entire_file(tmp, data));

    s64 written = 0;
    R_TRY(sd.FileGetSizeAndTimestamp(tmp, nullptr, &written));
    if (written != static_cast<s64>(data.size())) {
        sd.DeleteFile(tmp);
        R_THROW(MAKERESULT(Module_Libnx, LibnxError_IoError));
    }

    sd.DeleteFile(dst);
    const Result rc = sd.RenameFile(tmp, dst);
    if (R_FAILED(rc)) {
        sd.DeleteFile(tmp);
        return rc;
    }
    R_SUCCEED();
}

void CleanupStaging(fs::FsNativeSd& sd) {
    sd.DeleteFile(config::AMS_STAGING_READY);
    sd.DeleteDirectoryRecursively(config::AMS_STAGING_DIR);
    sd.Commit();
}

Result ArmHekateReboot(fs::FsNativeSd& sd) {
    if (!sd.FileExists(config::UPDATER_PAYLOAD_PATH) || !sd.FileExists(config::AMS_STAGING_READY)) {
        R_THROW(MAKERESULT(Module_Libnx, LibnxError_NotFound));
    }

    // Back up original hekate_ipl.ini only if no non-empty backup already exists
    bool need_backup = true;
    if (sd.FileExists(config::HEKATE_INI_BAK_PATH)) {
        s64 bak_sz = 0;
        if (R_SUCCEEDED(sd.FileGetSizeAndTimestamp(config::HEKATE_INI_BAK_PATH, nullptr, &bak_sz)) && bak_sz > 0) {
            need_backup = false;
        }
    }

    if (need_backup) {
        std::vector<u8> orig_ini;
        R_TRY(sd.read_entire_file(config::HEKATE_INI_PATH, orig_ini));
        if (orig_ini.empty()) {
            R_THROW(MAKERESULT(Module_Libnx, LibnxError_IoError));
        }
        R_TRY(WriteFileAtomic(sd, config::HEKATE_INI_BAK_PATH, orig_ini));
    }

    const std::string temp_ini = logic::BuildTempHekateAutobootIni("bootloader/payloads/nox_updater.bin");
    const std::span<const u8> ini_bytes{
        reinterpret_cast<const u8*>(temp_ini.data()), temp_ini.size()
    };
    R_TRY(WriteFileAtomic(sd, config::HEKATE_INI_PATH, ini_bytes));
    R_TRY(sd.Commit());
    R_SUCCEED();
}

Result ApplyStagingInHos(fs::FsNativeSd& sd) {
    std::vector<std::string> dirs;
    dirs.emplace_back("");

    for (size_t i = 0; i < dirs.size(); ++i) {
        const std::string rel = dirs[i];
        const fs::FsPath src_dir = rel.empty()
            ? fs::FsPath{config::AMS_STAGING_DIR}
            : fs::AppendPath(config::AMS_STAGING_DIR, rel);

        if (!rel.empty()) {
            R_TRY(sd.CreateDirectoryRecursively(fs::AppendPath("/", rel)));
        }

        fs::Dir d;
        R_TRY(sd.OpenDirectory(src_dir, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &d));
        std::vector<FsDirectoryEntry> entries;
        R_TRY(d.ReadAll(entries));

        for (const auto& e : entries) {
            if (rel.empty() && std::strcmp(e.name, ".ready") == 0) {
                continue;
            }
            const std::string child_rel = rel.empty() ? std::string{e.name} : (rel + "/" + e.name);
            if (e.type == FsDirEntryType_Dir) {
                dirs.push_back(child_rel);
            } else {
                const fs::FsPath src_file = fs::AppendPath(config::AMS_STAGING_DIR, child_rel);
                const fs::FsPath dst_file = fs::AppendPath("/", child_rel);
                sd.DeleteFile(dst_file);
                if (R_FAILED(sd.RenameFile(src_file, dst_file))) {
                    R_TRY(sd.copy_entire_file(dst_file, src_file));
                    sd.DeleteFile(src_file);
                }
            }
        }
    }

    CleanupStaging(sd);
    R_SUCCEED();
}

} // namespace

void AtmosphereModule::OnAppStart(Services& /*svc*/) {
    RecoverHekateIniIfNeeded();
    ReadInstalledVersion();
}

void AtmosphereModule::OnAppShutdown(Services& /*svc*/) {
    m_stop.request_stop();
}

void AtmosphereModule::OnEnter(Services& svc) {
    ReadInstalledVersion();
    if (!m_checked_once && !m_checking) {
        CheckLatestAsync(svc);
    }
}

void AtmosphereModule::RecoverHekateIniIfNeeded() {
    fs::FsNativeSd sd;
    if (R_FAILED(sd.GetFsOpenResult())) {
        return;
    }
    if (!sd.FileExists(config::HEKATE_INI_BAK_PATH)) {
        return;
    }
    std::vector<u8> bak_data;
    if (R_SUCCEEDED(sd.read_entire_file(config::HEKATE_INI_BAK_PATH, bak_data)) && !bak_data.empty()) {
        if (R_SUCCEEDED(WriteFileAtomic(sd, config::HEKATE_INI_PATH, bak_data))) {
            sd.DeleteFile(config::HEKATE_INI_BAK_PATH);
            sd.Commit();
            log_write("[Atmosphere] Restored bootloader/hekate_ipl.ini from backup\n");
        }
    }
}

void AtmosphereModule::ReadInstalledVersion() {
    u64 ver = 0;
    if (R_SUCCEEDED(splInitialize())) {
        if (R_SUCCEEDED(splGetConfig(static_cast<SplConfigItem>(65000), &ver))) {
            const u32 major = static_cast<u32>((ver >> 56) & 0xFF);
            const u32 minor = static_cast<u32>((ver >> 48) & 0xFF);
            const u32 micro = static_cast<u32>((ver >> 40) & 0xFF);
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%u.%u.%u", major, minor, micro);
            m_installed_ver = buf;
        }
        splExit();
    }
}

void AtmosphereModule::CheckLatestAsync(Services& svc) {
    m_checking = true;
    m_checked_once = true;
    m_status_text = i18n::Get("Checking GitHub...");

    sphaira::curl::Api().ToMemoryAsync(
        sphaira::curl::Url{config::AMS_LATEST_API_URL},
        sphaira::curl::StopToken{m_stop.get_token()},
        sphaira::curl::OnComplete{[this, &svc](sphaira::curl::ApiResult& res) {
            m_checking = false;
            if (!res.success || res.data.empty()) {
                m_status_text = i18n::Get("Failed to check GitHub");
                return;
            }

            yyjson_doc* doc = yyjson_read(reinterpret_cast<const char*>(res.data.data()), res.data.size(), 0);
            if (!doc) {
                m_status_text = i18n::Get("Failed to check GitHub");
                return;
            }
            ON_SCOPE_EXIT(yyjson_doc_free(doc));

            yyjson_val* root = yyjson_doc_get_root(doc);
            if (const char* tag = yyjson_get_str(yyjson_obj_get(root, "tag_name"))) {
                m_latest_tag = tag;
            }
            if (const char* body = yyjson_get_str(yyjson_obj_get(root, "body"))) {
                m_release_notes = body;
                if (m_release_notes.size() > 1400) {
                    m_release_notes.resize(1400);
                    m_release_notes += "...";
                }
            }

            m_zip_url.clear();
            m_fusee_url.clear();
            yyjson_val* assets = yyjson_obj_get(root, "assets");
            size_t idx = 0, max = 0;
            yyjson_val* item = nullptr;
            yyjson_arr_foreach(assets, idx, max, item) {
                const char* name = yyjson_get_str(yyjson_obj_get(item, "name"));
                const char* url  = yyjson_get_str(yyjson_obj_get(item, "browser_download_url"));
                if (!name || !url) continue;
                const std::string lower = logic::ToLowerAscii(name);
                if (lower.starts_with("atmosphere-") && logic::EndsWithIC(lower, ".zip")) {
                    m_zip_url = url;
                } else if (lower == "fusee.bin") {
                    m_fusee_url = url;
                }
            }

            m_update_available = logic::IsVersionNewer(m_installed_ver, m_latest_tag);
            m_status_text = m_update_available ? i18n::Get("Update available") : i18n::Get("Up to date");
            m_focused_btn = m_update_available ? 1 : 0;
            (void)svc;
        }}
    );
}

void AtmosphereModule::RequestUpdate(Services& svc) {
    if (m_checking) {
        return;
    }
    if (m_zip_url.empty()) {
        svc.toast(i18n::Get("Failed to check GitHub"));
        return;
    }
    if (!m_update_available) {
        ModalRequest req;
        req.title = i18n::Get("Reinstall Atmosphère?");
        req.body = i18n::Get("Installed version is already up to date:") + " " +
                   m_installed_ver + " (" + m_latest_tag + ").\n" +
                   i18n::Get("Are you sure you want to reinstall?");
        req.default_index = 1;
        req.buttons.push_back({i18n::Get("Reinstall"), true, false, [this, &svc]() {
            StartUpdate(svc);
        }});
        req.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
        svc.open_modal(std::move(req));
        return;
    }
    StartUpdate(svc);
}

void AtmosphereModule::StartUpdate(Services& svc) {
    if (m_zip_url.empty()) {
        svc.toast(i18n::Get("Failed to check GitHub"));
        return;
    }

    svc.storage.RefreshSpace();
    if (svc.storage.SdFree() > 0 && svc.storage.SdFree() < MIN_AMS_FREE_BYTES) {
        svc.toast(i18n::Get("Not enough free space on microSD (need 150 MB)"));
        return;
    }

    const std::string zip_url = m_zip_url;
    const std::string fusee_url = m_fusee_url;
    const std::string tag = m_latest_tag;
    auto staged_for_payload = std::make_shared<bool>(false);

    auto pbox = std::make_unique<sphaira::ui::ProgressBox>(
        0,
        "Atmosphère " + tag,
        config::AMS_GITHUB_OWNER + std::string{"/"} + config::AMS_GITHUB_REPO,
        [zip_url, fusee_url, staged_for_payload](sphaira::ui::ProgressBox* p) -> Result {
            fs::FsNativeSd sd;
            R_TRY(sd.GetFsOpenResult());
            R_TRY(sd.CreateDirectoryRecursively(config::CACHE_DIR));

            const fs::FsPath zip_path = std::string{config::CACHE_DIR} + "/atmosphere.zip";
            const fs::FsPath fusee_tmp = std::string{config::CACHE_DIR} + "/fusee.bin";
            sd.DeleteFile(zip_path);
            sd.DeleteFile(fusee_tmp);

            p->NewTransfer(i18n::Get("Downloading Atmosphère..."));
            const auto dl = sphaira::curl::Api().ToFile(
                sphaira::curl::Url{zip_url},
                sphaira::curl::Path{zip_path},
                sphaira::curl::OnProgress{p->OnDownloadProgressCallback()}
            );
            if (p->ShouldExit()) {
                sd.DeleteFile(zip_path);
                R_THROW(Result_TransferCancelled);
            }
            if (!dl.success) {
                sd.DeleteFile(zip_path);
                R_THROW(MAKERESULT(Module_Libnx, LibnxError_IoError));
            }

            // Prepare clean staging directory
            sd.DeleteDirectoryRecursively(config::AMS_STAGING_DIR);
            R_TRY(sd.CreateDirectoryRecursively(config::AMS_STAGING_DIR));

            // Extract ZIP into staging while checking user config preservation against real SD root
            p->NewTransfer(i18n::Get("Extracting Atmosphère..."));
            const Result unz = sphaira::thread::TransferUnzipAll(
                p,
                zip_path,
                &sd,
                config::AMS_STAGING_DIR,
                [&sd](const fs::FsPath& rel_name, fs::FsPath& /*out_path*/) -> bool {
                    const fs::FsPath real_sd_path = fs::AppendPath("/", rel_name);
                    const bool exists = sd.FileExists(real_sd_path);
                    return !logic::ShouldPreserveUserAmsFile(rel_name.s, exists);
                },
                sphaira::thread::Mode::SingleThreaded
            );
            sd.DeleteFile(zip_path);
            if (R_FAILED(unz)) {
                CleanupStaging(sd);
                return unz;
            }

            const bool has_hekate = sd.FileExists(config::HEKATE_INI_PATH);

            if (!fusee_url.empty()) {
                p->NewTransfer(i18n::Get("Downloading fusee.bin..."));
                const auto fdl = sphaira::curl::Api().ToFile(
                    sphaira::curl::Url{fusee_url},
                    sphaira::curl::Path{fusee_tmp},
                    sphaira::curl::OnProgress{p->OnDownloadProgressCallback()}
                );
                if (fdl.success) {
                    if (sd.DirExists(config::UPDATER_PAYLOAD_DIR)) {
                        const fs::FsPath dst = std::string{config::AMS_STAGING_DIR} + "/bootloader/payloads/fusee.bin";
                        sd.CreateDirectoryRecursivelyWithPath(dst);
                        p->CopyFile(&sd, fusee_tmp, dst, true);
                    }
                    // Only overwrite /atmosphere/reboot_payload.bin on non-Hekate setups so Hekate reboot stays intact
                    if (!has_hekate) {
                        const fs::FsPath dst = std::string{config::AMS_STAGING_DIR} + "/atmosphere/reboot_payload.bin";
                        sd.CreateDirectoryRecursivelyWithPath(dst);
                        p->CopyFile(&sd, fusee_tmp, dst, true);
                    }
                }
                sd.DeleteFile(fusee_tmp);
            }

#ifdef NOX_HAS_UPDATER_PAYLOAD
            if (has_hekate) {
                p->NewTransfer(i18n::Get("Preparing Nox Updater payload..."));
                R_TRY(WriteFileAtomic(sd, config::UPDATER_PAYLOAD_PATH,
                                      std::span<const u8>{NOX_UPDATER_PAYLOAD, sizeof(NOX_UPDATER_PAYLOAD)}));
                static constexpr u8 READY_BYTES[] = {'O', 'K', '\n'};
                R_TRY(WriteFileAtomic(sd, config::AMS_STAGING_READY, READY_BYTES));
                R_TRY(sd.Commit());
                *staged_for_payload = true;
                R_SUCCEED();
            }
#endif

            // Fallback when Hekate is absent (e.g. raw fusee.bin setup): apply staged files in HOS
            p->NewTransfer(i18n::Get("Applying Atmosphère..."));
            R_TRY(ApplyStagingInHos(sd));
            R_TRY(sd.Commit());
            R_SUCCEED();
        },
        [&svc, staged_for_payload](Result rc) {
            if (rc == Result_TransferCancelled) return;
            if (R_FAILED(rc)) {
                char buf[160];
                std::snprintf(buf, sizeof(buf), "%s (0x%08X)", i18n::Get("Atmosphère update failed").c_str(), rc);
                svc.toast(buf);
                return;
            }

            if (*staged_for_payload) {
                ModalRequest req;
                req.title = "Atmosphère";
                req.body = i18n::Get("Atmosphère staged! Reboot now to install via Nox Updater?");
                req.default_index = 0;
                req.buttons.push_back({i18n::Get("Reboot Now"), true, false, [&svc]() {
                    fs::FsNativeSd sd;
                    const Result arm_rc = R_SUCCEEDED(sd.GetFsOpenResult()) ? ArmHekateReboot(sd) : sd.GetFsOpenResult();
                    if (R_FAILED(arm_rc)) {
                        char buf[160];
                        std::snprintf(buf, sizeof(buf), "%s (0x%08X)",
                                      i18n::Get("Failed to arm Hekate reboot config").c_str(), arm_rc);
                        svc.toast(buf);
                        return;
                    }
                    if (svc.shutdown_modules) svc.shutdown_modules();
                    reboot::RequestForcedReboot();
                }});
                req.buttons.push_back({i18n::Get("Later"), false, false, []() {
                    fs::FsNativeSd sd;
                    if (R_SUCCEEDED(sd.GetFsOpenResult())) {
                        CleanupStaging(sd);
                    }
                }});
                svc.open_modal(std::move(req));
                return;
            }

            ModalRequest req;
            req.title = "Atmosphère";
            req.body = i18n::Get("Atmosphère updated! Reboot now?");
            req.default_index = 0;
            req.buttons.push_back({i18n::Get("Reboot Now"), true, false, [&svc]() {
                if (svc.shutdown_modules) svc.shutdown_modules();
                reboot::RequestForcedReboot();
            }});
            req.buttons.push_back({i18n::Get("Later"), false, false, nullptr});
            svc.open_modal(std::move(req));
        }
    );
    svc.run_progress(std::move(pbox));
}

void AtmosphereModule::Update(const ui::InputState& in, const Rect& /*area*/, Services& svc) {
    if (in.Pressed(HidNpadButton_Left)) {
        m_focused_btn = 0;
        return;
    }
    if (in.Pressed(HidNpadButton_Right)) {
        m_focused_btn = 1;
        return;
    }
    if (in.PressedOnce(HidNpadButton_Y)) {
        m_focused_btn = 0;
        if (!m_checking) {
            CheckLatestAsync(svc);
        }
        return;
    }
    if (in.PressedOnce(HidNpadButton_A)) {
        if (m_focused_btn == 0) {
            if (!m_checking) {
                CheckLatestAsync(svc);
            }
        } else {
            RequestUpdate(svc);
        }
        return;
    }
    if (in.touch_tap) {
        if (m_check_btn.Contains(in.touch_x, in.touch_y)) {
            m_focused_btn = 0;
            if (!m_checking) {
                CheckLatestAsync(svc);
            }
            return;
        }
        if (m_update_btn.Contains(in.touch_x, in.touch_y)) {
            m_focused_btn = 1;
            RequestUpdate(svc);
            return;
        }
    }
}

void AtmosphereModule::Draw(NVGcontext* vg, const Rect& area, Services& /*svc*/) {
    // Sub-bar
    ui::DrawText(vg, area.x, area.y + 18.0f, 18.0f, theme::TextTab(), "Atmosphere-NX/Atmosphere");
    m_check_btn  = Rect{area.x + area.w - 390.0f, area.y, 160.0f, 36.0f};
    m_update_btn = Rect{area.x + area.w - 220.0f, area.y, 220.0f, 36.0f};
    ui::DrawButton(vg, m_check_btn, i18n::Tr("Check Updates"),
                   ui::ButtonStyle::Default, m_focused_btn == 0);
    ui::DrawButton(vg, m_update_btn, i18n::Tr("Update Atmosphère"),
                   m_zip_url.empty() ? ui::ButtonStyle::Default : ui::ButtonStyle::Accent,
                   m_focused_btn == 1);

    ui::DrawLine(vg, area.x, area.y + 46.0f, area.x + area.w, area.y + 46.0f, 1.0f, theme::Divider());

    // Two clean Nyx version tiles
    const float ty = area.y + 62.0f;
    const float tw = (area.w - 18.0f) * 0.5f;
    const float th = 104.0f;
    const Rect left{area.x, ty, tw, th};
    const Rect right{area.x + tw + 18.0f, ty, tw, th};

    ui::DrawRectFill(vg, left.x, left.y, left.w, left.h, theme::CardBg());
    ui::DrawRectStroke(vg, left.x, left.y, left.w, left.h, 1.0f, theme::Border());
    ui::DrawText(vg, left.x + 20.0f, left.y + 28.0f, 13.0f, theme::TextMuted(), i18n::Tr("Installed (exosphere)"));
    ui::DrawText(vg, left.x + 20.0f, left.y + 66.0f, 28.0f, theme::Text(), m_installed_ver.c_str());

    ui::DrawRectFill(vg, right.x, right.y, right.w, right.h, theme::CardBg());
    ui::DrawRectStroke(vg, right.x, right.y, right.w, right.h,
                       m_update_available ? 2.0f : 1.0f,
                       m_update_available ? theme::Accent() : theme::Border());
    ui::DrawText(vg, right.x + 20.0f, right.y + 28.0f, 13.0f, theme::TextMuted(), i18n::Tr("Latest on GitHub"));
    const std::string& latest_show = m_latest_tag.empty() ? m_status_text : m_latest_tag;
    ui::DrawText(vg, right.x + 20.0f, right.y + 66.0f, 28.0f, m_update_available ? theme::Accent() : theme::Text(), latest_show.c_str());

    // Changelog & safety note box
    const float ny = ty + th + 18.0f;
    const float nh = area.h - (ny - area.y);
    ui::DrawRectFill(vg, area.x, ny, area.w, nh, theme::CardBg());
    ui::DrawRectStroke(vg, area.x, ny, area.w, nh, 1.0f, theme::Border());

    ui::DrawText(vg, area.x + 20.0f, ny + 26.0f, 14.0f, theme::Accent(), i18n::Tr("User configs (override_config.ini, hosts) are preserved."));
    ui::DrawLine(vg, area.x + 20.0f, ny + 44.0f, area.x + area.w - 20.0f, ny + 44.0f, 1.0f, theme::Divider());

    nvgSave(vg);
    nvgScissor(vg, area.x + 20.0f, ny + 52.0f, area.w - 40.0f, nh - 64.0f);
    if (ui::DefaultFontId() >= 0) nvgFontFaceId(vg, ui::DefaultFontId());
    else nvgFontFace(vg, "Standard");
    nvgFontSize(vg, 15.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
    nvgFillColor(vg, theme::TextTab());
    const std::string& notes = m_release_notes.empty() ? m_status_text : m_release_notes;
    nvgTextBox(vg, area.x + 20.0f, ny + 56.0f, area.w - 40.0f, notes.c_str(), nullptr);
    nvgRestore(vg);
}

std::vector<HintItem> AtmosphereModule::GetHints(const Services& /*svc*/) const {
    return {
        {"L/R", i18n::Get("Tabs")},
        {"A",   m_focused_btn == 0 ? i18n::Get("Check Updates") : i18n::Get("Update Atmosphère")},
        {"Y",   i18n::Get("Check Updates")},
        {"+",   i18n::Get("Exit")},
    };
}

} // namespace nox::features

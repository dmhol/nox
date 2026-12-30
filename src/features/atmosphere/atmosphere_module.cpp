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
#include <algorithm>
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
    ReadInstalledVersions();
}

void AtmosphereModule::OnAppShutdown(Services& /*svc*/) {
    m_stop.request_stop();
}

void AtmosphereModule::OnEnter(Services& svc) {
    ReadInstalledVersions();
    for (int i = 0; i < 2; ++i) {
        if (!m_states[i].checked_once && !m_states[i].checking) {
            CheckTargetAsync(static_cast<Target>(i), svc);
        }
    }
}

void AtmosphereModule::SwitchTarget(Target target) {
    if (m_target == target) {
        return;
    }
    m_target = target;
    m_touch_scrolling = false;
    m_focused_btn = ActiveState().update_available ? 1 : 0;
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
            log_write("[Updates] Restored bootloader/hekate_ipl.ini from backup\n");
        }
    }
}

void AtmosphereModule::ReadInstalledVersions() {
    // Atmosphère version via exosphere SPL
    u64 ver = 0;
    if (R_SUCCEEDED(splInitialize())) {
        if (R_SUCCEEDED(splGetConfig(static_cast<SplConfigItem>(65000), &ver))) {
            const u32 major = static_cast<u32>((ver >> 56) & 0xFF);
            const u32 minor = static_cast<u32>((ver >> 48) & 0xFF);
            const u32 micro = static_cast<u32>((ver >> 40) & 0xFF);
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%u.%u.%u", major, minor, micro);
            m_states[0].installed_ver = buf;
        }
        splExit();
    }

    // Nox version baked at build time
    m_states[1].installed_ver = std::string{"v"} + config::APP_VERSION_STR;
}

void AtmosphereModule::CheckTargetAsync(Target target, Services& svc) {
    const int idx = static_cast<int>(target);
    ReleaseState& st = m_states[idx];
    st.checking = true;
    st.checked_once = true;
    st.status_text = i18n::Get("Checking GitHub...");
    st.notes_dirty = true;

    const char* api_url = (target == Target::Atmosphere)
        ? config::AMS_LATEST_API_URL
        : config::SELF_LATEST_API_URL;

    sphaira::curl::Api().ToMemoryAsync(
        sphaira::curl::Url{api_url},
        sphaira::curl::StopToken{m_stop.get_token()},
        sphaira::curl::OnComplete{[this, target, &svc](sphaira::curl::ApiResult& res) {
            ReleaseState& s = m_states[static_cast<int>(target)];
            s.checking = false;
            if (!res.success || res.data.empty()) {
                s.status_text = i18n::Get("Failed to check GitHub");
                s.notes_dirty = true;
                return;
            }

            yyjson_doc* doc = yyjson_read(reinterpret_cast<const char*>(res.data.data()), res.data.size(), 0);
            if (!doc) {
                s.status_text = i18n::Get("Failed to check GitHub");
                s.notes_dirty = true;
                return;
            }
            ON_SCOPE_EXIT(yyjson_doc_free(doc));

            yyjson_val* root = yyjson_doc_get_root(doc);
            if (const char* tag = yyjson_get_str(yyjson_obj_get(root, "tag_name"))) {
                s.latest_tag = tag;
            }
            if (const char* body = yyjson_get_str(yyjson_obj_get(root, "body"))) {
                s.release_notes = body;
                if (s.release_notes.size() > 16384) {
                    s.release_notes.resize(16384);
                    s.release_notes += "\n...";
                }
                s.scroll_y = 0.0f;
                s.notes_dirty = true;
            }

            s.primary_url.clear();
            s.secondary_url.clear();
            yyjson_val* assets = yyjson_obj_get(root, "assets");
            size_t aidx = 0, amax = 0;
            yyjson_val* item = nullptr;
            yyjson_arr_foreach(assets, aidx, amax, item) {
                const char* name = yyjson_get_str(yyjson_obj_get(item, "name"));
                const char* url  = yyjson_get_str(yyjson_obj_get(item, "browser_download_url"));
                if (!name || !url) continue;
                const std::string lower = logic::ToLowerAscii(name);
                if (target == Target::Atmosphere) {
                    if (lower.starts_with("atmosphere-") && logic::EndsWithIC(lower, ".zip")) {
                        s.primary_url = url;
                    } else if (lower == "fusee.bin") {
                        s.secondary_url = url;
                    }
                } else {
                    if (logic::EndsWithIC(lower, ".nro")) {
                        s.primary_url = url;
                    }
                }
            }

            s.update_available = logic::IsVersionNewer(s.installed_ver, s.latest_tag);
            s.status_text = s.update_available ? i18n::Get("Update available") : i18n::Get("Up to date");
            s.notes_dirty = true;
            if (m_target == target) {
                m_focused_btn = s.update_available ? 1 : 0;
            }
            (void)svc;
        }}
    );
}

void AtmosphereModule::RequestUpdate(Services& svc) {
    const ReleaseState& st = ActiveState();
    if (st.checking) {
        return;
    }
    if (st.primary_url.empty()) {
        svc.toast(i18n::Get("Failed to check GitHub"));
        return;
    }

    const Target cur_target = m_target;
    if (!st.update_available) {
        ModalRequest req;
        req.title = (cur_target == Target::Atmosphere)
            ? i18n::Get("Reinstall Atmosphère?")
            : i18n::Get("Reinstall Nox?");
        req.body = i18n::Get("Installed version is already up to date:") + " " +
                   st.installed_ver + " (" + st.latest_tag + ").\n" +
                   i18n::Get("Are you sure you want to reinstall?");
        req.default_index = 1;
        req.buttons.push_back({i18n::Get("Reinstall"), true, false, [this, cur_target, &svc]() {
            if (cur_target == Target::Atmosphere) {
                StartAtmosphereUpdate(svc);
            } else {
                StartNoxUpdate(svc);
            }
        }});
        req.buttons.push_back({i18n::Get("Cancel"), false, false, nullptr});
        svc.open_modal(std::move(req));
        return;
    }

    if (cur_target == Target::Atmosphere) {
        StartAtmosphereUpdate(svc);
    } else {
        StartNoxUpdate(svc);
    }
}

void AtmosphereModule::StartAtmosphereUpdate(Services& svc) {
    const ReleaseState& st = m_states[0];
    if (st.primary_url.empty()) {
        svc.toast(i18n::Get("Failed to check GitHub"));
        return;
    }

    svc.storage.RefreshSpace();
    if (svc.storage.SdFree() > 0 && svc.storage.SdFree() < MIN_AMS_FREE_BYTES) {
        svc.toast(i18n::Get("Not enough free space on microSD (need 150 MB)"));
        return;
    }

    const std::string zip_url = st.primary_url;
    const std::string fusee_url = st.secondary_url;
    const std::string tag = st.latest_tag;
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

            sd.DeleteDirectoryRecursively(config::AMS_STAGING_DIR);
            R_TRY(sd.CreateDirectoryRecursively(config::AMS_STAGING_DIR));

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

void AtmosphereModule::StartNoxUpdate(Services& svc) {
    const ReleaseState& st = m_states[1];
    if (st.primary_url.empty()) {
        svc.toast(i18n::Get("Failed to check GitHub"));
        return;
    }

    const std::string nro_url = st.primary_url;
    const std::string tag = st.latest_tag;
    const std::string dest_path = logic::ResolveSelfUpdateDest(svc.exe_path.toString(), config::DEFAULT_NRO_PATH);

    auto pbox = std::make_unique<sphaira::ui::ProgressBox>(
        0,
        "Nox " + tag,
        config::SELF_GITHUB_OWNER + std::string{"/"} + config::SELF_GITHUB_REPO,
        [nro_url, dest_path](sphaira::ui::ProgressBox* p) -> Result {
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

            // Atomic swap over currently running binary (/switch/nox/nox.nro or /hbmenu.nro)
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
            R_SUCCEED();
        },
        [&svc, dest_path](Result rc) {
            if (rc == Result_TransferCancelled) return;
            if (R_FAILED(rc)) {
                svc.toast(i18n::Get("Self-update failed"));
                return;
            }
            svc.toast(i18n::Get("Nox updated! Restarting..."));
            svc.launch_nro(dest_path, sphaira::CpuCoreMode::Three);
        }
    );
    svc.run_progress(std::move(pbox));
}

void AtmosphereModule::Update(const ui::InputState& in, const Rect& /*area*/, Services& svc) {
    ReleaseState& st = ActiveState();

    // Touch drag scrolling inside changelog box
    if (in.touch_down) {
        if (!m_touch_scrolling && m_notes_rect.Contains(in.touch_x, in.touch_y)) {
            m_touch_scrolling = true;
            m_touch_last_y = in.touch_y;
        } else if (m_touch_scrolling) {
            const float dy = in.touch_y - m_touch_last_y;
            m_touch_last_y = in.touch_y;
            if (st.max_scroll > 0.0f) {
                st.scroll_y = std::clamp(st.scroll_y - dy, 0.0f, st.max_scroll);
            }
        }
    } else {
        m_touch_scrolling = false;
    }

    // Smooth button / stick scrolling for changelog
    if (st.max_scroll > 0.0f) {
        constexpr float SCROLL_SPEED = 7.5f;
        const float page_step = std::max(80.0f, m_notes_rect.h * 0.8f);
        if (in.held & (HidNpadButton_Down | HidNpadButton_StickRDown)) {
            st.scroll_y = std::min(st.max_scroll, st.scroll_y + SCROLL_SPEED);
        } else if (in.held & (HidNpadButton_Up | HidNpadButton_StickRUp)) {
            st.scroll_y = std::max(0.0f, st.scroll_y - SCROLL_SPEED);
        }
        if (in.Pressed(HidNpadButton_ZR)) {
            st.scroll_y = std::min(st.max_scroll, st.scroll_y + page_step);
        } else if (in.Pressed(HidNpadButton_ZL)) {
            st.scroll_y = std::max(0.0f, st.scroll_y - page_step);
        }
    }

    if (in.PressedOnce(HidNpadButton_X)) {
        SwitchTarget(m_target == Target::Atmosphere ? Target::Nox : Target::Atmosphere);
        return;
    }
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
        if (!st.checking) {
            CheckTargetAsync(m_target, svc);
        }
        return;
    }
    if (in.PressedOnce(HidNpadButton_A)) {
        if (m_focused_btn == 0) {
            if (!st.checking) {
                CheckTargetAsync(m_target, svc);
            }
        } else {
            RequestUpdate(svc);
        }
        return;
    }
    if (in.touch_tap) {
        if (m_tab_ams_btn.Contains(in.touch_x, in.touch_y)) {
            SwitchTarget(Target::Atmosphere);
            return;
        }
        if (m_tab_nox_btn.Contains(in.touch_x, in.touch_y)) {
            SwitchTarget(Target::Nox);
            return;
        }
        if (m_check_btn.Contains(in.touch_x, in.touch_y)) {
            m_focused_btn = 0;
            if (!st.checking) {
                CheckTargetAsync(m_target, svc);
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
    ReleaseState& st = ActiveState();
    const bool is_ams = (m_target == Target::Atmosphere);

    // Sub-bar left: Atmosphere / Nox switcher
    m_tab_ams_btn = Rect{area.x, area.y, 160.0f, 36.0f};
    m_tab_nox_btn = Rect{area.x + 170.0f, area.y, 120.0f, 36.0f};
    ui::DrawButton(vg, m_tab_ams_btn, "Atmosphère",
                   is_ams ? ui::ButtonStyle::Selected : ui::ButtonStyle::Default, false);
    if (is_ams) {
        ui::DrawRectFill(vg, m_tab_ams_btn.x, m_tab_ams_btn.y + m_tab_ams_btn.h - 2.0f,
                         m_tab_ams_btn.w, 2.0f, theme::Accent());
    }
    if (m_states[0].update_available) {
        ui::DrawRectFill(vg, m_tab_ams_btn.x + m_tab_ams_btn.w - 12.0f, m_tab_ams_btn.y + 6.0f,
                         6.0f, 6.0f, theme::Accent());
    }

    ui::DrawButton(vg, m_tab_nox_btn, "Nox",
                   !is_ams ? ui::ButtonStyle::Selected : ui::ButtonStyle::Default, false);
    if (!is_ams) {
        ui::DrawRectFill(vg, m_tab_nox_btn.x, m_tab_nox_btn.y + m_tab_nox_btn.h - 2.0f,
                         m_tab_nox_btn.w, 2.0f, theme::Accent());
    }
    if (m_states[1].update_available) {
        ui::DrawRectFill(vg, m_tab_nox_btn.x + m_tab_nox_btn.w - 12.0f, m_tab_nox_btn.y + 6.0f,
                         6.0f, 6.0f, theme::Accent());
    }

    // Sub-bar right: Check Updates & Update buttons
    m_check_btn  = Rect{area.x + area.w - 390.0f, area.y, 160.0f, 36.0f};
    m_update_btn = Rect{area.x + area.w - 220.0f, area.y, 220.0f, 36.0f};
    ui::DrawButton(vg, m_check_btn, i18n::Tr("Check Updates"),
                   ui::ButtonStyle::Default, m_focused_btn == 0);
    const char* upd_label = is_ams ? i18n::Tr("Update Atmosphère") : i18n::Tr("Update Nox");
    ui::DrawButton(vg, m_update_btn, upd_label,
                   st.primary_url.empty() ? ui::ButtonStyle::Default : ui::ButtonStyle::Accent,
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
    ui::DrawText(vg, left.x + 20.0f, left.y + 28.0f, 13.0f, theme::TextMuted(),
                 is_ams ? i18n::Tr("Installed (exosphere)") : i18n::Tr("Installed"));
    ui::DrawText(vg, left.x + 20.0f, left.y + 66.0f, 28.0f, theme::Text(), st.installed_ver.c_str());

    ui::DrawRectFill(vg, right.x, right.y, right.w, right.h, theme::CardBg());
    ui::DrawRectStroke(vg, right.x, right.y, right.w, right.h,
                       st.update_available ? 2.0f : 1.0f,
                       st.update_available ? theme::Accent() : theme::Border());
    ui::DrawText(vg, right.x + 20.0f, right.y + 28.0f, 13.0f, theme::TextMuted(), i18n::Tr("Latest on GitHub"));
    const std::string& latest_show = st.latest_tag.empty() ? st.status_text : st.latest_tag;
    ui::DrawText(vg, right.x + 20.0f, right.y + 66.0f, 28.0f,
                 st.update_available ? theme::Accent() : theme::Text(), latest_show.c_str());

    // Changelog & safety note box
    const float ny = ty + th + 18.0f;
    const float nh = area.h - (ny - area.y);
    ui::DrawRectFill(vg, area.x, ny, area.w, nh, theme::CardBg());
    ui::DrawRectStroke(vg, area.x, ny, area.w, nh, 1.0f, theme::Border());

    const char* info_line = is_ams
        ? i18n::Tr("User configs (override_config.ini, hosts) are preserved.")
        : i18n::Tr("Updates in place and restarts automatically.");
    ui::DrawText(vg, area.x + 20.0f, ny + 26.0f, 14.0f, theme::Accent(), info_line);
    ui::DrawLine(vg, area.x + 20.0f, ny + 44.0f, area.x + area.w - 20.0f, ny + 44.0f, 1.0f, theme::Divider());

    m_notes_rect = Rect{area.x + 20.0f, ny + 52.0f, area.w - 50.0f, nh - 64.0f};
    const bool has_release_notes = !st.release_notes.empty();
    const std::string& notes = has_release_notes ? st.release_notes : st.status_text;

    nvgSave(vg);
    nvgScissor(vg, m_notes_rect.x, m_notes_rect.y, m_notes_rect.w, m_notes_rect.h);
    ui::BindTextFont(vg, has_release_notes ? ui::TextFont::Monospace : ui::TextFont::Standard);
    nvgFontSize(vg, 15.0f);
    nvgTextLineHeight(vg, 1.35f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
    nvgFillColor(vg, theme::TextTab());

    if (st.notes_dirty || st.notes_width_cached != m_notes_rect.w) {
        float bounds[4] = {};
        nvgTextBoxBounds(vg, m_notes_rect.x, m_notes_rect.y + 4.0f, m_notes_rect.w, notes.c_str(), nullptr, bounds);
        const float content_h = bounds[3] - bounds[1];
        st.max_scroll = std::max(0.0f, content_h - m_notes_rect.h + 16.0f);
        st.scroll_y = std::clamp(st.scroll_y, 0.0f, st.max_scroll);
        st.notes_width_cached = m_notes_rect.w;
        st.notes_dirty = false;
    }

    nvgTextBox(vg, m_notes_rect.x, m_notes_rect.y + 4.0f - st.scroll_y, m_notes_rect.w, notes.c_str(), nullptr);
    nvgRestore(vg);

    if (st.max_scroll > 1.0f) {
        const float sb_x = area.x + area.w - 14.0f;
        const float sb_y = m_notes_rect.y + 2.0f;
        const float sb_h = m_notes_rect.h - 4.0f;
        const float total_h = m_notes_rect.h + st.max_scroll;
        const float thumb_h = std::max(28.0f, sb_h * (m_notes_rect.h / total_h));
        const float ratio = st.scroll_y / st.max_scroll;
        const float thumb_y = sb_y + ratio * (sb_h - thumb_h);

        ui::DrawRectFill(vg, sb_x, sb_y, 4.0f, sb_h, theme::Divider());
        ui::DrawRectFill(vg, sb_x, thumb_y, 4.0f, thumb_h, theme::Accent());
    }
}

std::vector<HintItem> AtmosphereModule::GetHints(const Services& /*svc*/) const {
    const bool is_ams = (m_target == Target::Atmosphere);
    return {
        {"L/R", i18n::Get("Tabs")},
        {"X",   is_ams ? "Nox" : "Atmosphère"},
        {"↑↓",  i18n::Get("Scroll")},
        {"A",   m_focused_btn == 0
                    ? i18n::Get("Check Updates")
                    : (is_ams ? i18n::Get("Update Atmosphère") : i18n::Get("Update Nox"))},
        {"Y",   i18n::Get("Check Updates")},
        {"+",   i18n::Get("Exit")},
    };
}

} // namespace nox::features

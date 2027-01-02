#include "features/mtp/mtp_module.hpp"
#include "features/mtp/mtp_vfs.hpp"
#include "app.hpp"
#include "app_config.hpp"
#include "core/i18n.hpp"
#include "fs.hpp"
#include "log.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"
#include "utils/utils.hpp"

#include <haze.h>
#include <atomic>
#include <cmath>
#include <memory>
#include <numbers>

namespace nox::features {
namespace {

constexpr u16 SWITCH_MTP_VID = 0x057E;
constexpr u16 SWITCH_MTP_PID = 0x201D;

mtp_vfs::InstallHooks g_hooks{};
std::atomic_bool g_usb_session_open{false};
std::shared_ptr<mtp_vfs::InstallFsProxy> g_install_sd_fs{};
std::shared_ptr<mtp_vfs::InstallFsProxy> g_install_nand_fs{};
haze::FsEntries g_haze_entries{};

void HazeCallback(const haze::CallbackData* data) {
    if (!data) return;
    if (data->type == haze::CallbackType_OpenSession) {
        g_usb_session_open.store(true);
        if (g_install_sd_fs) g_install_sd_fs->Reset();
        if (g_install_nand_fs) g_install_nand_fs->Reset();
    } else if (data->type == haze::CallbackType_CloseSession) {
        g_usb_session_open.store(false);
        if (g_install_sd_fs) g_install_sd_fs->Reset();
        if (g_install_nand_fs) g_install_nand_fs->Reset();
    }
}

// A short read, such as a thumbnail in Explorer, opens no window.
constexpr u64 COPY_SHOWN_AFTER_NS = 300'000'000ULL;

u64 NowNs() {
    return armTicksToNs(armGetSystemTick());
}

std::string CountText(u64 files) {
    return i18n::Get("Files") + ": " + std::to_string(files);
}

std::string CountText(const logic::TransferState& t) {
    return CountText(t.files) + "  ·  " + sphaira::utils::formatSizeStorage(static_cast<u64>(t.bytes));
}

} // namespace

MtpModule::MtpModule() : m_activity{std::make_shared<mtp_vfs::Activity>()} {}

void MtpModule::OnAppStart(Services& svc) {
    m_svc = &svc;
    if (svc.settings.mtp_autostart) {
        StartServer(svc);
    }
}

void MtpModule::OnAppShutdown(Services& /*svc*/) {
    StopServer();
    m_svc = nullptr;
}

void MtpModule::TickBackground(Services& svc) {
    m_usb_connected = m_running && g_usb_session_open.load();
    if (m_running) {
        ShowCopying(svc);
    }
}

void MtpModule::ShowCopying(Services& svc) {
    const u64 now = NowNs();
    const auto state = m_activity->Transfer();
    if (!state.InBatch(now) || state.cancelled || now - state.began_ns < COPY_SHOWN_AFTER_NS || svc.has_active_progress()) {
        return;
    }

    svc.run_progress(std::make_unique<sphaira::ui::ProgressBox>(
        0, i18n::Get(state.to_switch ? "Copying to microSD..." : "Copying to PC..."), std::string{logic::ParentFolder(state.path)},
        [activity = m_activity](sphaira::ui::ProgressBox* pbox) -> Result {
            sphaira::App::SetAutoSleepDisabled(true);
            ON_SCOPE_EXIT(sphaira::App::SetAutoSleepDisabled(false));
            while (true) {
                const auto t = activity->Transfer();
                if (!t.InBatch(NowNs())) {
                    R_SUCCEED();
                }
                if (pbox->ShouldExit()) {
                    activity->Cancel();
                    R_THROW(Result_TransferCancelled);
                }
                pbox->SetActionName(i18n::Get(t.to_switch ? "Copying to microSD..." : "Copying to PC..."));
                pbox->SetFile(std::string{logic::ParentFolder(t.path)}, std::string{logic::FileName(t.path)},
                              t.offset, t.size, t.speed, CountText(t));
                svcSleepThread(50'000'000);
            }
        },
        [activity = m_activity, &svc](Result rc) {
            if (const auto t = activity->Transfer(); R_SUCCEEDED(rc) && t.files) {
                svc.toast(i18n::Get("Copied") + "  ·  " + CountText(t));
            }
            if (svc.refresh_files) svc.refresh_files();
        }));
}

bool MtpModule::StartServer(Services& svc) {
    if (m_running) return true;

    m_svc = &svc;
    g_usb_session_open.store(false);

    auto on_nro_change = [&svc](const char* /*path*/) {
        svc.PostUi([&svc]() {
            if (svc.refresh_apps) svc.refresh_apps();
        });
    };

    g_haze_entries.clear();
    g_haze_entries.emplace_back(std::make_shared<mtp_vfs::SdFsProxy>(
        std::make_unique<fs::FsNativeSd>(), "", "microSD", std::move(on_nro_change), m_activity));
    g_install_sd_fs = std::make_shared<mtp_vfs::InstallFsProxy>("install_sd", "Install (SD)", true, &g_hooks);
    g_haze_entries.emplace_back(g_install_sd_fs);
    g_install_nand_fs = std::make_shared<mtp_vfs::InstallFsProxy>("install_nand", "Install (NAND)", false, &g_hooks);
    g_haze_entries.emplace_back(g_install_nand_fs);

    g_hooks.ResetAndEnable(
        [this, &svc](const char* name, bool to_sd) {
            const std::string target = to_sd ? i18n::Get("microSD") : i18n::Get("Switch NAND");
            return m_installer.Begin(svc, i18n::Get("Installing via MTP...") + " [" + target + "]", name, to_sd);
        },
        [this](const void* buf, size_t sz) {
            return m_installer.Write(buf, sz);
        },
        [this]() {
            return m_installer.Finish();
        }
    );

    const std::string ver = std::string{"Nox/"} + config::APP_VERSION_STR;
    if (!haze::Initialize(HazeCallback, g_haze_entries, SWITCH_MTP_VID, SWITCH_MTP_PID, ver.c_str())) {
        log_write("[MTP] haze::Initialize failed\n");
        g_hooks.DisableAndWait();
        g_install_sd_fs.reset();
        g_install_nand_fs.reset();
        g_haze_entries.clear();
        return false;
    }

    m_running = true;
    log_write("[MTP] started (microSD, Install (SD), Install (NAND))\n");
    return true;
}

void MtpModule::StopServer() {
    m_installer.Cancel();
    g_hooks.DisableAndWait();

    if (!m_running) {
        return;
    }

    haze::Exit();
    m_running = false;
    m_usb_connected = false;
    g_usb_session_open.store(false);
    g_install_sd_fs.reset();
    g_install_nand_fs.reset();
    g_haze_entries.clear();
    log_write("[MTP] stopped\n");
}

void MtpModule::Update(const ui::InputState& in, const Rect& /*area*/, Services& svc) {
    const auto toggle = [this, &svc]() {
        if (m_running) {
            StopServer();
        } else if (!StartServer(svc)) {
            svc.toast(i18n::Get("Failed to start MTP server"));
        }
    };

    if (in.PressedOnce(HidNpadButton_A)) {
        toggle();
    } else if (in.touch_tap && m_toggle_btn.Contains(in.touch_x, in.touch_y)) {
        toggle();
    }
}

void MtpModule::Draw(NVGcontext* vg, const Rect& area, Services& /*svc*/) {
    // Top Status Banner Card
    const float banner_h = 114.0f;
    ui::DrawRectFill(vg, area.x, area.y, area.w, banner_h, theme::CardBg());
    ui::DrawRectStroke(vg, area.x, area.y, area.w, banner_h, 1.0f, theme::Border());

    const char* title = !m_running
        ? i18n::Tr("MTP Disabled")
        : (m_usb_connected ? i18n::Tr("USB Connected") : i18n::Tr("Waiting for USB cable"));
    const char* subtitle = m_running
        ? i18n::Tr("MTP Active — connect USB cable to PC")
        : "Press A to enable USB MTP";
    const NVGcolor dot_col = !m_running
        ? theme::TextMuted()
        : (m_usb_connected ? theme::Accent() : theme::Amber());

    ui::DrawRectFill(vg, area.x + 22.0f, area.y + 34.0f, 12.0f, 12.0f, dot_col);
    ui::DrawText(vg, area.x + 44.0f, area.y + 40.0f, 24.0f, dot_col, title);
    ui::DrawTextTruncated(vg, area.x + 22.0f, area.y + 78.0f, area.w - 280.0f, 15.0f, theme::TextMuted(), subtitle);

    m_toggle_btn = {area.x + area.w - 230.0f, area.y + (banner_h - 46.0f) * 0.5f, 208.0f, 46.0f};
    ui::DrawButton(vg, m_toggle_btn,
                   m_running ? i18n::Tr("Disable MTP") : i18n::Tr("Enable MTP"),
                   m_running ? ui::ButtonStyle::Danger : ui::ButtonStyle::Accent,
                   true);

    // 3 Exposed PC Drives (flat square Hekate Nyx tiles)
    struct DriveTile {
        const char* name;
        const char* tag;
        const char* desc;
        bool highlight;
    };

    const DriveTile drives[3] = {
        {"microSD",       "SDMC", i18n::Tr("Full read/write access to microSD"), false},
        {"Install (SD)",  "YATI", i18n::Tr("Drop NSP / NSZ / XCI / XCZ → microSD"), true},
        {"Install (NAND)","YATI", i18n::Tr("Drop NSP / NSZ / XCI / XCZ → Switch NAND"), true},
    };

    const float gap = 16.0f;
    const float tile_y = area.y + banner_h + 20.0f;
    const float tile_w = (area.w - gap * 2.0f) / 3.0f;
    const float tile_h = 186.0f;

    for (int i = 0; i < 3; ++i) {
        const float tx = area.x + i * (tile_w + gap);
        ui::DrawRectFill(vg, tx, tile_y, tile_w, tile_h, theme::CardBg());
        ui::DrawRectStroke(vg, tx, tile_y, tile_w, tile_h,
                           (m_running && drives[i].highlight) ? 1.5f : 1.0f,
                           (m_running && drives[i].highlight) ? theme::BorderStrong() : theme::Border());

        ui::DrawRectFill(vg, tx + 20.0f, tile_y + 22.0f, 56.0f, 24.0f,
                         drives[i].highlight ? theme::AccentBg() : theme::BarBg());
        ui::DrawRectStroke(vg, tx + 20.0f, tile_y + 22.0f, 56.0f, 24.0f, 1.0f,
                           drives[i].highlight ? theme::Accent() : theme::Border());
        ui::DrawText(vg, tx + 48.0f, tile_y + 34.0f, 12.0f,
                     drives[i].highlight ? theme::Accent() : theme::TextMuted(),
                     drives[i].tag, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);

        ui::DrawText(vg, tx + 20.0f, tile_y + 76.0f, 22.0f,
                     m_running ? theme::Text() : theme::TextMuted(), drives[i].name);
        ui::DrawTextTruncated(vg, tx + 20.0f, tile_y + 114.0f, tile_w - 40.0f, 14.0f,
                              theme::TextMuted(), drives[i].desc);

        ui::DrawLine(vg, tx + 20.0f, tile_y + tile_h - 40.0f, tx + tile_w - 20.0f, tile_y + tile_h - 40.0f, 1.0f, theme::Divider());
        ui::DrawText(vg, tx + 20.0f, tile_y + tile_h - 20.0f, 13.0f,
                     m_running ? theme::Accent() : theme::TextMuted(),
                     m_running ? "READY" : "OFFLINE");
    }

    float foot_y = tile_y + tile_h + 18.0f;
    if (m_activity->DeletedFiles().visible) {
        DrawDeleted(vg, {area.x, foot_y, area.w, 84.0f});
        foot_y += 84.0f + 16.0f;
    }

    const std::string last_file = m_installer.LastFile();
    if (!last_file.empty()) {
        ui::DrawRectFill(vg, area.x, foot_y, area.w, 54.0f, theme::CardBg());
        ui::DrawRectStroke(vg, area.x, foot_y, area.w, 54.0f, 1.0f, theme::Border());
        ui::DrawTextTruncated(vg, area.x + 20.0f, foot_y + 27.0f, area.w - 40.0f, 15.0f,
                              theme::TextMuted(), "Last MTP transfer: " + last_file);
    }
}

void MtpModule::DrawDeleted(NVGcontext* vg, const Rect& r) {
    const auto deleted = m_activity->DeletedFiles();
    ui::DrawRectFill(vg, r.x, r.y, r.w, r.h, theme::CardBg());
    ui::DrawRectStroke(vg, r.x, r.y, r.w, r.h, 1.0f, deleted.running ? theme::BorderStrong() : theme::Border());

    const float text_y = r.y + 28.0f;
    ui::DrawText(vg, r.x + 20.0f, text_y, 18.0f, theme::Text(), i18n::Tr(deleted.running ? "Deleting..." : "Deleted"));
    ui::DrawText(vg, r.x + r.w - 20.0f, text_y, 15.0f, theme::Accent(), CountText(deleted.files).c_str(),
                 NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
    if (deleted.running) {
        ui::DrawText(vg, r.x + r.w * 0.5f, text_y, 14.0f, theme::TextMuted(),
                     i18n::Tr("Free space grows as files are deleted"), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    }

    // How many are left is not known, so the bar only shows that it goes on.
    const float bar_x = r.x + 20.0f;
    const float bar_y = r.y + 54.0f;
    const float bar_w = r.w - 40.0f;
    constexpr float BAR_H = 8.0f;
    ui::DrawProgressBar(vg, bar_x, bar_y, bar_w, BAR_H, deleted.running ? 0.0f : 1.0f);
    if (deleted.running) {
        constexpr u64 PERIOD_NS = 2'200'000'000ULL;
        const float phase = 2.0f * std::numbers::pi_v<float> * static_cast<float>(NowNs() % PERIOD_NS) / static_cast<float>(PERIOD_NS);
        const float segment_w = bar_w * 0.18f;
        ui::DrawRectFill(vg, bar_x + (bar_w - segment_w) * (1.0f - std::cos(phase)) * 0.5f, bar_y, segment_w, BAR_H, theme::Accent());
    }
}

std::vector<HintItem> MtpModule::GetHints(const Services& /*svc*/) const {
    return {
        {"L/R", i18n::Get("Tabs")},
        {"A",   m_running ? i18n::Get("Disable MTP") : i18n::Get("Enable MTP")},
        {"+",   i18n::Get("Exit")},
    };
}

} // namespace nox::features

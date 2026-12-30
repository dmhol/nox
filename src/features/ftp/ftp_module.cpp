#include "features/ftp/ftp_module.hpp"
#include "core/i18n.hpp"
#include "core/logic/nox_logic.hpp"
#include "fs.hpp"
#include "log.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"
#include "utils/thread.hpp"

#include <ftpsrv.h>
#include <ftpsrv_vfs.h>
#include <nx/vfs_nx.h>
#include <nx/utils.h>
#include <minIni.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <vector>

namespace nox::features {
namespace {

using OnInstallStart = std::function<bool(const char*)>;
using OnInstallWrite = std::function<bool(const void*, size_t)>;
using OnInstallClose = std::function<void()>;

struct FtpInstallBridge {
    Mutex mutex{};
    CondVar cv{};
    std::deque<std::string> queue{};
    OnInstallStart on_start{};
    OnInstallWrite on_write{};
    OnInstallClose on_close{};
    bool in_progress{false};
    u32 in_flight{0};
};

struct VfsInstallUser {
    char* path;
    int valid;
};

FtpInstallBridge g_bridge{};
std::atomic_bool g_install_enabled{false};
std::atomic_bool g_should_exit{false};
FtpSrvConfig g_ftp_cfg{};
std::vector<VfsNxCustomPath> g_custom_vfs{};
Thread g_ftp_thread{};
Services* g_ftp_svc{nullptr};

struct BridgeGuard {
    BridgeGuard() {
        SCOPED_MUTEX(&g_bridge.mutex);
        if (!g_install_enabled.load()) return;
        m_active = true;
        g_bridge.in_flight++;
    }
    ~BridgeGuard() {
        if (!m_active) return;
        SCOPED_MUTEX(&g_bridge.mutex);
        g_bridge.in_flight--;
        condvarWakeAll(&g_bridge.cv);
    }
    explicit operator bool() const { return m_active; }

private:
    bool m_active{false};
};

void TryStartNextQueued() {
    BridgeGuard guard;
    if (!guard) return;

    OnInstallStart on_start;
    std::string path;
    {
        SCOPED_MUTEX(&g_bridge.mutex);
        if (g_bridge.in_progress || g_bridge.queue.empty()) return;
        on_start = g_bridge.on_start;
        path = g_bridge.queue.front();
    }

    if (!on_start || !on_start(path.c_str())) {
        SCOPED_MUTEX(&g_bridge.mutex);
        g_bridge.queue.clear();
        return;
    }

    SCOPED_MUTEX(&g_bridge.mutex);
    g_bridge.in_progress = true;
}

int vfs_install_open(void* user, const char* path, enum FtpVfsOpenMode mode) {
    {
        SCOPED_MUTEX(&g_bridge.mutex);
        auto* data = static_cast<VfsInstallUser*>(user);
        data->valid = 0;
        data->path = nullptr;

        if (mode != FtpVfsOpenMode_WRITE || !g_install_enabled.load()) {
            errno = EACCES;
            return -1;
        }
        if (!path || !logic::IsInstallableGameExt(path)) {
            errno = EINVAL;
            return -1;
        }
        if (std::find(g_bridge.queue.cbegin(), g_bridge.queue.cend(), path) != g_bridge.queue.cend()) {
            errno = EEXIST;
            return -1;
        }

        g_bridge.queue.emplace_back(path);
        data->path = strdup(path);
        data->valid = 1;
    }

    TryStartNextQueued();
    return 0;
}

int vfs_install_read(void* /*user*/, void* /*buf*/, size_t /*size*/) { errno = EACCES; return -1; }
int vfs_install_seek(void* /*user*/, const void* /*buf*/, size_t /*size*/, size_t /*off*/) { errno = ESPIPE; return -1; }
int vfs_install_isfile_open(void* user) { SCOPED_MUTEX(&g_bridge.mutex); return static_cast<VfsInstallUser*>(user)->valid; }
int vfs_install_isfile_ready(void* user) {
    SCOPED_MUTEX(&g_bridge.mutex);
    auto* data = static_cast<VfsInstallUser*>(user);
    return !g_bridge.queue.empty() && data->path && g_bridge.queue.front() == data->path;
}

int vfs_install_write(void* user, const void* buf, size_t size) {
    BridgeGuard guard;
    if (!guard) { errno = EACCES; return -1; }

    OnInstallWrite on_write;
    {
        SCOPED_MUTEX(&g_bridge.mutex);
        if (!static_cast<VfsInstallUser*>(user)->valid) { errno = EACCES; return -1; }
        on_write = g_bridge.on_write;
    }
    if (!on_write || !on_write(buf, size)) { errno = EIO; return -1; }
    return static_cast<int>(size);
}

int vfs_install_close(void* user) {
    {
        auto* data = static_cast<VfsInstallUser*>(user);
        if (data->valid && data->path) {
            OnInstallClose on_close;
            bool queued = false;
            {
                SCOPED_MUTEX(&g_bridge.mutex);
                const auto it = std::find(g_bridge.queue.cbegin(), g_bridge.queue.cend(), data->path);
                queued = (it != g_bridge.queue.cend());
                if (queued && it == g_bridge.queue.cbegin()) {
                    on_close = g_bridge.on_close;
                }
            }
            if (on_close) {
                BridgeGuard guard;
                if (guard) on_close();
            }
            if (queued) {
                SCOPED_MUTEX(&g_bridge.mutex);
                const auto it = std::find(g_bridge.queue.cbegin(), g_bridge.queue.cend(), data->path);
                if (it != g_bridge.queue.cend()) {
                    if (it == g_bridge.queue.cbegin()) g_bridge.in_progress = false;
                    g_bridge.queue.erase(it);
                }
            }
            std::free(data->path);
            data->path = nullptr;
            data->valid = 0;
        }
        std::memset(data, 0, sizeof(*data));
    }
    TryStartNextQueued();
    return 0;
}

int vfs_install_opendir(void*, const char*) { return 0; }
const char* vfs_install_readdir(void*, void*) { return nullptr; }
int vfs_install_dirlstat(void*, const void*, const char*, struct stat* st) {
    st->st_nlink = 1;
    st->st_mode = S_IFDIR | S_IRUSR | S_IRGRP | S_IROTH;
    return 0;
}
int vfs_install_isdir_open(void*) { return 1; }
int vfs_install_closedir(void*) { return 0; }
int vfs_install_stat(const char*, struct stat* st) {
    st->st_nlink = 1;
    st->st_mode = S_IFDIR | S_IWUSR | S_IWGRP | S_IWOTH;
    return 0;
}
int vfs_install_mkdir(const char*) { return -1; }
int vfs_install_unlink(const char*) { return -1; }
int vfs_install_rmdir(const char*) { return -1; }
int vfs_install_rename(const char*, const char*) { return -1; }

FtpVfs g_vfs_install = {
    .open = vfs_install_open,
    .read = vfs_install_read,
    .write = vfs_install_write,
    .seek = vfs_install_seek,
    .close = vfs_install_close,
    .isfile_open = vfs_install_isfile_open,
    .isfile_ready = vfs_install_isfile_ready,
    .opendir = vfs_install_opendir,
    .readdir = vfs_install_readdir,
    .dirlstat = vfs_install_dirlstat,
    .closedir = vfs_install_closedir,
    .isdir_open = vfs_install_isdir_open,
    .stat = vfs_install_stat,
    .lstat = vfs_install_stat,
    .mkdir = vfs_install_mkdir,
    .unlink = vfs_install_unlink,
    .rmdir = vfs_install_rmdir,
    .rename = vfs_install_rename,
};

void FtpLogCallback(enum FTP_API_LOG_TYPE /*type*/, const char* msg) {
    if (msg) log_write("[FTP] %s\n", msg);
}

void FtpFileChangeCallback(const char* path) {
    if (!path || !g_ftp_svc) return;
    auto* svc = g_ftp_svc;
    const bool is_nro = logic::EndsWithIC(path, ".nro");
    // Runs on the FTP thread: hop to the UI thread. Any change refreshes the Files listing
    // (repeated requests coalesce into one rescan); only .nro changes rescan the Apps tab.
    svc->PostUi([svc, is_nro]() {
        if (svc->refresh_files) svc->refresh_files();
        if (is_nro && svc->refresh_apps) svc->refresh_apps();
    });
}

void FtpThreadLoop(void* /*arg*/) {
    log_write("[FTP] server loop started\n");
    fsdev_wrapMountSdmc();
    vfs_nx_init(g_custom_vfs.data(), g_custom_vfs.size(), 0, false);

    ON_SCOPE_EXIT(
        vfs_nx_exit();
        fsdev_wrapUnmountAll();
    );

    while (!g_should_exit.load()) {
        if (ftpsrv_init(&g_ftp_cfg) < 0) {
            log_write("[FTP] ftpsrv_init failed, retrying...\n");
            ftpsrv_exit();
            for (int i = 0; i < 10 && !g_should_exit.load(); ++i) {
                svcSleepThread(100'000'000ULL);
            }
            continue;
        }
        while (!g_should_exit.load()) {
            if (ftpsrv_loop(100) != FTP_API_LOOP_ERROR_OK) {
                svcSleepThread(1'000'000ULL);
                break;
            }
        }
        ftpsrv_exit();
    }
    log_write("[FTP] server loop exited\n");
}

void LoadFtpIniConfig(FtpSrvConfig& cfg) {
    constexpr const char* INI_PATH = "/config/ftpsrv/config.ini";
    cfg.port = 5000;
    cfg.anon = true;
    cfg.user[0] = '\0';
    cfg.pass[0] = '\0';

    fs::FsNativeSd sd;
    if (!sd.FileExists(INI_PATH)) return;

    const long port = ini_getl("Login", "port", 5000, INI_PATH);
    if (port > 0 && port <= 65535) cfg.port = static_cast<unsigned>(port);

    ini_gets("Login", "user", "", cfg.user, sizeof(cfg.user), INI_PATH);
    ini_gets("Login", "pass", "", cfg.pass, sizeof(cfg.pass), INI_PATH);
    const bool anon = ini_getbool("Login", "anon", true, INI_PATH);
    cfg.anon = anon || (cfg.user[0] == '\0' && cfg.pass[0] == '\0');
}

} // namespace

void FtpModule::OnAppStart(Services& svc) {
    m_svc = &svc;
    if (svc.settings.ftp_autostart) {
        StartServer(svc);
    }
    RefreshIpCache(true);
}

void FtpModule::OnAppShutdown(Services& /*svc*/) {
    StopServer();
    m_svc = nullptr;
}

void FtpModule::OnEnter(Services& /*svc*/) {
    RefreshIpCache(true);
}

void FtpModule::TickBackground(Services& /*svc*/) {
    RefreshIpCache(false);
}

bool FtpModule::StartServer(Services& svc) {
    if (m_running) return true;

    m_svc = &svc;
    g_ftp_svc = &svc;

    g_ftp_cfg = {};
    LoadFtpIniConfig(g_ftp_cfg);
    g_ftp_cfg.log_callback = FtpLogCallback;
    g_ftp_cfg.upload_callback = FtpFileChangeCallback;
    g_ftp_cfg.delete_callback = FtpFileChangeCallback;
    g_ftp_cfg.timeout = 0;

    g_custom_vfs.clear();
    g_custom_vfs.push_back({.name = "install", .user = &g_bridge, .func = &g_vfs_install});

    {
        mutexInit(&g_bridge.mutex);
        condvarInit(&g_bridge.cv);
        SCOPED_MUTEX(&g_bridge.mutex);
        g_bridge.queue.clear();
        g_bridge.in_progress = false;
        g_bridge.in_flight = 0;
        g_bridge.on_start = [this, &svc](const char* name) {
            return m_installer.Begin(svc, i18n::Get("Installing via FTP..."), name, svc.settings.install_sd);
        };
        g_bridge.on_write = [this](const void* buf, size_t sz) {
            return m_installer.Write(buf, sz);
        };
        g_bridge.on_close = [this]() {
            m_installer.Finish();
        };
        g_install_enabled.store(true);
    }

    g_should_exit.store(false);
    Result rc = sphaira::utils::CreateThread(&g_ftp_thread, FtpThreadLoop, nullptr);
    if (R_FAILED(rc)) {
        log_write("[FTP] CreateThread failed: 0x%X\n", rc);
        g_install_enabled.store(false);
        return false;
    }
    if (R_FAILED(rc = threadStart(&g_ftp_thread))) {
        log_write("[FTP] threadStart failed: 0x%X\n", rc);
        threadClose(&g_ftp_thread);
        g_install_enabled.store(false);
        return false;
    }

    m_running = true;
    RefreshIpCache(true);
    return true;
}

void FtpModule::StopServer() {
    g_install_enabled.store(false);
    m_installer.Cancel();

    {
        SCOPED_MUTEX(&g_bridge.mutex);
        while (g_bridge.in_flight > 0) {
            condvarWaitTimeout(&g_bridge.cv, &g_bridge.mutex, 100'000'000ULL);
        }
        g_bridge.on_start = {};
        g_bridge.on_write = {};
        g_bridge.on_close = {};
        g_bridge.queue.clear();
        g_bridge.in_progress = false;
    }

    if (!m_running) return;

    m_running = false;
    g_should_exit.store(true);
    threadWaitForExit(&g_ftp_thread);
    threadClose(&g_ftp_thread);

    g_custom_vfs.clear();
    std::memset(&g_ftp_cfg, 0, sizeof(g_ftp_cfg));
    g_ftp_svc = nullptr;
}

void FtpModule::RefreshIpCache(bool force) {
    const u64 now = armTicksToNs(armGetSystemTick());
    if (!force && now < m_next_ip_poll_ns) {
        return;
    }
    m_next_ip_poll_ns = now + 2'000'000'000ULL;

    u32 ip = 0;
    if (R_FAILED(nifmGetCurrentIpAddress(&ip)) || ip == 0) {
        m_cached_ip.clear();
        m_cached_url.clear();
        return;
    }
    const auto* b = reinterpret_cast<const u8*>(&ip);
    char buf[64];
    const unsigned port = g_ftp_cfg.port ? g_ftp_cfg.port : 5000;
    std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u:%u", b[0], b[1], b[2], b[3], port);
    m_cached_ip = buf;
    m_cached_url = "ftp://" + m_cached_ip;
}

void FtpModule::Update(const ui::InputState& in, const Rect& /*area*/, Services& svc) {
    const auto storage_button = m_storage_shortcut == StorageShortcut::Y ? HidNpadButton_Y : HidNpadButton_X;
    if (in.PressedOnce(HidNpadButton_A)) {
        if (m_running) StopServer();
        else StartServer(svc);
    } else if (in.PressedOnce(HidNpadButton_Left | HidNpadButton_Right | storage_button)) {
        svc.settings.install_sd = !svc.settings.install_sd;
        svc.settings.Save();
        svc.SyncYatiOptions();
    } else if (in.touch_tap) {
        if (m_toggle_btn.Contains(in.touch_x, in.touch_y)) {
            if (m_running) StopServer();
            else StartServer(svc);
        } else if (m_sd_btn.Contains(in.touch_x, in.touch_y)) {
            svc.settings.install_sd = true;
            svc.settings.Save();
            svc.SyncYatiOptions();
        } else if (m_nand_btn.Contains(in.touch_x, in.touch_y)) {
            svc.settings.install_sd = false;
            svc.settings.Save();
            svc.SyncYatiOptions();
        }
    }
}

void FtpModule::Draw(NVGcontext* vg, const Rect& area, Services& svc) {
    // Top Status & Address Card
    const float top_h = 136.0f;
    ui::DrawRectFill(vg, area.x, area.y, area.w, top_h, theme::CardBg());
    ui::DrawRectStroke(vg, area.x, area.y, area.w, top_h, 1.0f, theme::Border());

    const bool has_net = !m_cached_ip.empty();

    const char* status_title = m_running
        ? (has_net ? i18n::Tr("FTP Server Running") : i18n::Tr("No Wi-Fi / Network"))
        : i18n::Tr("FTP Server Stopped");
    const NVGcolor status_col = m_running
        ? (has_net ? theme::Accent() : theme::Amber())
        : theme::TextMuted();

    ui::DrawRectFill(vg, area.x + 22.0f, area.y + 28.0f, 10.0f, 10.0f, status_col);
    ui::DrawText(vg, area.x + 42.0f, area.y + 33.0f, 20.0f, status_col, status_title);

    const char* addr_text = (m_running && has_net)
        ? m_cached_url.c_str()
        : (has_net ? m_cached_ip.c_str() : "---.---.---.---:5000");
    ui::DrawText(vg, area.x + 22.0f, area.y + 84.0f, 34.0f,
                 (m_running && has_net) ? theme::Text() : theme::TextMuted(),
                 addr_text);

    m_toggle_btn = {area.x + area.w - 230.0f, area.y + (top_h - 46.0f) * 0.5f, 208.0f, 46.0f};
    ui::DrawButton(vg, m_toggle_btn,
                   m_running ? i18n::Tr("Disable FTP") : i18n::Tr("Enable FTP"),
                   m_running ? ui::ButtonStyle::Danger : ui::ButtonStyle::Accent,
                   true);

    // /install Target Storage Card
    const float target_y = area.y + top_h + 18.0f;
    const float target_h = 132.0f;
    ui::DrawRectFill(vg, area.x, target_y, area.w, target_h, theme::CardBg());
    ui::DrawRectStroke(vg, area.x, target_y, area.w, target_h, 1.0f, theme::Border());

    ui::DrawText(vg, area.x + 22.0f, target_y + 30.0f, 19.0f, theme::Text(), i18n::Tr("/install target storage"));
    ui::DrawTextTruncated(vg, area.x + 22.0f, target_y + 58.0f, area.w - 44.0f, 15.0f, theme::TextMuted(),
                          i18n::Tr("Upload NSP / NSZ / XCI / XCZ to /install to install over network"));

    const float btn_w = 240.0f;
    const float btn_h = 40.0f;
    const float btn_y = target_y + 78.0f;
    m_sd_btn   = {area.x + 22.0f, btn_y, btn_w, btn_h};
    m_nand_btn = {area.x + 22.0f + btn_w + 14.0f, btn_y, btn_w, btn_h};

    ui::DrawButton(vg, m_sd_btn, i18n::Tr("microSD"),
                   svc.settings.install_sd ? ui::ButtonStyle::Selected : ui::ButtonStyle::Default,
                   svc.settings.install_sd);
    ui::DrawButton(vg, m_nand_btn, i18n::Tr("Switch NAND"),
                   !svc.settings.install_sd ? ui::ButtonStyle::Selected : ui::ButtonStyle::Default,
                   !svc.settings.install_sd);

    // Bottom Config Info Card
    const float info_y = target_y + target_h + 18.0f;
    const float info_h = 74.0f;
    ui::DrawRectFill(vg, area.x, info_y, area.w, info_h, theme::CardBg());
    ui::DrawRectStroke(vg, area.x, info_y, area.w, info_h, 1.0f, theme::Border());

    ui::DrawText(vg, area.x + 22.0f, info_y + 26.0f, 15.0f, theme::TextMuted(),
                 i18n::Tr("Config: /config/ftpsrv/config.ini (Anonymous by default)"));

    char auth_buf[160];
    if (g_ftp_cfg.anon || !m_running) {
        std::snprintf(auth_buf, sizeof(auth_buf), "Port: %u  ·  Auth: Anonymous", g_ftp_cfg.port ? g_ftp_cfg.port : 5000);
    } else {
        std::snprintf(auth_buf, sizeof(auth_buf), "Port: %u  ·  User: %s", g_ftp_cfg.port, g_ftp_cfg.user);
    }
    ui::DrawText(vg, area.x + 22.0f, info_y + 52.0f, 15.0f, theme::Text(), auth_buf);
}

std::vector<HintItem> FtpModule::GetHints(const Services& /*svc*/) const {
    return {
        {"L/R", i18n::Get("Tabs")},
        {"A",   m_running ? i18n::Get("Disable FTP") : i18n::Get("Enable FTP")},
        {m_storage_shortcut == StorageShortcut::Y ? "Y" : "X", i18n::Get("/install target storage")},
        {"+",   i18n::Get("Exit")},
    };
}

} // namespace nox::features

extern "C" {

void log_file_write(const char* msg) {
    if (msg) log_write("%s", msg);
}

void log_file_fwrite(const char* fmt, ...) {
    va_list v{};
    va_start(v, fmt);
    log_write_arg(fmt, &v);
    va_end(v);
}

} // extern "C"

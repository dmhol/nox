#include "core/app.hpp"
#include "engine/compat/app.hpp"
#include "log.hpp"
#include "owo.hpp"
#include "utils/core.hpp"

#include <memory>
#include <switch.h>

int main(int argc, char** argv) {
    if (!argc || !argv) {
        return 1;
    }

    // Bind UI main thread to safe cores (0..2) even when launched in 4-core mode.
    if (R_FAILED(sphaira::utils::SetCurrentThreadSafeAffinity())) {
        return 1;
    }

    auto app = std::make_unique<nox::NoxApp>(argv[0]);
    app->Run();
    app.reset();
    return 0;
}

extern "C" {

void userAppInit(void) {
    sphaira::App::SetBoostMode(true);

    const SocketInitConfig sock_app = {
        .tcp_tx_buf_size = 1024 * 64,
        .tcp_rx_buf_size = 1024 * 64,
        .tcp_tx_buf_max_size = 1024 * 1024 * 4,
        .tcp_rx_buf_max_size = 1024 * 1024 * 4,
        .udp_tx_buf_size = 0x2400,
        .udp_rx_buf_size = 0xA500,
        .sb_efficiency = 8,
        .num_bsd_sessions = 3,
        .bsd_service_type = BsdServiceType_Auto,
    };

    const SocketInitConfig sock_applet = {
        .tcp_tx_buf_size = 1024 * 32,
        .tcp_rx_buf_size = 1024 * 64,
        .tcp_tx_buf_max_size = 1024 * 256,
        .tcp_rx_buf_max_size = 1024 * 256,
        .udp_tx_buf_size = 0x2400,
        .udp_rx_buf_size = 0xA500,
        .sb_efficiency = 4,
        .num_bsd_sessions = 3,
        .bsd_service_type = BsdServiceType_Auto,
    };

    const bool is_app = sphaira::App::IsApplication();
    const auto& sock_cfg = is_app ? sock_app : sock_applet;

    Result rc;
    if (R_FAILED(rc = appletLockExit())) diagAbortWithResult(rc);
    if (R_FAILED(rc = socketInitialize(&sock_cfg))) diagAbortWithResult(rc);
    if (R_FAILED(rc = plInitialize(PlServiceType_User))) diagAbortWithResult(rc);
    if (R_FAILED(rc = psmInitialize())) diagAbortWithResult(rc);
    if (R_FAILED(rc = nifmInitialize(NifmServiceType_User))) diagAbortWithResult(rc);
    if (R_FAILED(rc = setInitialize())) diagAbortWithResult(rc);
    if (R_FAILED(rc = ncmInitialize())) diagAbortWithResult(rc);

    appletSetScreenShotPermission(AppletScreenShotPermission_Enable);
    log_nxlink_init();
}

void userAppExit(void) {
    log_nxlink_exit();

    ncmExit();
    setExit();
    nifmExit();
    psmExit();
    plExit();
    socketExit();

    sphaira::App::SetBoostMode(false);
    appletSetAutoSleepDisabled(false);
    sphaira::finish_32bit_launch();
    log_file_exit();

    if (auto* fs = fsdevGetDeviceFileSystem("sdmc:")) {
        fsFsCommit(fs);
    }
    appletUnlockExit();

    if (sphaira::core_launch_pending()) {
        svcExitProcess();
    }
}

} // extern "C"

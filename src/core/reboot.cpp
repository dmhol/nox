#include "core/reboot.hpp"
#include "utils/thread.hpp"
#include "log.hpp"

#include <switch.h>

namespace nox::reboot {
namespace {

constexpr u64 SYSTEM_RESTART_WAIT_NS = 3'000'000'000ULL; // 3s watchdog

Result RestartDirectly() {
    if (auto* fs = fsdevGetDeviceFileSystem("sdmc:")) {
        fsFsCommit(fs);
    }
    if (R_SUCCEEDED(spsmInitialize())) {
        const Result rc = spsmShutdown(true);
        spsmExit();
        if (R_SUCCEEDED(rc)) {
            return rc;
        }
    }
    if (R_SUCCEEDED(bpcInitialize())) {
        const Result rc = bpcRebootSystem();
        bpcExit();
        return rc;
    }
    R_THROW(MAKERESULT(Module_Libnx, LibnxError_NotInitialized));
}

void RestartWatchdog(void* refused) {
    if (R_FAILED(waitSingle(waiterForUEvent(static_cast<UEvent*>(refused)), SYSTEM_RESTART_WAIT_NS))) {
        log_write("[Reboot] appletRequestToReboot timed out, forcing direct reboot\n");
        RestartDirectly();
    }
}

} // namespace

Result RequestForcedReboot() {
    if (auto* fs = fsdevGetDeviceFileSystem("sdmc:")) {
        fsFsCommit(fs);
    }
    UEvent refused{};
    ueventCreate(&refused, false);
    Thread watchdog{};
    if (R_SUCCEEDED(sphaira::utils::CreateThread(&watchdog, RestartWatchdog, &refused, 0x4000))) {
        if (R_SUCCEEDED(threadStart(&watchdog))) {
            appletRequestToReboot();
            ueventSignal(&refused);
            threadWaitForExit(&watchdog);
        }
        threadClose(&watchdog);
    }
    return RestartDirectly();
}

} // namespace nox::reboot

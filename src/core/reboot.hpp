#pragma once

#include <switch.h>

namespace nox::reboot {

// Requests a clean system reboot with a watchdog fallback to bpc/spsm direct reboot
// (handles Applet Mode where appletRequestToReboot() may return or stall).
Result RequestForcedReboot();

} // namespace nox::reboot

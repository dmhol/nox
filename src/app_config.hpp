#pragma once

namespace nox::config {

inline constexpr const char* APP_NAME = "Nox";
inline constexpr const char* APP_AUTHOR = "Nox";
inline constexpr const char* APP_VERSION_STR = NOX_VERSION;
inline constexpr const char* APP_DISPLAY_VERSION_STR = NOX_DISPLAY_VERSION;

// GitHub repository used by Nox Self-Updater.
inline constexpr const char* SELF_GITHUB_OWNER = "dmhol";
inline constexpr const char* SELF_GITHUB_REPO  = "nox";
inline constexpr const char* SELF_LATEST_API_URL =
    "https://api.github.com/repos/dmhol/nox/releases/latest";

// Official Atmosphère GitHub releases API.
inline constexpr const char* AMS_GITHUB_OWNER = "Atmosphere-NX";
inline constexpr const char* AMS_GITHUB_REPO  = "Atmosphere";
inline constexpr const char* AMS_LATEST_API_URL =
    "https://api.github.com/repos/Atmosphere-NX/Atmosphere/releases/latest";

// Config, cache, staging, and payload paths on microSD.
inline constexpr const char* CONFIG_DIR           = "/config/nox";
inline constexpr const char* CONFIG_INI           = "/config/nox/config.ini";
// Folders deleted over MTP wait here until they are emptied. Not under /switch: apps are searched there.
inline constexpr const char* TRASH_DIR            = "/config/nox/trash";
inline constexpr const char* CACHE_DIR            = "/switch/nox/cache";
inline constexpr const char* AMS_STAGING_DIR      = "/switch/nox/ams_staging";
inline constexpr const char* AMS_STAGING_READY    = "/switch/nox/ams_staging/.ready";
inline constexpr const char* UPDATER_PAYLOAD_DIR  = "/bootloader/payloads";
inline constexpr const char* UPDATER_PAYLOAD_PATH = "/bootloader/payloads/nox_updater.bin";
inline constexpr const char* HEKATE_INI_PATH      = "/bootloader/hekate_ipl.ini";
inline constexpr const char* HEKATE_INI_BAK_PATH  = "/bootloader/hekate_ipl.ini.bak";
inline constexpr const char* LOG_PATH             = "/config/nox/nox.log";
inline constexpr const char* DEFAULT_NRO_PATH     = "/switch/nox/nox.nro";

// MTP USB identifiers (Nintendo Switch MTP standard VID/PID).
inline constexpr unsigned short MTP_VID = 0x057E;
inline constexpr unsigned short MTP_PID = 0x2000;

} // namespace nox::config

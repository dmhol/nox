#include "core/logic/nox_logic.hpp"
#include <cassert>
#include <iostream>

using namespace nox::logic;

int main() {
    // 1. Version parsing
    {
        const auto v1 = ParseVersion("1.10.2");
        assert(v1.size() == 3 && v1[0] == 1 && v1[1] == 10 && v1[2] == 2);

        const auto v2 = ParseVersion("v1.8.0-prerelease");
        assert(v2.size() == 3 && v2[0] == 1 && v2[1] == 8 && v2[2] == 0);

        const auto v3 = ParseVersion("Atmosphere 1.11.0-master-abc123");
        assert(v3.size() == 3 && v3[0] == 1 && v3[1] == 11 && v3[2] == 0);

        assert(ParseVersion("unknown").empty());
    }

    // 2. Version comparison
    {
        assert(IsVersionNewer("1.8.0", "1.8.1"));
        assert(IsVersionNewer("1.8.9", "1.10.0"));
        assert(IsVersionNewer("0.1.0", "v0.2.0"));
        assert(IsVersionNewer("1.8", "1.8.1"));
        assert(!IsVersionNewer("1.10.0", "1.10.0"));
        assert(!IsVersionNewer("1.10.0", "1.9.9"));
        assert(!IsVersionNewer("unknown", "1.0.0"));
        assert(!IsVersionNewer("1.0.0", "unknown"));
    }

    // 3. Game extension checks (case-insensitive)
    {
        assert(IsInstallableGameExt("SuperMario.nsp"));
        assert(IsInstallableGameExt("game.NSZ"));
        assert(IsInstallableGameExt("/folder/game.XcI"));
        assert(IsInstallableGameExt("archive.xcz"));
        assert(!IsInstallableGameExt("homebrew.nro"));
        assert(!IsInstallableGameExt("atmosphere.zip"));
        assert(!IsInstallableGameExt("readme.txt"));
        assert(!IsInstallableGameExt("nsp"));
    }

    // 4. Atmosphere user config preservation
    {
        assert(ShouldPreserveUserAmsFile("atmosphere/config/override_config.ini", true));
        assert(ShouldPreserveUserAmsFile("/atmosphere/config/system_settings.ini", true));
        assert(ShouldPreserveUserAmsFile("atmosphere/hosts/emummc.txt", true));
        assert(ShouldPreserveUserAmsFile("atmosphere/hosts/default.txt", true));
        assert(ShouldPreserveUserAmsFile("exosphere.ini", true));
        assert(ShouldPreserveUserAmsFile("bootloader/hekate_ipl.ini", true));
        assert(ShouldPreserveUserAmsFile("hbmenu.nro", true));

        // If destination does NOT exist yet, allow fresh install from ZIP
        assert(!ShouldPreserveUserAmsFile("atmosphere/config/override_config.ini", false));
        assert(!ShouldPreserveUserAmsFile("exosphere.ini", false));
        assert(!ShouldPreserveUserAmsFile("hbmenu.nro", false));

        // Core Atmosphere binaries MUST be overwritten
        assert(!ShouldPreserveUserAmsFile("atmosphere/package3", true));
        assert(!ShouldPreserveUserAmsFile("atmosphere/stratosphere.romfs", true));
        assert(!ShouldPreserveUserAmsFile("atmosphere/reboot_payload.bin", true));
    }

    // 5. Self-update destination resolution
    {
        assert(ResolveSelfUpdateDest("sdmc:/hbmenu.nro", "/switch/nox/nox.nro") == "/hbmenu.nro");
        assert(ResolveSelfUpdateDest("SDMC:/switch/nox/nox.nro", "/switch/nox/nox.nro") == "/switch/nox/nox.nro");
        assert(ResolveSelfUpdateDest("/switch/nox/nox.nro", "/hbmenu.nro") == "/switch/nox/nox.nro");
        assert(ResolveSelfUpdateDest("hbmenu.nro", "/switch/nox/nox.nro") == "/hbmenu.nro");
        assert(ResolveSelfUpdateDest("", "/switch/nox/nox.nro") == "/switch/nox/nox.nro");
    }

    // 6. Temporary Hekate autoboot INI generation for Nox Updater payload
    {
        const auto ini = BuildTempHekateAutobootIni();
        assert(ini.find("[config]\n") != std::string::npos);
        assert(ini.find("autoboot=1\n") != std::string::npos);
        assert(ini.find("autoboot_list=0\n") != std::string::npos);
        assert(ini.find("bootwait=0\n") != std::string::npos);
        assert(ini.find("payload=bootloader/payloads/nox_updater.bin\n") != std::string::npos);
    }

    std::cout << "All Nox core logic tests passed!\n";
    return 0;
}

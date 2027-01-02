#include "core/logic/nox_logic.hpp"
#include "core/logic/transfer_state.hpp"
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

    // Folders deleted over MTP: what may be moved to the trash
    {
        constexpr auto trash = "/config/nox/trash";
        assert(CanMoveToTrash("/switch/game", trash));
        assert(CanMoveToTrash("/config/other", trash));
        assert(CanMoveToTrash("/config/no", trash));
        assert(CanMoveToTrash("/config/nox/trash2", trash));
        assert(CanMoveToTrash("/config/nox/trash/3", trash));
        assert(!CanMoveToTrash("/config", trash));
        assert(!CanMoveToTrash("/CONFIG/Nox/", trash));
        assert(!CanMoveToTrash("/config/nox/trash", trash));
        assert(!CanMoveToTrash("/", trash));
        assert(!CanMoveToTrash("", trash));
    }

    // Copying over MTP: batches, counts and speed
    {
        constexpr uint64_t SEC = 1'000'000'000ULL;
        TransferState t;
        assert(!t.InBatch(5 * SEC));
        t.Begin("/switch/a/1.bin", true, 100, 5 * SEC);
        t.Progress(0, 60, 5 * SEC + 1);
        assert(t.InBatch(60 * SEC)); // an open file never ends the batch
        t.Progress(60, 40, 7 * SEC);
        assert(t.speed == 50);
        assert(t.End(7 * SEC) && t.files == 1 && t.bytes == 100);
        t.Begin("/switch/a/2.bin", true, 0, 8 * SEC); // close behind: same batch, size known later
        t.SetSize(50);
        t.Progress(0, 20, 8 * SEC);
        t.SetSize(20); // cut to what arrived
        assert(!t.End(8 * SEC) && t.files == 1 && t.bytes == 120);
        t.cancelled = true;
        assert(t.InBatch(9 * SEC) && !t.InBatch(10 * SEC));
        t.Begin("/b", false, 0, 10 * SEC);
        assert(!t.cancelled && t.files == 0 && t.bytes == 0 && t.End(10 * SEC) && t.files == 1);
        assert(FileName("/switch/a/1.bin") == "1.bin" && ParentFolder("/switch/a/1.bin") == "/switch/a");
        assert(ParentFolder("/b") == "/" && FileName("b") == "b");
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

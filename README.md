# Nox

Minimalist Nintendo Switch homebrew utility hub in **Hekate Nyx** style, designed to replace `/hbmenu.nro` (Sphaira / Kefir Hub) alongside **Onyx Shell** or stock HOME Menu.

## Features

- **Apps** — 5×2 square `.nro` launcher (`/switch`), embedded NRO icons, 3 / 4 CPU core selector (when launched from Nox Forwarder), 32-bit `.nro` (`hbl32`) support, and HOME Menu forwarder generator.
- **Files** — Dual-source file manager (`microSD` + USB HDD `ums0:/` via `libusbhsfs` FAT/exFAT/NTFS) with copy, move, paste, rename, mkdir, delete, ZIP extraction, `.nro` launch, and direct `NSP / NSZ / XCI / XCZ` installation via **YATI** with microSD / Switch NAND prompt.
- **USB MTP** — Auto-starts on launch (`libhaze`), connects automatically when USB cable is plugged in, and exposes 3 drives on PC: `microSD`, `Install (SD)`, and `Install (NAND)` with live streaming installation overlay.
- **FTP** — Auto-starts on launch (`ftpsrv`) with SD card access and `/install` streaming endpoint (configurable target: microSD or Switch NAND; optional `/config/ftpsrv/config.ini`, anonymous on port `5000` by default).
- **Atmosphère** — Checks installed version via `exosphere`, downloads official `Atmosphere-NX/Atmosphere` release + `fusee.bin`, preserves user configs (`atmosphere/config/*.ini`, `atmosphere/hosts/*`, `exosphere.ini`, `bootloader/hekate_ipl.ini`), and offers safe forced reboot.
- **Options** — Nox Self-Updater (atomic swap over running `.nro`), `Install Nox Forwarder` (3 or 4 CPU cores), default install target, auto-start toggles, English / Українська language switch, USB HDD read-only toggle, and Console Reboot.

## Modular Architecture

```
src/
  engine/    # Isolated low-level Switch engine (YATI, owo/hbl, fs, curl, minizip, nro)
  core/      # Pure services (Settings, i18n, StorageService, ProgressBox, StreamRing, Reboot, logic)
  ui/        # Custom Hekate Nyx NanoVG + deko3d shell, input, flat widgets
  features/  # 6 independent FeatureModule tabs (apps, files, mtp, ftp, atmosphere, options)
```

Optional modules can be toggled independently via CMake cache options:
- `-DNOX_ENABLE_MTP=ON|OFF`
- `-DNOX_ENABLE_FTP=ON|OFF`
- `-DNOX_ENABLE_USB_HDD=ON|OFF`
- `-DNOX_ENABLE_FORWARDER=ON|OFF`

## Building

Requires Docker (uses `devkitpro/devkita64`):

```bash
# Fast development build (no LTO)
./tools/nro-builder/build.sh Dev

# Optimized release build (LTO + MinSizeRel)
./tools/nro-builder/build.sh Release
```

Output binaries:
- `build/Release/nox.nro`
- `build/Release/switch/nox/nox.nro`

## Self-Updater Configuration

Set your GitHub owner and repository in [`src/app_config.hpp`](src/app_config.hpp):

```cpp
inline constexpr const char* SELF_GITHUB_OWNER = "dmhol";
inline constexpr const char* SELF_GITHUB_REPO  = "nox";
```

## Host Logic Tests

```bash
clang++ -std=c++20 -Wall -Wextra -Werror -Isrc tests/test_nox_logic.cpp -o /tmp/test_nox_logic && /tmp/test_nox_logic
```

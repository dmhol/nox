# Nox

All-in-one Nintendo Switch homebrew hub: launcher, files, MTP, FTP, and updates.

## What's inside

- **Apps** — Clean 5×2 `.nro` launcher with custom folders, 3/4 CPU core switching, 32-bit homebrew support (`hbl32`), and HOME Menu forwarder creation.
- **Files** — microSD and USB drive (`FAT / exFAT / NTFS`) file manager with ZIP extraction and direct `NSP / NSZ / XCI / XCZ` installation to microSD or Switch NAND.
- **USB MTP** — Connects automatically over USB and exposes `microSD`, `Install (SD)`, and `Install (NAND)` drives on your PC.
- **FTP** — Starts on launch with microSD access and an `/install` folder for network game installs (anonymous on port `5000` by default, configurable via `/config/ftpsrv/config.ini`).
- **Atmosphère** — Checks your installed version and updates official Atmosphère + `fusee.bin` while keeping your config and hosts files intact.
- **Options** — Built-in Nox self-updater, Nox forwarder installer, English / Ukrainian UI, storage & auto-start settings, and console reboot.

Full gamepad and touchscreen support throughout.

## Install

Download `nox.nro` from [Releases](https://github.com/dmhol/nox/releases) and copy it to:

- `sdmc:/switch/nox/nox.nro` — to launch from your homebrew menu
- `sdmc:/hbmenu.nro` — to use Nox as your default homebrew menu

## Build

Requires Docker:

```bash
./tools/nro-builder/build.sh Release
```

The built binary will be at `build/Release/nox.nro`.

## Credits

Built with [devkitPro](https://devkitpro.org/) and open-source components from [Sphaira](https://github.com/ITotalJustice/sphaira) (YATI / forwarder engine), [ftpsrv](https://github.com/ITotalJustice/ftpsrv), [libhaze](https://github.com/R-YaTian/libhaze), [libusbhsfs](https://github.com/DarkMatterCore/libusbhsfs), and [nx-hbloader](https://github.com/switchbrew/nx-hbloader).

#include "core/storage.hpp"
#include "log.hpp"

#include <cstdio>

#ifdef NOX_ENABLE_USB_HDD
#include <usbhsfs.h>
#endif

namespace nox {
namespace {

#ifdef NOX_ENABLE_USB_HDD
const char* FsTypeName(u8 fs_type) {
    switch (fs_type) {
        case UsbHsFsDeviceFileSystemType_FAT12: return "FAT12";
        case UsbHsFsDeviceFileSystemType_FAT16: return "FAT16";
        case UsbHsFsDeviceFileSystemType_FAT32: return "FAT32";
        case UsbHsFsDeviceFileSystemType_exFAT: return "exFAT";
        case UsbHsFsDeviceFileSystemType_NTFS:  return "NTFS";
        case UsbHsFsDeviceFileSystemType_EXT2:  return "EXT2";
        case UsbHsFsDeviceFileSystemType_EXT3:  return "EXT3";
        case UsbHsFsDeviceFileSystemType_EXT4:  return "EXT4";
        default: return "USB";
    }
}

void PushMountFlags(bool readonly) {
    u32 flags = UsbHsFsMountFlags_ShowHiddenFiles;
    if (readonly) {
        flags |= UsbHsFsMountFlags_ReadOnly;
    } else {
        flags |= UsbHsFsMountFlags_ReplayJournal;
    }
    usbHsFsSetFileSystemMountFlags(flags);
}
#endif

} // namespace

void StorageService::Init(bool hdd_readonly) {
    m_hdd_readonly = hdd_readonly;
#ifdef NOX_ENABLE_USB_HDD
    PushMountFlags(m_hdd_readonly);
    const Result rc = usbHsFsInitialize(1);
    m_hdd_init = R_SUCCEEDED(rc);
    log_write("[Storage] usbHsFsInitialize: 0x%X\n", rc);
#endif
    RefreshSpace();
}

void StorageService::Exit() {
#ifdef NOX_ENABLE_USB_HDD
    if (m_hdd_init) {
        usbHsFsExit();
        m_hdd_init = false;
    }
#endif
}

void StorageService::ApplyHddReadOnly(bool hdd_readonly) {
    m_hdd_readonly = hdd_readonly;
#ifdef NOX_ENABLE_USB_HDD
    if (!m_hdd_init) {
        return;
    }
    PushMountFlags(m_hdd_readonly);
    // Re-init to apply new mount flags to connected drives cleanly.
    usbHsFsExit();
    m_hdd_init = R_SUCCEEDED(usbHsFsInitialize(1));
#endif
}

void StorageService::RefreshSpace() {
    fs::FsNativeSd sd;
    if (R_SUCCEEDED(sd.GetFsOpenResult())) {
        sd.GetFreeSpace("/", &m_sd_free);
        sd.GetTotalSpace("/", &m_sd_total);
    }
    NcmContentStorage cs{};
    if (R_SUCCEEDED(ncmOpenContentStorage(&cs, NcmStorageId_BuiltInUser))) {
        ncmContentStorageGetFreeSpaceSize(&cs, &m_nand_free);
        ncmContentStorageGetTotalSpaceSize(&cs, &m_nand_total);
        ncmContentStorageClose(&cs);
    }
}

std::vector<UsbDrive> StorageService::ListUsbDrives() const {
    std::vector<UsbDrive> out;
#ifdef NOX_ENABLE_USB_HDD
    if (!m_hdd_init) {
        return out;
    }
    const u32 count = usbHsFsGetMountedDeviceCount();
    if (!count) {
        return out;
    }
    std::vector<UsbHsFsDevice> devs(count);
    const u32 listed = usbHsFsListMountedDevices(devs.data(), count);
    for (u32 i = 0; i < listed; ++i) {
        const auto& d = devs[i];
        UsbDrive drv;
        drv.mount_name = std::string{d.name} + "/";
        drv.read_only = m_hdd_readonly;
        char buf[160];
        if (d.product_name[0]) {
            std::snprintf(buf, sizeof(buf), "%s [%s] %s", d.name, FsTypeName(d.fs_type), d.product_name);
        } else {
            std::snprintf(buf, sizeof(buf), "%s [%s]", d.name, FsTypeName(d.fs_type));
        }
        drv.label = buf;
        out.push_back(std::move(drv));
    }
#endif
    return out;
}

} // namespace nox

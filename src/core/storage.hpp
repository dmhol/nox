#pragma once

#include "fs.hpp"
#include <string>
#include <vector>
#include <switch.h>

namespace nox {

struct UsbDrive {
    std::string mount_name;   // e.g. "ums0:/"
    std::string label;        // e.g. "ums0: [exFAT] MyUSB"
    bool read_only{true};
};

class StorageService {
public:
    void Init(bool hdd_readonly);
    void Exit();
    void ApplyHddReadOnly(bool hdd_readonly);

    void RefreshSpace();
    s64 SdFree() const { return m_sd_free; }
    s64 SdTotal() const { return m_sd_total; }
    s64 NandFree() const { return m_nand_free; }
    s64 NandTotal() const { return m_nand_total; }

    std::vector<UsbDrive> ListUsbDrives() const;

private:
    bool m_hdd_init{false};
    bool m_hdd_readonly{true};
    s64 m_sd_free{0};
    s64 m_sd_total{0};
    s64 m_nand_free{0};
    s64 m_nand_total{0};
};

} // namespace nox

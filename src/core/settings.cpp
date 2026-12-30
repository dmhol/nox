#include "core/settings.hpp"
#include "app_config.hpp"
#include "fs.hpp"

#include <minIni.h>
#include <cstring>

namespace nox {
namespace {

constexpr const char* SEC_MAIN = "nox";
constexpr const char* SEC_YATI = "yati";
constexpr const char* SEC_CORE = "four_cores";

int IniCallback(const mTCHAR* section, const mTCHAR* key, const mTCHAR* value, void* userdata) {
    auto* s = static_cast<Settings*>(userdata);
    if (!section || !key || !value) {
        return 1;
    }
    if (!std::strcmp(section, SEC_CORE) && value[0] == '1') {
        s->four_core_nros.insert(key);
    }
    return 1;
}

} // namespace

void Settings::Load() {
    fs::FsNativeSd sd;
    sd.CreateDirectoryRecursively(config::CONFIG_DIR);

    const char* path = config::CONFIG_INI;
    install_sd    = ini_getbool(SEC_MAIN, "install_sd", 1, path) != 0;
    ftp_autostart = ini_getbool(SEC_MAIN, "ftp_autostart", 1, path) != 0;
    mtp_autostart = ini_getbool(SEC_MAIN, "mtp_autostart", 1, path) != 0;
    hdd_readonly  = ini_getbool(SEC_MAIN, "hdd_readonly", 1, path) != 0;
    language      = ini_getl(SEC_MAIN, "language", 0, path) == 1 ? Language::Ukrainian : Language::English;

    allow_downgrade                  = ini_getbool(SEC_YATI, "allow_downgrade", 0, path) != 0;
    skip_if_already_installed        = ini_getbool(SEC_YATI, "skip_if_already_installed", 1, path) != 0;
    skip_nca_hash_verify             = ini_getbool(SEC_YATI, "skip_nca_hash_verify", 0, path) != 0;
    skip_rsa_header_fixed_key_verify = ini_getbool(SEC_YATI, "skip_rsa_header_fixed_key_verify", 0, path) != 0;
    skip_rsa_npdm_fixed_key_verify   = ini_getbool(SEC_YATI, "skip_rsa_npdm_fixed_key_verify", 0, path) != 0;
    ignore_distribution_bit          = ini_getbool(SEC_YATI, "ignore_distribution_bit", 0, path) != 0;
    convert_to_common_ticket         = ini_getbool(SEC_YATI, "convert_to_common_ticket", 1, path) != 0;
    convert_to_standard_crypto       = ini_getbool(SEC_YATI, "convert_to_standard_crypto", 0, path) != 0;
    lower_master_key                 = ini_getbool(SEC_YATI, "lower_master_key", 0, path) != 0;
    lower_system_version             = ini_getbool(SEC_YATI, "lower_system_version", 1, path) != 0;

    four_core_nros.clear();
    ini_browse(IniCallback, this, path);
}

void Settings::Save() const {
    fs::FsNativeSd sd;
    sd.CreateDirectoryRecursively(config::CONFIG_DIR);

    const char* path = config::CONFIG_INI;
    ini_putl(SEC_MAIN, "install_sd", install_sd ? 1 : 0, path);
    ini_putl(SEC_MAIN, "ftp_autostart", ftp_autostart ? 1 : 0, path);
    ini_putl(SEC_MAIN, "mtp_autostart", mtp_autostart ? 1 : 0, path);
    ini_putl(SEC_MAIN, "hdd_readonly", hdd_readonly ? 1 : 0, path);
    ini_putl(SEC_MAIN, "language", static_cast<long>(language), path);

    ini_putl(SEC_YATI, "allow_downgrade", allow_downgrade ? 1 : 0, path);
    ini_putl(SEC_YATI, "skip_if_already_installed", skip_if_already_installed ? 1 : 0, path);
    ini_putl(SEC_YATI, "skip_nca_hash_verify", skip_nca_hash_verify ? 1 : 0, path);
    ini_putl(SEC_YATI, "skip_rsa_header_fixed_key_verify", skip_rsa_header_fixed_key_verify ? 1 : 0, path);
    ini_putl(SEC_YATI, "skip_rsa_npdm_fixed_key_verify", skip_rsa_npdm_fixed_key_verify ? 1 : 0, path);
    ini_putl(SEC_YATI, "ignore_distribution_bit", ignore_distribution_bit ? 1 : 0, path);
    ini_putl(SEC_YATI, "convert_to_common_ticket", convert_to_common_ticket ? 1 : 0, path);
    ini_putl(SEC_YATI, "convert_to_standard_crypto", convert_to_standard_crypto ? 1 : 0, path);
    ini_putl(SEC_YATI, "lower_master_key", lower_master_key ? 1 : 0, path);
    ini_putl(SEC_YATI, "lower_system_version", lower_system_version ? 1 : 0, path);
}

bool Settings::WantsFourCores(const std::string& path) const {
    return four_core_nros.contains(path);
}

void Settings::SetFourCores(const std::string& path, bool four_cores) {
    if (four_cores) {
        four_core_nros.insert(path);
    } else {
        four_core_nros.erase(path);
    }
    ini_putl(SEC_CORE, path.c_str(), four_cores ? 1 : 0, config::CONFIG_INI);
}

void Settings::ToggleFourCores(const std::string& path) {
    SetFourCores(path, !WantsFourCores(path));
}

} // namespace nox

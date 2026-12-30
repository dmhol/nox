#pragma once

#include <string>
#include <unordered_set>

namespace nox {

enum class Language : int {
    English = 0,
    Ukrainian = 1,
};

struct Settings {
    bool install_sd{true};
    bool ftp_autostart{true};
    bool mtp_autostart{true};
    bool hdd_readonly{true};
    Language language{Language::English};

    // YATI safe defaults
    bool allow_downgrade{false};
    bool skip_if_already_installed{true};
    bool skip_nca_hash_verify{false};
    bool skip_rsa_header_fixed_key_verify{false};
    bool skip_rsa_npdm_fixed_key_verify{false};
    bool ignore_distribution_bit{false};
    bool convert_to_common_ticket{true};
    bool convert_to_standard_crypto{false};
    bool lower_master_key{false};
    bool lower_system_version{true};

    // Per-NRO 4-core preference (keyed by normalized path, e.g. /switch/foo/foo.nro)
    std::unordered_set<std::string> four_core_nros{};

    void Load();
    void Save() const;

    bool WantsFourCores(const std::string& path) const;
    void SetFourCores(const std::string& path, bool four_cores);
    void ToggleFourCores(const std::string& path);
};

} // namespace nox

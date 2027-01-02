#pragma once

#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace nox::logic {

// Parses numeric dot-separated version components (e.g. "v1.10.2-master" -> {1, 10, 2}).
inline std::vector<int> ParseVersion(std::string_view tag) {
    std::vector<int> parts;
    size_t i = 0;
    while (i < tag.size() && !std::isdigit(static_cast<unsigned char>(tag[i]))) {
        ++i;
    }
    while (i < tag.size()) {
        if (!std::isdigit(static_cast<unsigned char>(tag[i]))) {
            break;
        }
        int val = 0;
        while (i < tag.size() && std::isdigit(static_cast<unsigned char>(tag[i]))) {
            val = val * 10 + (tag[i] - '0');
            ++i;
        }
        parts.push_back(val);
        if (i < tag.size() && tag[i] == '.') {
            ++i;
        } else {
            break;
        }
    }
    return parts;
}

// Returns true if candidate is strictly newer than current.
inline bool IsVersionNewer(std::string_view current, std::string_view candidate) {
    const auto a = ParseVersion(current);
    const auto b = ParseVersion(candidate);
    if (a.empty() || b.empty()) {
        return false;
    }
    const size_t n = a.size() > b.size() ? a.size() : b.size();
    for (size_t i = 0; i < n; ++i) {
        const int va = i < a.size() ? a[i] : 0;
        const int vb = i < b.size() ? b[i] : 0;
        if (vb != va) {
            return vb > va;
        }
    }
    return false;
}

// Whether a deleted folder may be moved into the trash: not the root, not the trash, nor a folder that holds it.
inline bool CanMoveToTrash(std::string_view path, std::string_view trash) {
    while (path.size() > 1 && path.back() == '/') {
        path.remove_suffix(1);
    }
    if (path.size() < 2 || path.front() != '/') {
        return false;
    }
    const auto same = [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    };
    if (path.size() > trash.size()) {
        return true;
    }
    for (size_t i = 0; i < path.size(); ++i) {
        if (!same(path[i], trash[i])) {
            return true;
        }
    }
    return path.size() < trash.size() && trash[path.size()] != '/';
}

inline std::string ToLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

inline bool EndsWithIC(std::string_view s, std::string_view suffix) {
    if (s.size() < suffix.size()) {
        return false;
    }
    const size_t off = s.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[off + i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
}

inline bool IsInstallableGameExt(std::string_view filename) {
    return EndsWithIC(filename, ".nsp") || EndsWithIC(filename, ".nsz") ||
           EndsWithIC(filename, ".xci") || EndsWithIC(filename, ".xcz");
}

// Returns true if extracting an official Atmosphère ZIP entry should skip
// overwriting an existing user config file on the SD card.
inline bool ShouldPreserveUserAmsFile(std::string_view zip_rel_path, bool dest_exists) {
    if (!dest_exists) {
        return false;
    }
    std::string p = ToLowerAscii(zip_rel_path);
    while (!p.empty() && p.front() == '/') {
        p.erase(p.begin());
    }
    if (p == "exosphere.ini" || p == "bootloader/hekate_ipl.ini" || p == "hbmenu.nro") {
        return true;
    }
    if (p.starts_with("atmosphere/config/") && EndsWithIC(p, ".ini")) {
        return true;
    }
    if (p.starts_with("atmosphere/hosts/")) {
        return true;
    }
    return false;
}

// Builds a temporary Hekate hekate_ipl.ini that immediately chainloads nox_updater.bin.
inline std::string BuildTempHekateAutobootIni(std::string_view payload_rel_path = "bootloader/payloads/nox_updater.bin") {
    std::string ini;
    ini.reserve(256);
    ini += "[config]\n";
    ini += "autoboot=1\n";
    ini += "autoboot_list=0\n";
    ini += "bootwait=0\n";
    ini += "backlight=100\n";
    ini += "autohosoff=0\n";
    ini += "autonogc=1\n";
    ini += "updater2p=0\n";
    ini += "bootprotect=0\n\n";
    ini += "[Nox Updater]\n";
    ini += "payload=";
    ini += payload_rel_path;
    ini += "\n";
    return ini;
}

// Resolves install destination path for Nox Self-Updater:
// replaces whatever file Nox is currently running from (e.g. /hbmenu.nro or /switch/nox/nox.nro).
inline std::string ResolveSelfUpdateDest(std::string_view exe_path, std::string_view fallback) {
    std::string_view p = exe_path;
    if (p.size() >= 5 && (p.starts_with("sdmc:") || p.starts_with("SDMC:"))) {
        p.remove_prefix(5);
    }
    if (p.empty()) {
        return std::string{fallback};
    }
    std::string out{p};
    if (out.front() != '/') {
        out.insert(out.begin(), '/');
    }
    return out;
}

} // namespace nox::logic

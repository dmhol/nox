#include "core/app_groups.hpp"
#include "app_config.hpp"
#include "fs.hpp"

#include <yyjson.h>
#include <algorithm>
#include <cstring>
#include <strings.h>

namespace nox {
namespace {

constexpr const char* GROUPS_FILE_PATH = "/config/nox/groups.json";

std::string TrimName(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

bool SamePath(const std::string& a, const std::string& b) {
    return strcasecmp(a.c_str(), b.c_str()) == 0;
}

} // namespace

std::vector<AppFolder>::iterator AppGroups::FindIter(const std::string& name) {
    return std::find_if(m_folders.begin(), m_folders.end(), [&name](const AppFolder& f) {
        return strcasecmp(f.name.c_str(), name.c_str()) == 0;
    });
}

std::vector<AppFolder>::const_iterator AppGroups::FindIter(const std::string& name) const {
    return std::find_if(m_folders.cbegin(), m_folders.cend(), [&name](const AppFolder& f) {
        return strcasecmp(f.name.c_str(), name.c_str()) == 0;
    });
}

void AppGroups::Load() {
    m_folders.clear();
    fs::FsNativeSd sd;
    if (R_FAILED(sd.GetFsOpenResult()) || !sd.FileExists(GROUPS_FILE_PATH)) {
        return;
    }

    std::vector<u8> buf;
    if (R_FAILED(sd.read_entire_file(GROUPS_FILE_PATH, buf)) || buf.empty()) {
        return;
    }

    yyjson_doc* doc = yyjson_read(reinterpret_cast<const char*>(buf.data()), buf.size(), 0);
    if (!doc) {
        return;
    }
    ON_SCOPE_EXIT(yyjson_doc_free(doc));

    yyjson_val* root = yyjson_doc_get_root(doc);
    yyjson_val* folders = yyjson_obj_get(root, "folders");
    if (!yyjson_is_arr(folders)) {
        return;
    }

    size_t idx = 0, max = 0;
    yyjson_val* fval = nullptr;
    yyjson_arr_foreach(folders, idx, max, fval) {
        const char* raw_name = yyjson_get_str(yyjson_obj_get(fval, "name"));
        if (!raw_name) continue;
        const std::string name = TrimName(raw_name);
        if (name.empty() || HasFolder(name)) continue;

        AppFolder folder;
        folder.name = name;

        yyjson_val* apps = yyjson_obj_get(fval, "apps");
        if (yyjson_is_arr(apps)) {
            size_t aidx = 0, amax = 0;
            yyjson_val* aval = nullptr;
            yyjson_arr_foreach(apps, aidx, amax, aval) {
                const char* p = yyjson_get_str(aval);
                if (!p || !p[0]) continue;
                const std::string sp{p};
                const bool dup = std::any_of(folder.apps.begin(), folder.apps.end(),
                                             [&sp](const std::string& x) { return SamePath(x, sp); });
                if (!dup) {
                    folder.apps.push_back(sp);
                }
            }
        }
        m_folders.push_back(std::move(folder));
    }
}

void AppGroups::Save() const {
    yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
    if (!doc) return;
    ON_SCOPE_EXIT(yyjson_mut_doc_free(doc));

    yyjson_mut_val* root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);

    yyjson_mut_val* arr = yyjson_mut_arr(doc);
    yyjson_mut_obj_add_val(doc, root, "folders", arr);

    for (const auto& f : m_folders) {
        yyjson_mut_val* obj = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_strcpy(doc, obj, "name", f.name.c_str());

        yyjson_mut_val* apps = yyjson_mut_arr(doc);
        for (const auto& p : f.apps) {
            yyjson_mut_arr_add_strcpy(doc, apps, p.c_str());
        }
        yyjson_mut_obj_add_val(doc, obj, "apps", apps);
        yyjson_mut_arr_append(arr, obj);
    }

    size_t len = 0;
    char* json = yyjson_mut_write(doc, YYJSON_WRITE_PRETTY, &len);
    if (!json) return;
    ON_SCOPE_EXIT(std::free(json));

    fs::FsNativeSd sd;
    if (R_FAILED(sd.GetFsOpenResult())) return;
    sd.CreateDirectoryRecursively(config::CONFIG_DIR);
    sd.write_entire_file(GROUPS_FILE_PATH, std::span<const u8>{reinterpret_cast<const u8*>(json), len});
    sd.Commit();
}

bool AppGroups::HasFolder(const std::string& name) const {
    return FindIter(name) != m_folders.cend();
}

std::string AppGroups::FindFolderOfApp(const std::string& norm_path) const {
    for (const auto& f : m_folders) {
        for (const auto& p : f.apps) {
            if (SamePath(p, norm_path)) {
                return f.name;
            }
        }
    }
    return {};
}

bool AppGroups::CreateFolder(const std::string& raw_name) {
    const std::string name = TrimName(raw_name);
    if (name.empty() || HasFolder(name)) {
        return false;
    }
    m_folders.push_back(AppFolder{name, {}});
    Save();
    return true;
}

bool AppGroups::RenameFolder(const std::string& old_name, const std::string& raw_new_name) {
    const std::string new_name = TrimName(raw_new_name);
    if (new_name.empty()) return false;

    const auto it = FindIter(old_name);
    if (it == m_folders.end()) return false;

    if (strcasecmp(old_name.c_str(), new_name.c_str()) != 0 && HasFolder(new_name)) {
        return false;
    }
    it->name = new_name;
    Save();
    return true;
}

bool AppGroups::DeleteFolder(const std::string& name) {
    const auto it = FindIter(name);
    if (it == m_folders.end()) return false;
    m_folders.erase(it);
    Save();
    return true;
}

bool AppGroups::MoveAppToFolder(const std::string& norm_path, const std::string& folder_name) {
    const auto target = FindIter(folder_name);
    if (target == m_folders.end()) return false;

    // Remove from any other folder first (an app belongs to at most one folder)
    for (auto& f : m_folders) {
        f.apps.erase(std::remove_if(f.apps.begin(), f.apps.end(),
                                    [&norm_path](const std::string& p) { return SamePath(p, norm_path); }),
                     f.apps.end());
    }
    target->apps.push_back(norm_path);
    Save();
    return true;
}

bool AppGroups::RemoveAppFromFolders(const std::string& norm_path) {
    bool removed = false;
    for (auto& f : m_folders) {
        const size_t before = f.apps.size();
        f.apps.erase(std::remove_if(f.apps.begin(), f.apps.end(),
                                    [&norm_path](const std::string& p) { return SamePath(p, norm_path); }),
                     f.apps.end());
        if (f.apps.size() != before) removed = true;
    }
    if (removed) {
        Save();
    }
    return removed;
}

} // namespace nox

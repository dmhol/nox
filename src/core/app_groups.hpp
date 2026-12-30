#pragma once

#include <string>
#include <vector>

namespace nox {

struct AppFolder {
    std::string name;
    std::vector<std::string> apps; // Normalized lowercase/canonical .nro paths
};

// Virtual folder/group manager for Apps tab, persisted in /config/nox/groups.json.
// Never moves physical .nro files on SD so forwarders and Onyx Shell stay intact.
class AppGroups {
public:
    void Load();
    void Save() const;

    const std::vector<AppFolder>& Folders() const { return m_folders; }
    bool HasFolder(const std::string& name) const;
    std::string FindFolderOfApp(const std::string& norm_path) const;

    bool CreateFolder(const std::string& name);
    bool RenameFolder(const std::string& old_name, const std::string& new_name);
    bool DeleteFolder(const std::string& name);

    bool MoveAppToFolder(const std::string& norm_path, const std::string& folder_name);
    bool RemoveAppFromFolders(const std::string& norm_path);

private:
    std::vector<AppFolder>::iterator FindIter(const std::string& name);
    std::vector<AppFolder>::const_iterator FindIter(const std::string& name) const;

    std::vector<AppFolder> m_folders{};
};

} // namespace nox

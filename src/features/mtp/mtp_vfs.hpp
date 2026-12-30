#pragma once

#include "fs.hpp"
#include <haze.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>

namespace nox::features::mtp_vfs {

using OnStartCallback  = std::function<bool(const char* name, bool to_sd)>;
using OnWriteCallback  = std::function<bool(const void* buf, size_t size)>;
using OnCloseCallback  = std::function<Result()>;
using OnNroChange      = std::function<void(const char* path)>;

struct InstallHooks {
    Mutex mutex{};
    CondVar cv{};
    std::string current_file{};
    OnStartCallback on_start{};
    OnWriteCallback on_write{};
    OnCloseCallback on_close{};
    std::atomic_bool enabled{false};
    u32 in_flight{0};

    void ResetAndEnable(OnStartCallback start, OnWriteCallback write, OnCloseCallback close);
    void DisableAndWait();
};

class SdFsProxy final : public haze::FileSystemProxyImpl {
public:
    SdFsProxy(std::unique_ptr<fs::Fs> fs, const char* name, const char* display_name, OnNroChange on_nro_change);
    ~SdFsProxy();

    const char* GetName() const override { return m_name.c_str(); }
    const char* GetDisplayName() const override { return m_display_name.c_str(); }

    Result GetTotalSpace(const char* path, s64* out) override;
    Result GetFreeSpace(const char* path, s64* out) override;
    Result GetEntryType(const char* path, haze::FileAttrType* out_entry_type) override;
    Result GetEntryAttributes(const char* path, haze::FileAttr* out) override;
    Result CreateFile(const char* path, s64 size) override;
    Result DeleteFile(const char* path) override;
    Result RenameFile(const char* old_path, const char* new_path) override;
    Result OpenFile(const char* path, haze::FileOpenMode mode, haze::File* out_file) override;
    Result GetFileSize(haze::File* file, s64* out_size) override;
    Result SetFileSize(haze::File* file, s64 size) override;
    Result ReadFile(haze::File* file, s64 off, void* buf, u64 read_size, u64* out_bytes_read) override;
    Result WriteFile(haze::File* file, s64 off, const void* buf, u64 write_size) override;
    void CloseFile(haze::File* file) override;
    Result CreateDirectory(const char* path) override;
    Result DeleteDirectoryRecursively(const char* path) override;
    Result RenameDirectory(const char* old_path, const char* new_path) override;
    Result OpenDirectory(const char* path, haze::Dir* out_dir) override;
    Result ReadDirectory(haze::Dir* d, s64* out_total_entries, size_t max_entries, haze::DirEntry* buf) override;
    Result GetDirectoryEntryCount(haze::Dir* d, s64* out_count) override;
    void CloseDirectory(haze::Dir* d) override;

private:
    fs::FsPath FixPath(const char* path) const;
    void NotifyNro(const char* path) const;

    std::string m_name;
    std::string m_display_name;
    std::unique_ptr<fs::Fs> m_fs{};
    OnNroChange m_on_nro_change{};
    std::unordered_map<fs::File*, std::string> m_nro_writes{};
};

class InstallFsProxy final : public haze::FileSystemProxyImpl {
public:
    InstallFsProxy(const char* name, const char* display_name, bool to_sd, InstallHooks* hooks);

    void Reset();

    const char* GetName() const override { return m_name.c_str(); }
    const char* GetDisplayName() const override { return m_display_name.c_str(); }

    Result GetTotalSpace(const char* path, s64* out) override;
    Result GetFreeSpace(const char* path, s64* out) override;
    Result GetEntryType(const char* path, haze::FileAttrType* out_entry_type) override;
    Result CreateFile(const char* path, s64 size) override;
    Result DeleteFile(const char* path) override;
    Result RenameFile(const char* old_path, const char* new_path) override;
    Result OpenFile(const char* path, haze::FileOpenMode mode, haze::File* out_file) override;
    Result GetFileSize(haze::File* file, s64* out_size) override;
    Result SetFileSize(haze::File* file, s64 size) override;
    Result ReadFile(haze::File* file, s64 off, void* buf, u64 read_size, u64* out_bytes_read) override;
    Result WriteFile(haze::File* file, s64 off, const void* buf, u64 write_size) override;
    Result FlushFile(haze::File* file) override;
    void CloseFile(haze::File* file) override;
    Result CreateDirectory(const char* path) override;
    Result DeleteDirectoryRecursively(const char* path) override;
    Result RenameDirectory(const char* old_path, const char* new_path) override;
    Result OpenDirectory(const char* path, haze::Dir* out_dir) override;
    Result ReadDirectory(haze::Dir* d, s64* out_total_entries, size_t max_entries, haze::DirEntry* buf) override;
    Result GetDirectoryEntryCount(haze::Dir* d, s64* out_count) override;
    void CloseDirectory(haze::Dir* d) override;

private:
    struct Entry {
        std::string path;
        std::string parent;
        std::string name;
        haze::FileAttrType type{};
        s64 size{};
    };
    struct File {
        std::shared_ptr<Entry> entry;
        haze::FileOpenMode mode{};
        bool installing{false};
        bool committed{false};
    };
    struct Dir {
        std::vector<std::string> entries;
        size_t pos{0};
    };

    Result NormalizePath(const char* path, std::string& out_path, std::string& out_key) const;
    std::shared_ptr<Entry> FindEntry(const std::string& key);
    Result VerifyParent(const std::string& parent);
    Result CreateEntry(const char* path, s64 size, haze::FileAttrType type);
    bool BeginInstall(const std::string& path);
    Result CommitInstall(File* f);

    std::string m_name;
    std::string m_display_name;
    bool m_to_sd{true};
    InstallHooks* m_hooks{nullptr};
    Mutex m_entries_mutex{};
    std::map<std::string, std::shared_ptr<Entry>> m_entries{};
};

} // namespace nox::features::mtp_vfs

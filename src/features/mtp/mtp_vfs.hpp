#pragma once

#include "core/logic/transfer_state.hpp"
#include "fs.hpp"
#include "utils/thread.hpp"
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

// What goes on with the microSD over MTP, for the screen. Written by the MTP threads, read by the UI.
class Activity final {
public:
    struct Deleted {
        u64 files{0};
        bool running{false};
        bool visible{false};
    };

    Activity() { mutexInit(&m_mutex); }

    void Begin(const char* path, bool to_switch, s64 size);
    void SetSize(s64 size);
    // An error once the user has cancelled.
    Result Progress(s64 off, s64 length);
    void End();
    void FileDeleted(const char* path);
    void SetEmptying(bool emptying);

    void Cancel();
    logic::TransferState Transfer() const;
    Deleted DeletedFiles() const;

private:
    mutable Mutex m_mutex{};
    logic::TransferState m_transfer{};
    std::string m_broken{}; // a copy that broke off: its removal is not news
    bool m_emptying{false};
    u64 m_deleted{0};
    u64 m_deleted_ns{0};
};

// Empties deleted folders in the background. A folder of many thousand files takes minutes to delete, the PC waits for
// the answer much less and then keeps showing files that are gone. So the folder is moved away, which is instant.
class FolderTrash final {
public:
    FolderTrash(fs::Fs& fs, std::shared_ptr<Activity> activity);
    ~FolderTrash();
    FolderTrash(const FolderTrash&) = delete;
    FolderTrash& operator=(const FolderTrash&) = delete;

    // false: nothing was moved, delete it in place.
    bool Take(const fs::FsPath& path);

private:
    void Run();
    bool Empty(const fs::FsPath& path);

    fs::Fs& m_fs;
    std::shared_ptr<Activity> m_activity;
    Mutex m_mutex{};
    CondVar m_cv{};
    std::atomic_bool m_stop{false};
    bool m_pending{true}; // a previous run may have left something
    u32 m_next{0};
    std::unique_ptr<sphaira::utils::Async> m_thread{};
};

class SdFsProxy final : public haze::FileSystemProxyImpl {
public:
    SdFsProxy(std::unique_ptr<fs::Fs> fs, const char* name, const char* display_name, OnNroChange on_nro_change,
              std::shared_ptr<Activity> activity);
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
    std::unique_ptr<FolderTrash> m_trash{}; // after m_fs: it must go first
    OnNroChange m_on_nro_change{};
    std::unordered_map<fs::File*, std::string> m_nro_writes{};
    std::shared_ptr<Activity> m_activity;
    fs::File* m_shown{nullptr}; // the file whose progress is shown
    std::string m_created{};    // the size comes with CreateFile, before the file is opened
    s64 m_created_size{0};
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

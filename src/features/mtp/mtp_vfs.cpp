#include "features/mtp/mtp_vfs.hpp"
#include "app.hpp"
#include "app_config.hpp"
#include "core/logic/nox_logic.hpp"
#include "log.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string_view>
#include <strings.h>
#include <vector>

namespace nox::features::mtp_vfs {
namespace {

struct HooksGuard {
    explicit HooksGuard(InstallHooks* hooks) {
        if (!hooks) return;
        SCOPED_MUTEX(&hooks->mutex);
        if (!hooks->enabled.load()) return;
        m_hooks = hooks;
        m_hooks->in_flight++;
    }
    ~HooksGuard() {
        if (!m_hooks) return;
        SCOPED_MUTEX(&m_hooks->mutex);
        m_hooks->in_flight--;
        condvarWakeAll(&m_hooks->cv);
    }
    explicit operator bool() const { return m_hooks != nullptr; }

private:
    InstallHooks* m_hooks{nullptr};
};

std::string GetParent(std::string_view p) {
    const auto slash = p.find_last_of('/');
    return (!slash || slash == std::string_view::npos) ? "/" : std::string{p.substr(0, slash)};
}

std::string GetFileName(std::string_view p) {
    const auto slash = p.find_last_of('/');
    return slash == std::string_view::npos ? std::string{p} : std::string{p.substr(slash + 1)};
}

} // namespace

void InstallHooks::ResetAndEnable(OnStartCallback start, OnWriteCallback write, OnCloseCallback close) {
    mutexInit(&mutex);
    condvarInit(&cv);
    SCOPED_MUTEX(&mutex);
    current_file.clear();
    in_flight = 0;
    on_start = std::move(start);
    on_write = std::move(write);
    on_close = std::move(close);
    enabled.store(true);
}

void InstallHooks::DisableAndWait() {
    enabled.store(false);
    SCOPED_MUTEX(&mutex);
    while (in_flight > 0) {
        condvarWaitTimeout(&cv, &mutex, 100'000'000ULL);
    }
    on_start = {};
    on_write = {};
    on_close = {};
    current_file.clear();
}

// ============================================================================
// Activity
// ============================================================================

namespace {

constexpr u64 DELETED_SHOWN_NS = 10'000'000'000ULL;

u64 NowNs() {
    return armTicksToNs(armGetSystemTick());
}

// libhaze may start a path with two slashes.
const char* OneSlash(const char* path) {
    while (path[0] == '/' && path[1] == '/') ++path;
    return path;
}

} // namespace

void Activity::Begin(const char* path, bool to_switch, s64 size) {
    SCOPED_MUTEX(&m_mutex);
    m_transfer.Begin(OneSlash(path), to_switch, size, NowNs());
}

void Activity::SetSize(s64 size) {
    SCOPED_MUTEX(&m_mutex);
    m_transfer.SetSize(size);
}

Result Activity::Progress(s64 off, s64 length) {
    SCOPED_MUTEX(&m_mutex);
    R_UNLESS(!m_transfer.cancelled, Result_TransferCancelled);
    m_transfer.Progress(off, length, NowNs());
    R_SUCCEED();
}

void Activity::End() {
    SCOPED_MUTEX(&m_mutex);
    if (!m_transfer.End(NowNs())) {
        m_broken = m_transfer.path;
    }
}

void Activity::FileDeleted(const char* path) {
    SCOPED_MUTEX(&m_mutex);
    if (m_broken == OneSlash(path)) {
        m_broken.clear();
        return;
    }
    const u64 now = NowNs();
    if (!m_emptying && now - m_deleted_ns >= DELETED_SHOWN_NS) {
        m_deleted = 0;
    }
    ++m_deleted;
    m_deleted_ns = now;
}

void Activity::SetEmptying(bool emptying) {
    SCOPED_MUTEX(&m_mutex);
    const u64 now = NowNs();
    if (emptying && !m_emptying && now - m_deleted_ns >= DELETED_SHOWN_NS) {
        m_deleted = 0;
    }
    m_emptying = emptying;
    m_deleted_ns = now;
}

void Activity::Cancel() {
    SCOPED_MUTEX(&m_mutex);
    m_transfer.cancelled = true;
}

logic::TransferState Activity::Transfer() const {
    SCOPED_MUTEX(&m_mutex);
    return m_transfer;
}

Activity::Deleted Activity::DeletedFiles() const {
    SCOPED_MUTEX(&m_mutex);
    return {m_deleted, m_emptying, m_emptying || (m_deleted && NowNs() - m_deleted_ns < DELETED_SHOWN_NS)};
}

// ============================================================================
// FolderTrash
// ============================================================================

FolderTrash::FolderTrash(fs::Fs& fs, std::shared_ptr<Activity> activity) : m_fs{fs}, m_activity{std::move(activity)} {
    mutexInit(&m_mutex);
    condvarInit(&m_cv);
    m_thread = std::make_unique<sphaira::utils::Async>([this]() { Run(); });
    if (!m_thread->IsRunning()) {
        log_write("[MTP] no thread for the trash, folders are deleted in place\n");
    }
}

FolderTrash::~FolderTrash() {
    {
        SCOPED_MUTEX(&m_mutex);
        m_stop.store(true);
        condvarWakeAll(&m_cv);
    }
    m_thread.reset(); // what is left is deleted at the next start
}

bool FolderTrash::Take(const fs::FsPath& path) {
    if (!m_thread->IsRunning() || !logic::CanMoveToTrash(path.s, config::TRASH_DIR)) {
        return false;
    }

    SCOPED_MUTEX(&m_mutex);
    m_fs.CreateDirectoryRecursively(config::TRASH_DIR);

    fs::FsPath to;
    FsDirEntryType type;
    do {
        std::snprintf(to, sizeof(to), "%s/%u", config::TRASH_DIR, m_next++);
    } while (R_SUCCEEDED(m_fs.GetEntryType(to, &type)));

    if (const Result rc = m_fs.RenameDirectory(path, to); R_FAILED(rc)) {
        log_write("[MTP] could not move %s to the trash: 0x%X\n", path.s, rc);
        return false;
    }
    m_pending = true;
    condvarWakeAll(&m_cv);
    return true;
}

void FolderTrash::Run() {
    while (true) {
        {
            SCOPED_MUTEX(&m_mutex);
            while (!m_pending && !m_stop.load()) {
                condvarWait(&m_cv, &m_mutex);
            }
            if (m_stop.load()) return;
            m_pending = false;
        }
        FsDirEntryType type;
        if (R_FAILED(m_fs.GetEntryType(config::TRASH_DIR, &type))) {
            continue;
        }
        m_activity->SetEmptying(true);
        sphaira::App::SetAutoSleepDisabled(true);
        if (!Empty(config::TRASH_DIR) && !m_stop.load()) {
            log_write("[MTP] not everything in the trash could be deleted\n");
        }
        sphaira::App::SetAutoSleepDisabled(false);
        m_activity->SetEmptying(false);
    }
}

bool FolderTrash::Empty(const fs::FsPath& path) {
    // Listed in small parts, each closed before anything in it is deleted.
    std::vector<FsDirectoryEntry> entries(32);
    while (!m_stop.load()) {
        s64 count = 0;
        {
            fs::Dir dir;
            if (R_FAILED(m_fs.OpenDirectory(path, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles | FsDirOpenMode_NoFileSize, &dir)) ||
                R_FAILED(dir.Read(&count, entries.size(), entries.data()))) {
                return false;
            }
        }
        if (count <= 0) {
            return true;
        }
        s64 deleted = 0;
        for (s64 i = 0; i < count && !m_stop.load(); ++i) {
            const auto child = std::make_unique<fs::FsPath>(fs::AppendPath(path, entries[i].name));
            const bool is_dir = entries[i].type == FsDirEntryType_Dir;
            if ((!is_dir || Empty(*child)) && R_SUCCEEDED(is_dir ? m_fs.DeleteDirectory(*child) : m_fs.DeleteFile(*child))) {
                ++deleted;
                if (!is_dir) {
                    m_activity->FileDeleted(*child);
                }
            }
        }
        if (!deleted) {
            return false; // the same entries would come again for ever
        }
    }
    return false;
}

// ============================================================================
// SdFsProxy
// ============================================================================

SdFsProxy::SdFsProxy(std::unique_ptr<fs::Fs> fs, const char* name, const char* display_name, OnNroChange on_nro_change,
                     std::shared_ptr<Activity> activity)
: m_name{name}
, m_display_name{display_name}
, m_fs{std::move(fs)}
, m_on_nro_change{std::move(on_nro_change)}
, m_activity{std::move(activity)} {
    m_trash = std::make_unique<FolderTrash>(*m_fs, m_activity);
}

SdFsProxy::~SdFsProxy() {
    m_trash.reset();
    if (m_fs && m_fs->IsNative()) {
        auto* native = static_cast<fs::FsNative*>(m_fs.get());
        fsFsCommit(&native->m_fs);
    }
}

fs::FsPath SdFsProxy::FixPath(const char* path) const {
    std::string_view root{m_fs->Root()};
    std::string_view rest{path ? path : ""};
    if (!m_name.empty() && !strncasecmp(rest.data(), m_name.c_str(), m_name.size())) {
        rest.remove_prefix(m_name.size());
    }
    while (!root.empty() && root.back() == '/') root.remove_suffix(1);
    while (!rest.empty() && rest.front() == '/') rest.remove_prefix(1);

    fs::FsPath buf;
    std::snprintf(buf, sizeof(buf), "%.*s/%.*s",
                  static_cast<int>(root.size()), root.data(),
                  static_cast<int>(rest.size()), rest.data());
    return buf;
}

void SdFsProxy::NotifyNro(const char* path) const {
    if (m_on_nro_change && path) {
        m_on_nro_change(path);
    }
}

Result SdFsProxy::GetTotalSpace(const char* path, s64* out) {
    if (m_fs->IsNative()) {
        return fsFsGetTotalSpace(&static_cast<fs::FsNative*>(m_fs.get())->m_fs, FixPath(path), out);
    }
    *out = 256LL * 1024 * 1024 * 1024;
    R_SUCCEED();
}

Result SdFsProxy::GetFreeSpace(const char* path, s64* out) {
    if (m_fs->IsNative()) {
        return fsFsGetFreeSpace(&static_cast<fs::FsNative*>(m_fs.get())->m_fs, FixPath(path), out);
    }
    *out = 256LL * 1024 * 1024 * 1024;
    R_SUCCEED();
}

Result SdFsProxy::GetEntryType(const char* path, haze::FileAttrType* out_entry_type) {
    FsDirEntryType type;
    R_TRY(m_fs->GetEntryType(FixPath(path), &type));
    *out_entry_type = (type == FsDirEntryType_Dir) ? haze::FileAttrType_DIR : haze::FileAttrType_FILE;
    R_SUCCEED();
}

Result SdFsProxy::GetEntryAttributes(const char* path, haze::FileAttr* out) {
    const auto fixed = FixPath(path);
    FsDirEntryType type;
    R_TRY(m_fs->GetEntryType(fixed, &type));

    if (type == FsDirEntryType_File) {
        out->type = haze::FileAttrType_FILE;
        s64 size = 0;
        FsTimeStampRaw ts{};
        if (m_fs->IsNative()) {
            m_fs->GetFileTimeStampRaw(fixed, &ts);
            fs::File file;
            if (R_SUCCEEDED(m_fs->OpenFile(fixed, FsOpenMode_Read, &file))) {
                file.GetSize(&size);
            }
        } else {
            R_TRY(m_fs->FileGetSizeAndTimestamp(fixed, &ts, &size));
        }
        out->size = size;
        if (ts.is_valid) {
            out->ctime = ts.created;
            out->mtime = ts.modified;
        }
    } else {
        out->type = haze::FileAttrType_DIR;
    }
    R_SUCCEED();
}

Result SdFsProxy::CreateFile(const char* path, s64 size) {
    const u32 opt = size >= 0xFFFFFFFF ? FsCreateOption_BigFile : 0;
    R_TRY(m_fs->CreateFile(FixPath(path), 0, opt));
    m_created = path;
    m_created_size = size >= 0xFFFFFFFF ? 0 : size; // past 4 GiB it may be just "unknown"
    R_SUCCEED();
}

Result SdFsProxy::DeleteFile(const char* path) {
    R_TRY(m_fs->DeleteFile(FixPath(path)));
    m_activity->FileDeleted(path);
    if (logic::EndsWithIC(path, ".nro")) {
        NotifyNro(path);
    }
    R_SUCCEED();
}

Result SdFsProxy::RenameFile(const char* old_path, const char* new_path) {
    R_TRY(m_fs->RenameFile(FixPath(old_path), FixPath(new_path)));
    if (logic::EndsWithIC(old_path, ".nro") || logic::EndsWithIC(new_path, ".nro")) {
        NotifyNro(new_path);
    }
    R_SUCCEED();
}

Result SdFsProxy::OpenFile(const char* path, haze::FileOpenMode mode, haze::File* out_file) {
    const u32 flags = (mode == haze::FileOpenMode_WRITE)
        ? (FsOpenMode_Write | FsOpenMode_Append)
        : FsOpenMode_Read;
    auto* f = new fs::File();
    const Result rc = m_fs->OpenFile(FixPath(path), flags, f);
    if (R_FAILED(rc)) {
        delete f;
        return rc;
    }
    if (mode == haze::FileOpenMode_WRITE && logic::EndsWithIC(path, ".nro")) {
        m_nro_writes.emplace(f, path);
    }
    s64 size = 0;
    if (mode == haze::FileOpenMode_READ) {
        f->GetSize(&size);
    } else if (m_created == path) {
        size = m_created_size;
    }
    m_activity->Begin(path, mode == haze::FileOpenMode_WRITE, size);
    m_shown = f;
    out_file->impl = f;
    R_SUCCEED();
}

Result SdFsProxy::GetFileSize(haze::File* file, s64* out_size) {
    return static_cast<fs::File*>(file->impl)->GetSize(out_size);
}

Result SdFsProxy::SetFileSize(haze::File* file, s64 size) {
    R_TRY(static_cast<fs::File*>(file->impl)->SetSize(size));
    if (file->impl == m_shown) {
        m_activity->SetSize(size);
    }
    R_SUCCEED();
}

Result SdFsProxy::ReadFile(haze::File* file, s64 off, void* buf, u64 read_size, u64* out_bytes_read) {
    R_TRY(static_cast<fs::File*>(file->impl)->Read(off, buf, read_size, FsReadOption_None, out_bytes_read));
    return file->impl == m_shown ? m_activity->Progress(off, *out_bytes_read) : 0;
}

Result SdFsProxy::WriteFile(haze::File* file, s64 off, const void* buf, u64 write_size) {
    R_TRY(static_cast<fs::File*>(file->impl)->Write(off, buf, write_size, FsWriteOption_None));
    return file->impl == m_shown ? m_activity->Progress(off, write_size) : 0;
}

void SdFsProxy::CloseFile(haze::File* file) {
    auto* f = static_cast<fs::File*>(file->impl);
    if (f) {
        if (f == m_shown) {
            m_shown = nullptr;
            m_activity->End();
        }
        const auto nro_node = m_nro_writes.extract(f);
        delete f;
        file->impl = nullptr;
        if (nro_node) {
            NotifyNro(nro_node.mapped().c_str());
        }
    }
}

Result SdFsProxy::CreateDirectory(const char* path) {
    return m_fs->CreateDirectory(FixPath(path));
}

Result SdFsProxy::DeleteDirectoryRecursively(const char* path) {
    const auto fixed = FixPath(path);
    if (!m_trash->Take(fixed)) {
        R_TRY(m_fs->DeleteDirectoryRecursively(fixed));
    }
    NotifyNro(path);
    R_SUCCEED();
}

Result SdFsProxy::RenameDirectory(const char* old_path, const char* new_path) {
    R_TRY(m_fs->RenameDirectory(FixPath(old_path), FixPath(new_path)));
    NotifyNro(new_path);
    R_SUCCEED();
}

Result SdFsProxy::OpenDirectory(const char* path, haze::Dir* out_dir) {
    auto* d = new fs::Dir();
    const Result rc = m_fs->OpenDirectory(
        FixPath(path),
        FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles | FsDirOpenMode_NoFileSize,
        d
    );
    if (R_FAILED(rc)) {
        delete d;
        return rc;
    }
    out_dir->impl = d;
    R_SUCCEED();
}

Result SdFsProxy::ReadDirectory(haze::Dir* d, s64* out_total_entries, size_t max_entries, haze::DirEntry* buf) {
    auto* dir = static_cast<fs::Dir*>(d->impl);
    std::vector<FsDirectoryEntry> entries(max_entries);
    R_TRY(dir->Read(out_total_entries, entries.size(), entries.data()));
    for (s64 i = 0; i < *out_total_entries; ++i) {
        std::strncpy(buf[i].name, entries[i].name, sizeof(buf[i].name) - 1);
        buf[i].name[sizeof(buf[i].name) - 1] = '\0';
        buf[i].has_type = true;
        buf[i].type = (entries[i].type == FsDirEntryType_Dir) ? haze::FileAttrType_DIR : haze::FileAttrType_FILE;
    }
    R_SUCCEED();
}

Result SdFsProxy::GetDirectoryEntryCount(haze::Dir* d, s64* out_count) {
    return static_cast<fs::Dir*>(d->impl)->GetEntryCount(out_count);
}

void SdFsProxy::CloseDirectory(haze::Dir* d) {
    delete static_cast<fs::Dir*>(d->impl);
    d->impl = nullptr;
}

// ============================================================================
// InstallFsProxy
// ============================================================================

InstallFsProxy::InstallFsProxy(const char* name, const char* display_name, bool to_sd, InstallHooks* hooks)
: m_name{name}
, m_display_name{display_name}
, m_to_sd{to_sd}
, m_hooks{hooks} {
    mutexInit(&m_entries_mutex);
}

void InstallFsProxy::Reset() {
    SCOPED_MUTEX(&m_entries_mutex);
    m_entries.clear();
}

Result InstallFsProxy::GetTotalSpace(const char* /*path*/, s64* out) {
    const auto sid = m_to_sd ? FsContentStorageId_SdCard : FsContentStorageId_User;
    return fs::FsNativeContentStorage(sid).GetTotalSpace("/", out);
}

Result InstallFsProxy::GetFreeSpace(const char* /*path*/, s64* out) {
    const auto sid = m_to_sd ? FsContentStorageId_SdCard : FsContentStorageId_User;
    return fs::FsNativeContentStorage(sid).GetFreeSpace("/", out);
}

Result InstallFsProxy::GetEntryType(const char* path, haze::FileAttrType* out_entry_type) {
    std::string norm, key;
    R_TRY(NormalizePath(path, norm, key));
    if (key == "/") {
        *out_entry_type = haze::FileAttrType_DIR;
        R_SUCCEED();
    }
    SCOPED_MUTEX(&m_entries_mutex);
    auto entry = FindEntry(key);
    R_UNLESS(entry, FsError_PathNotFound);
    *out_entry_type = entry->type;
    R_SUCCEED();
}

Result InstallFsProxy::CreateFile(const char* path, s64 size) {
    R_UNLESS(m_hooks && m_hooks->enabled.load(), FsError_NotImplemented);
    R_UNLESS(size >= 0, FsError_NotImplemented);
    const Result rc = CreateEntry(path, size, haze::FileAttrType_FILE);
    if (rc == FsError_PathAlreadyExists && R_SUCCEEDED(DeleteFile(path))) {
        return CreateEntry(path, size, haze::FileAttrType_FILE);
    }
    return rc;
}

Result InstallFsProxy::DeleteFile(const char* path) {
    std::string norm, key;
    R_TRY(NormalizePath(path, norm, key));
    SCOPED_MUTEX(&m_entries_mutex);
    const auto it = m_entries.find(key);
    R_UNLESS(it != m_entries.end() && it->second->type == haze::FileAttrType_FILE, FsError_PathNotFound);
    m_entries.erase(it);
    R_SUCCEED();
}

Result InstallFsProxy::RenameFile(const char* old_path, const char* new_path) {
    std::string old_norm, old_key, new_norm, new_key;
    R_TRY(NormalizePath(old_path, old_norm, old_key));
    R_TRY(NormalizePath(new_path, new_norm, new_key));
    R_UNLESS(new_key != "/", FsError_PathAlreadyExists);

    SCOPED_MUTEX(&m_entries_mutex);
    const auto it = m_entries.find(old_key);
    R_UNLESS(it != m_entries.end() && it->second->type == haze::FileAttrType_FILE, FsError_PathNotFound);
    R_TRY(VerifyParent(GetParent(new_key)));
    auto entry = it->second;
    if (old_key != new_key) {
        R_UNLESS(!m_entries.contains(new_key), FsError_PathAlreadyExists);
        m_entries.erase(it);
        entry->path = std::move(new_norm);
        entry->parent = GetParent(new_key);
        entry->name = GetFileName(entry->path);
        m_entries.emplace(std::move(new_key), std::move(entry));
    } else {
        entry->path = std::move(new_norm);
        entry->name = GetFileName(entry->path);
    }
    R_SUCCEED();
}

Result InstallFsProxy::OpenFile(const char* path, haze::FileOpenMode mode, haze::File* out_file) {
    if (mode == haze::FileOpenMode_WRITE) {
        R_UNLESS(m_hooks && m_hooks->enabled.load(), FsError_NotImplemented);
    }

    std::string norm, key;
    R_TRY(NormalizePath(path, norm, key));

    std::shared_ptr<Entry> entry;
    {
        SCOPED_MUTEX(&m_entries_mutex);
        entry = FindEntry(key);
        R_UNLESS(entry && entry->type == haze::FileAttrType_FILE, FsError_PathNotFound);
    }

    auto* f = new File();
    f->entry = std::move(entry);
    f->mode = mode;

    if (mode == haze::FileOpenMode_WRITE) {
        f->installing = logic::IsInstallableGameExt(f->entry->name);
        if (f->installing) {
            std::string clean_name = f->entry->path;
            if (!clean_name.empty() && clean_name.front() == '/') {
                clean_name.erase(clean_name.begin());
            }
            if (!BeginInstall(clean_name)) {
                delete f;
                R_THROW(FsError_NotImplemented);
            }
        }
    }

    out_file->impl = f;
    R_SUCCEED();
}

Result InstallFsProxy::GetFileSize(haze::File* file, s64* out_size) {
    auto* f = static_cast<File*>(file->impl);
    R_UNLESS(f && f->entry, FsError_PathNotFound);
    SCOPED_MUTEX(&m_entries_mutex);
    *out_size = f->entry->size;
    R_SUCCEED();
}

Result InstallFsProxy::SetFileSize(haze::File* file, s64 size) {
    auto* f = static_cast<File*>(file->impl);
    R_UNLESS(f && f->entry && size >= 0, FsError_NotImplemented);
    SCOPED_MUTEX(&m_entries_mutex);
    f->entry->size = size;
    R_SUCCEED();
}

Result InstallFsProxy::ReadFile(haze::File* /*file*/, s64 /*off*/, void* /*buf*/, u64 /*read_size*/, u64* /*out_bytes_read*/) {
    R_THROW(FsError_NotImplemented);
}

Result InstallFsProxy::WriteFile(haze::File* file, s64 off, const void* buf, u64 write_size) {
    auto* f = static_cast<File*>(file->impl);
    R_UNLESS(f && f->entry && off >= 0, FsError_PathNotFound);

    if (f->installing) {
        HooksGuard guard{m_hooks};
        if (!guard) R_THROW(FsError_NotImplemented);

        OnWriteCallback on_write;
        {
            SCOPED_MUTEX(&m_hooks->mutex);
            on_write = m_hooks->on_write;
        }
        if (!on_write || !on_write(buf, write_size)) {
            R_THROW(FsError_NotImplemented);
        }
    } else if (!m_hooks || !m_hooks->enabled.load()) {
        R_THROW(FsError_NotImplemented);
    }

    SCOPED_MUTEX(&m_entries_mutex);
    if (write_size <= static_cast<u64>(std::numeric_limits<s64>::max() - off)) {
        f->entry->size = std::max<s64>(f->entry->size, off + static_cast<s64>(write_size));
    }
    R_SUCCEED();
}

Result InstallFsProxy::FlushFile(haze::File* file) {
    auto* f = static_cast<File*>(file->impl);
    R_UNLESS(f && f->entry, FsError_PathNotFound);
    if (!f->installing || f->committed) {
        R_SUCCEED();
    }
    const Result rc = CommitInstall(f);
    if (R_FAILED(rc)) {
        if (R_MODULE(rc) == Module_Fs) return rc;
        R_THROW(FsError_NotImplemented);
    }
    R_SUCCEED();
}

void InstallFsProxy::CloseFile(haze::File* file) {
    auto* f = static_cast<File*>(file->impl);
    if (!f) return;
    if (f->installing && !f->committed) {
        CommitInstall(f);
    }
    delete f;
    file->impl = nullptr;
}

Result InstallFsProxy::CreateDirectory(const char* path) {
    R_UNLESS(m_hooks && m_hooks->enabled.load(), FsError_NotImplemented);
    return CreateEntry(path, 0, haze::FileAttrType_DIR);
}

Result InstallFsProxy::DeleteDirectoryRecursively(const char* path) {
    std::string norm, key;
    R_TRY(NormalizePath(path, norm, key));
    R_UNLESS(key != "/", FsError_NotImplemented);
    SCOPED_MUTEX(&m_entries_mutex);
    auto root = FindEntry(key);
    R_UNLESS(root && root->type == haze::FileAttrType_DIR, FsError_PathNotFound);
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        if (it->first == key || (it->first.size() > key.size() && it->first.starts_with(key) && it->first[key.size()] == '/')) {
            it = m_entries.erase(it);
        } else {
            ++it;
        }
    }
    R_SUCCEED();
}

Result InstallFsProxy::RenameDirectory(const char* /*old_path*/, const char* /*new_path*/) {
    R_THROW(FsError_NotImplemented);
}

Result InstallFsProxy::OpenDirectory(const char* path, haze::Dir* out_dir) {
    std::string norm, key;
    R_TRY(NormalizePath(path, norm, key));
    auto* dir = new Dir();
    {
        SCOPED_MUTEX(&m_entries_mutex);
        if (key != "/") {
            auto entry = FindEntry(key);
            if (!entry || entry->type != haze::FileAttrType_DIR) {
                delete dir;
                R_THROW(FsError_PathNotFound);
            }
        }
        for (const auto& [k, entry] : m_entries) {
            if (entry->parent == key) {
                dir->entries.push_back(entry->name);
            }
        }
    }
    std::sort(dir->entries.begin(), dir->entries.end(), [](const std::string& a, const std::string& b) {
        return strcasecmp(a.c_str(), b.c_str()) < 0;
    });
    out_dir->impl = dir;
    R_SUCCEED();
}

Result InstallFsProxy::ReadDirectory(haze::Dir* d, s64* out_total_entries, size_t max_entries, haze::DirEntry* buf) {
    auto* dir = static_cast<Dir*>(d->impl);
    R_UNLESS(dir, FsError_PathNotFound);
    const size_t rem = dir->entries.size() - std::min(dir->pos, dir->entries.size());
    const size_t cnt = std::min(rem, max_entries);
    for (size_t i = 0; i < cnt; ++i) {
        std::snprintf(buf[i].name, sizeof(buf[i].name), "%s", dir->entries[dir->pos + i].c_str());
    }
    dir->pos += cnt;
    *out_total_entries = static_cast<s64>(cnt);
    R_SUCCEED();
}

Result InstallFsProxy::GetDirectoryEntryCount(haze::Dir* d, s64* out_count) {
    auto* dir = static_cast<Dir*>(d->impl);
    R_UNLESS(dir, FsError_PathNotFound);
    *out_count = static_cast<s64>(dir->entries.size());
    R_SUCCEED();
}

void InstallFsProxy::CloseDirectory(haze::Dir* d) {
    delete static_cast<Dir*>(d->impl);
    d->impl = nullptr;
}

Result InstallFsProxy::NormalizePath(const char* path, std::string& out_path, std::string& out_key) const {
    R_UNLESS(path, FsError_PathNotFound);
    std::string_view in{path};
    while (!in.empty() && in.front() == '/') in.remove_prefix(1);

    if (in.size() >= m_name.size() && !strncasecmp(in.data(), m_name.c_str(), m_name.size()) &&
        (in.size() == m_name.size() || in[m_name.size()] == '/')) {
        in.remove_prefix(m_name.size());
    }
    while (!in.empty() && in.front() == '/') in.remove_prefix(1);

    out_path = "/";
    while (!in.empty()) {
        const auto slash = in.find('/');
        const auto comp = in.substr(0, slash);
        R_UNLESS(!comp.empty() && comp != "." && comp != ".." && comp.find('\\') == std::string_view::npos,
                 FsError_PathNotFound);
        if (out_path.size() > 1) out_path.push_back('/');
        out_path.append(comp);
        if (slash == std::string_view::npos) break;
        in.remove_prefix(slash + 1);
        while (!in.empty() && in.front() == '/') in.remove_prefix(1);
    }

    out_key = logic::ToLowerAscii(out_path);
    R_SUCCEED();
}

std::shared_ptr<InstallFsProxy::Entry> InstallFsProxy::FindEntry(const std::string& key) {
    const auto it = m_entries.find(key);
    return it == m_entries.end() ? nullptr : it->second;
}

Result InstallFsProxy::VerifyParent(const std::string& parent) {
    if (parent == "/") R_SUCCEED();
    auto e = FindEntry(parent);
    R_UNLESS(e && e->type == haze::FileAttrType_DIR, FsError_PathNotFound);
    R_SUCCEED();
}

Result InstallFsProxy::CreateEntry(const char* path, s64 size, haze::FileAttrType type) {
    std::string norm, key;
    R_TRY(NormalizePath(path, norm, key));
    R_UNLESS(key != "/", FsError_PathAlreadyExists);

    const std::string parent = GetParent(key);
    SCOPED_MUTEX(&m_entries_mutex);
    R_TRY(VerifyParent(parent));
    R_UNLESS(!m_entries.contains(key), FsError_PathAlreadyExists);

    auto e = std::make_shared<Entry>();
    e->path = std::move(norm);
    e->parent = parent;
    e->name = GetFileName(e->path);
    e->type = type;
    e->size = size;
    m_entries.emplace(std::move(key), std::move(e));
    R_SUCCEED();
}

bool InstallFsProxy::BeginInstall(const std::string& path) {
    HooksGuard guard{m_hooks};
    if (!guard) return false;

    OnStartCallback on_start;
    {
        SCOPED_MUTEX(&m_hooks->mutex);
        if (!m_hooks->current_file.empty() || !m_hooks->on_start) {
            return false;
        }
        m_hooks->current_file = path;
        on_start = m_hooks->on_start;
    }

    if (!on_start(path.c_str(), m_to_sd)) {
        SCOPED_MUTEX(&m_hooks->mutex);
        m_hooks->current_file.clear();
        return false;
    }
    return true;
}

Result InstallFsProxy::CommitInstall(File* f) {
    f->committed = true;
    Result rc = 0;
    {
        HooksGuard guard{m_hooks};
        OnCloseCallback on_close;
        if (guard) {
            SCOPED_MUTEX(&m_hooks->mutex);
            on_close = m_hooks->on_close;
        }
        if (on_close) {
            rc = on_close();
        }
    }
    if (m_hooks) {
        SCOPED_MUTEX(&m_hooks->mutex);
        m_hooks->current_file.clear();
    }
    return rc;
}

} // namespace nox::features::mtp_vfs

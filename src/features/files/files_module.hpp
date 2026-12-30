#pragma once

#include "features/module.hpp"
#include "fs.hpp"
#include <memory>
#include <string>
#include <vector>

namespace nox::features {

class FilesModule final : public FeatureModule {
public:
    const char* Id() const override { return "files"; }
    const char* TitleKey() const override { return "Files"; }

    void OnEnter(Services& svc) override;

    // Safe to call from the UI thread at any time; the listing is rescanned on the next Update().
    void RequestRescan() { m_rescan_pending = true; }

    void Update(const ui::InputState& in, const Rect& area, Services& svc) override;
    void Draw(NVGcontext* vg, const Rect& area, Services& svc) override;
    std::vector<HintItem> GetHints(const Services& svc) const override;

private:
    struct Entry {
        std::string name;
        std::string display_name;
        std::string size_str;
        const char* tag{"FILE"};
        bool is_dir{false};
        bool is_game{false};
        bool is_zip{false};
        s64 size{0};
    };

    enum class ClipOp { None, Copy, Move };

    struct Clipboard {
        ClipOp op{ClipOp::None};
        bool from_sd{true};
        std::string root_mount{};
        std::string path{};
        std::string name{};
        bool is_dir{false};
    };

    std::unique_ptr<fs::Fs> OpenActiveFs() const;
    void RefreshDrives(Services& svc);
    void ScanDir();
    void EnterSelected(Services& svc);
    void GoUp();
    void OpenActionsModal(Services& svc);
    void PromptInstallGame(Services& svc, const Entry& e);
    void StartYatiInstall(Services& svc, const std::string& full_path, const std::string& name, bool to_sd);
    void StartExtractZip(Services& svc, const std::string& full_path, const std::string& name);
    void StartPaste(Services& svc);
    std::string JoinPath(const std::string& dir, const std::string& name) const;

    bool m_rescan_pending{false};
    bool m_using_sd{true};
    int m_usb_index{0};
    std::vector<UsbDrive> m_usb_drives{};
    std::string m_cwd{"/"};
    std::vector<Entry> m_entries{};
    int m_selected{0};
    int m_scroll{0};
    Clipboard m_clip{};

    std::vector<Rect> m_row_rects{};
    Rect m_sd_btn_rect{};
    Rect m_usb_btn_rect{};
};

} // namespace nox::features

#pragma once

#include "core/services.hpp"
#include "ui/input.hpp"
#include "ui/shell.hpp"

#include <nanovg.h>
#include <nanovg/dk_renderer.hpp>
#include <deko3d.hpp>
#include <array>
#include <memory>
#include <optional>
#include <switch.h>

namespace nox {

namespace features { class AppsModule; class FilesModule; }

class NoxApp {
public:
    explicit NoxApp(const char* argv0);
    ~NoxApp();

    void Run();

private:
    void InitGraphics();
    void ExitGraphics();
    void CreateFramebuffers();
    void DestroyFramebuffers();
    void RecordStaticCommands();
    void DetectEnvironment(const char* argv0);
    void WireServices();

    static constexpr unsigned NumFramebuffers = 2;
    static constexpr uint32_t StaticCmdSize   = 0x1000;

    Services m_svc{};
    ui::InputManager m_input{};
    std::unique_ptr<ui::Shell> m_shell{};
    features::AppsModule* m_apps_mod{nullptr};
    features::FilesModule* m_files_mod{nullptr};

    dk::UniqueDevice m_device{};
    dk::UniqueQueue m_queue{};
    std::optional<CMemPool> m_pool_images{};
    std::optional<CMemPool> m_pool_code{};
    std::optional<CMemPool> m_pool_data{};
    dk::UniqueCmdBuf m_cmdbuf{};
    CMemPool::Handle m_cmdmem{};
    dk::UniqueCmdBuf m_render_cmdbuf{};
    CMemPool::Handle m_render_cmdmem{};
    dk::Image m_depth_buffer{};
    CMemPool::Handle m_depth_mem{};
    std::array<dk::Image, NumFramebuffers> m_framebuffers{};
    std::array<CMemPool::Handle, NumFramebuffers> m_fb_mem{};
    std::array<DkCmdList, NumFramebuffers> m_fb_cmdlists{};
    DkCmdList m_render_cmdlist{};
    dk::UniqueSwapchain m_swapchain{};
    std::optional<nvg::DkRenderer> m_renderer{};
    NVGcontext* m_vg{nullptr};
};

} // namespace nox

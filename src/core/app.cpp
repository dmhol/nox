#include "core/app.hpp"
#include "app_config.hpp"
#include "core/i18n.hpp"
#include "core/reboot.hpp"
#include "download.hpp"
#include "engine/compat/app.hpp"
#include "evman.hpp"
#include "log.hpp"
#include "nro.hpp"
#include "owo.hpp"
#include "ui/widgets.hpp"

#include "features/apps/apps_module.hpp"
#include "features/files/files_module.hpp"
#include "features/mtp/mtp_module.hpp"
#include "features/ftp/ftp_module.hpp"
#include "features/atmosphere/atmosphere_module.hpp"
#include "features/options/options_module.hpp"
#if defined(NOX_ENABLE_MTP) && defined(NOX_ENABLE_FTP)
#include "features/transfers/transfers_module.hpp"
#endif

#include <nanovg_dk.h>
#include <cstring>

namespace nox {
namespace {

struct AmsEmummcPaths {
    char file_based_path[0x80];
    char nintendo[0x80];
};

void DetectEmummc(bool& is_emummc, bool& is_file_emummc) {
    is_emummc = false;
    is_file_emummc = false;
    SecmonArgs args{};
    args.X[0] = 0xF0000404; // smcAmsGetEmunandConfig
    args.X[1] = 0;
    AmsEmummcPaths paths{};
    args.X[2] = reinterpret_cast<u64>(&paths);
    svcCallSecureMonitor(&args);
    if (args.X[0] == 0) {
        const u32 type = static_cast<u32>(args.X[1]);
        is_emummc = (type != 0);
        is_file_emummc = (paths.file_based_path[0] != '\0');
    }
}

bool DetectNoxForwarder() {
    if (!sphaira::App::IsApplication()) {
        return false;
    }
    if (R_FAILED(romfsMountFromCurrentProcess("noxfwd"))) {
        return false;
    }
    ON_SCOPE_EXIT(romfsUnmount("noxfwd"));
    if (FILE* f = std::fopen("noxfwd:/nextNroPath", "rb")) {
        std::fclose(f);
        return true;
    }
    return false;
}

} // namespace

NoxApp::NoxApp(const char* argv0) {
    DetectEnvironment(argv0);
    m_svc.settings.Load();
    m_svc.groups.Load();
    i18n::SetLanguage(m_svc.settings.language);

    fs::FsNativeSd sd;
    sd.CreateDirectoryRecursively(config::CONFIG_DIR);
    sd.CreateDirectoryRecursively(config::CACHE_DIR);
    log_file_init();

    sphaira::App::BindServices(&m_svc);
    sphaira::curl::Init();
    m_svc.storage.Init(m_svc.settings.hdd_readonly);
    m_input.Init();
    InitGraphics();
    m_svc.vg = m_vg;

    m_shell = std::make_unique<ui::Shell>(m_svc);
    WireServices();

    // Register modular tabs in exact Hekate Nyx top-bar order
    auto apps_mod = std::make_unique<features::AppsModule>();
    m_apps_mod = apps_mod.get();
    m_shell->RegisterModule(std::move(apps_mod));
    auto files_mod = std::make_unique<features::FilesModule>();
    m_files_mod = files_mod.get();
    m_shell->RegisterModule(std::move(files_mod));
#if defined(NOX_ENABLE_MTP) && defined(NOX_ENABLE_FTP)
    m_shell->RegisterModule(std::make_unique<features::TransfersModule>());
#elif defined(NOX_ENABLE_MTP)
    m_shell->RegisterModule(std::make_unique<features::MtpModule>());
#elif defined(NOX_ENABLE_FTP)
    m_shell->RegisterModule(std::make_unique<features::FtpModule>());
#endif
    m_shell->RegisterModule(std::make_unique<features::AtmosphereModule>());
    m_shell->RegisterModule(std::make_unique<features::OptionsModule>());

    // Recover any stale 32-bit launch override if returning from an interrupted run
    sphaira::cleanup_32bit_launch();

    m_shell->StartAllModules();
}

NoxApp::~NoxApp() {
    if (m_shell) {
        m_shell->ShutdownAllModules();
        m_shell.reset();
    }
    sphaira::curl::ExitSignal();
    sphaira::curl::Exit();
    m_svc.storage.Exit();
    ExitGraphics();
    sphaira::App::BindServices(nullptr);
}

void NoxApp::DetectEnvironment(const char* argv0) {
    if (argv0 && argv0[0]) {
        m_svc.exe_path = sphaira::nro_normalise_path(argv0);
    } else {
        m_svc.exe_path = config::DEFAULT_NRO_PATH;
    }
    m_svc.is_application = sphaira::App::IsApplication();
    m_svc.can_set_cpu_cores = DetectNoxForwarder();
    DetectEmummc(m_svc.is_emummc, m_svc.is_file_emummc);
}

void NoxApp::WireServices() {
    m_svc.toast = [this](const std::string& msg) {
        if (m_shell) {
            m_shell->ShowToast(msg);
        }
    };
    m_svc.open_modal = [this](ModalRequest req) {
        if (m_shell) {
            m_shell->OpenModal(std::move(req));
        }
    };
    m_svc.run_progress = [this](std::unique_ptr<sphaira::ui::ProgressBox> pbox) {
        if (m_shell) {
            m_shell->RunProgress(std::move(pbox));
        }
    };
    m_svc.has_active_progress = [this]() -> bool {
        return m_shell && m_shell->HasActiveProgress();
    };
    m_svc.shutdown_modules = [this]() {
        if (m_shell) {
            m_shell->ShutdownAllModules();
        }
    };
    m_svc.refresh_apps = [this]() {
        if (m_apps_mod) {
            m_apps_mod->RequestRescan();
        }
    };
    m_svc.refresh_files = [this]() {
        if (m_files_mod) {
            m_files_mod->RequestRescan();
        }
    };
    m_svc.refresh_space = [this]() {
        m_svc.storage.RefreshSpace();
    };

    m_svc.launch_nro = [this](const std::string& path, sphaira::CpuCoreMode cores) {
        // Ensure clean teardown of FTP, MTP, USB HDD before handing off to hbloader!
        if (m_shell) {
            m_shell->ShutdownAllModules();
        }
        const Result rc = sphaira::nro_launch(path, {}, cores);
        if (R_FAILED(rc)) {
            if (m_shell) {
                m_shell->StartAllModules();
                char buf[128];
                std::snprintf(buf, sizeof(buf), "Launch failed (0x%08X)", rc);
                m_shell->ShowToast(buf);
            }
            return;
        }
        m_svc.nro_launch_pending = true;
        m_svc.exit_requested = true;
    };

    m_svc.install_forwarder = [this](const std::string& nro_path, sphaira::CpuCoreMode cores, bool to_sd) {
#ifdef NOX_ENABLE_FORWARDER
        sphaira::OwoConfig cfg{};
        cfg.nro_path = nro_path;
        cfg.core_mode = cores;
        if (R_FAILED(sphaira::nro_get_nacp(nro_path, cfg.nacp))) {
            m_svc.toast(i18n::Get("Failed to install forwarder"));
            return;
        }
        NacpLanguageEntry* lang = nullptr;
        if (R_SUCCEEDED(nacpGetLanguageEntry(&cfg.nacp, &lang)) && lang && lang->name[0]) {
            cfg.name = lang->name;
        } else {
            cfg.name = nro_path;
        }
        cfg.icon = sphaira::nro_get_icon(nro_path);
        const NcmStorageId sid = to_sd ? NcmStorageId_SdCard : NcmStorageId_BuiltInUser;

        auto pbox = std::make_unique<sphaira::ui::ProgressBox>(
            0,
            i18n::Get("Installing Forwarder"),
            cfg.name,
            [cfg, sid](sphaira::ui::ProgressBox* p) mutable -> Result {
                return sphaira::install_forwarder(p, cfg, sid);
            },
            [this](Result rc) {
                if (R_SUCCEEDED(rc)) {
                    m_svc.toast(i18n::Get("Forwarder installed!"));
                } else if (rc != Result_TransferCancelled) {
                    char buf[160];
                    std::snprintf(buf, sizeof(buf), "%s (0x%08X)", i18n::Get("Failed to install forwarder").c_str(), rc);
                    m_svc.toast(buf);
                }
            }
        );
        m_svc.run_progress(std::move(pbox));
#else
        m_svc.toast("Forwarder module disabled");
#endif
    };
}

void NoxApp::InitGraphics() {
    m_device = dk::DeviceMaker{}.create();
    m_queue = dk::QueueMaker{m_device}.setFlags(DkQueueFlags_Graphics).create();

    // Adaptive GPU image pool: 32 MB in Full RAM / 20 MB in Applet so 256x256 NRO icons never starve VRAM
    const size_t img_pool_bytes = m_svc.is_application ? (32ULL * 1024 * 1024) : (20ULL * 1024 * 1024);
    m_pool_images.emplace(m_device, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, img_pool_bytes);
    m_pool_code.emplace(m_device, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code, 128 * 1024);
    m_pool_data.emplace(m_device, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, 1 * 1024 * 1024);

    m_cmdbuf = dk::CmdBufMaker{m_device}.create();
    m_cmdmem = m_pool_data->allocate(StaticCmdSize);

    m_render_cmdbuf = dk::CmdBufMaker{m_device}.create();
    m_render_cmdmem = m_pool_data->allocate(StaticCmdSize);

    CreateFramebuffers();

    m_renderer.emplace(1280, 720, m_device, m_queue, *m_pool_images, *m_pool_code, *m_pool_data);
    m_vg = nvgCreateDk(&*m_renderer, NVG_ANTIALIAS);

    // Load Switch system fonts (includes full Latin + Cyrillic/Ukrainian + NintendoExt symbols)
    PlFontData font_std{}, font_ext{};
    int std_id = -1;
    int ext_id = -1;
    if (R_SUCCEEDED(plGetSharedFontByType(&font_std, PlSharedFontType_Standard))) {
        std_id = nvgCreateFontMem(m_vg, "Standard", static_cast<unsigned char*>(font_std.address), font_std.size, 0);
        if (R_SUCCEEDED(plGetSharedFontByType(&font_ext, PlSharedFontType_NintendoExt))) {
            ext_id = nvgCreateFontMem(m_vg, "Extended", static_cast<unsigned char*>(font_ext.address), font_ext.size, 0);
        }
    }
    nvgAddFallbackFontId(m_vg, std_id, ext_id);

    static constexpr unsigned char monospace_font[] = {
        #embed <fonts/JetBrainsMono-Regular.ttf>
    };
    const int mono_id = nvgCreateFontMem(m_vg, "Monospace", const_cast<unsigned char*>(monospace_font),
                                        sizeof(monospace_font), 0);

    static constexpr unsigned char navigation_font[] = {
        #embed <fonts/Onest-Medium.ttf>
    };
    const int nav_id = nvgCreateFontMem(m_vg, "Navigation", const_cast<unsigned char*>(navigation_font),
                                       sizeof(navigation_font), 0);

    static constexpr unsigned char navigation_emphasis_font[] = {
        #embed <fonts/Onest-SemiBold.ttf>
    };
    const int nav_emphasis_id = nvgCreateFontMem(m_vg, "NavigationEmphasis",
                                                const_cast<unsigned char*>(navigation_emphasis_font),
                                                sizeof(navigation_emphasis_font), 0);
    ui::SetTextFontIds(std_id, mono_id, nav_id, nav_emphasis_id);
    for (const int id : {mono_id, nav_id, nav_emphasis_id}) {
        nvgAddFallbackFontId(m_vg, id, std_id);
        nvgAddFallbackFontId(m_vg, id, ext_id);
    }
}

void NoxApp::ExitGraphics() {
    if (m_queue) {
        m_queue.waitIdle();
    }
    if (m_vg) {
        nvgDeleteDk(m_vg);
        m_vg = nullptr;
    }
    m_renderer.reset();
    DestroyFramebuffers();
    m_render_cmdmem.destroy();
    m_cmdmem.destroy();
    m_pool_data.reset();
    m_pool_code.reset();
    m_pool_images.reset();
}

void NoxApp::CreateFramebuffers() {
    m_swapchain = nullptr;
    m_cmdbuf.clear();
    m_cmdbuf.addMemory(m_cmdmem.getMemBlock(), m_cmdmem.getOffset(), m_cmdmem.getSize());

    dk::ImageLayout layout_depth{};
    dk::ImageLayoutMaker{m_device}
        .setFlags(DkImageFlags_UsageRender | DkImageFlags_HwCompression)
        .setFormat(DkImageFormat_S8)
        .setDimensions(1280, 720)
        .initialize(layout_depth);

    m_depth_mem = m_pool_images->allocate(layout_depth.getSize(), layout_depth.getAlignment());
    m_depth_buffer.initialize(layout_depth, m_depth_mem.getMemBlock(), m_depth_mem.getOffset());

    dk::ImageLayout layout_fb{};
    dk::ImageLayoutMaker{m_device}
        .setFlags(DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression)
        .setFormat(DkImageFormat_RGBA8_Unorm)
        .setDimensions(1280, 720)
        .initialize(layout_fb);

    std::array<DkImage const*, NumFramebuffers> fb_array{};
    for (unsigned i = 0; i < NumFramebuffers; ++i) {
        m_fb_mem[i] = m_pool_images->allocate(layout_fb.getSize(), layout_fb.getAlignment());
        m_framebuffers[i].initialize(layout_fb, m_fb_mem[i].getMemBlock(), m_fb_mem[i].getOffset());
        dk::ImageView color_target{m_framebuffers[i]};
        dk::ImageView depth_target{m_depth_buffer};
        m_cmdbuf.bindRenderTargets(&color_target, &depth_target);
        m_fb_cmdlists[i] = m_cmdbuf.finishList();
        fb_array[i] = &m_framebuffers[i];
    }

    m_swapchain = dk::SwapchainMaker{m_device, nwindowGetDefault(), fb_array}.create();
    RecordStaticCommands();
}

void NoxApp::DestroyFramebuffers() {
    if (!m_swapchain) {
        return;
    }
    m_queue.waitIdle();
    m_cmdbuf.clear();
    m_swapchain.destroy();
    for (unsigned i = 0; i < NumFramebuffers; ++i) {
        m_fb_mem[i].destroy();
    }
    m_depth_mem.destroy();
}

void NoxApp::RecordStaticCommands() {
    m_render_cmdbuf.clear();
    m_render_cmdbuf.addMemory(m_render_cmdmem.getMemBlock(), m_render_cmdmem.getOffset(), m_render_cmdmem.getSize());

    dk::RasterizerState rast{};
    dk::ColorState color{};
    dk::ColorWriteState write{};

    m_render_cmdbuf.setViewports(0, {{0.0f, 0.0f, 1280.0f, 720.0f, 0.0f, 1.0f}});
    m_render_cmdbuf.setScissors(0, {{0, 0, 1280, 720}});
    // Clear directly to Hekate Nyx matte graphite (#1B1B1B)
    m_render_cmdbuf.clearColor(0, DkColorMask_RGBA, 0x1B / 255.0f, 0x1B / 255.0f, 0x1B / 255.0f, 1.0f);
    m_render_cmdbuf.clearDepthStencil(true, 1.0f, 0xFF, 0);
    m_render_cmdbuf.bindRasterizerState(rast);
    m_render_cmdbuf.bindColorState(color);
    m_render_cmdbuf.bindColorWriteState(write);
    m_render_cmdlist = m_render_cmdbuf.finishList();
}

void NoxApp::Run() {
    while (appletMainLoop() && !m_svc.exit_requested) {
        // Dispatch async curl/download completion events on UI thread
        while (auto ev = sphaira::evman::pop()) {
            if (auto* dl = std::get_if<sphaira::curl::DownloadEventData>(&*ev)) {
                if (dl->callback && !dl->stoken.stop_requested()) {
                    dl->callback(dl->result);
                }
            }
        }

        const auto input = m_input.Poll();
        m_shell->Update(input);

        const int slot = m_queue.acquireImage(m_swapchain);
        m_queue.submitCommands(m_fb_cmdlists[slot]);
        m_queue.submitCommands(m_render_cmdlist);

        nvgBeginFrame(m_vg, 1280.0f, 720.0f, 1.0f);
        m_shell->Draw(m_vg);
        nvgEndFrame(m_vg);

        m_queue.presentImage(m_swapchain, slot);
    }

    if (m_svc.restart_requested && !m_svc.nro_launch_pending) {
        m_svc.launch_nro(m_svc.exe_path.toString(), sphaira::CpuCoreMode::Three);
    }
}

} // namespace nox

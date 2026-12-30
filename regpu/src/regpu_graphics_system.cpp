// rexgpu-regpu for Pro Evolution Soccer 2009: ReGPU (zer0ducksgiven/ReGPU, main f45bc15 + port-kit patch) behind
// ReXGlue's GPU plugin interface. Based on Glue2GPU's plugin (MIT, zer0ducksgiven/Glue2GPU,
// plugin/src/regpu_graphics_system.cpp) with Forza Horizon's hooks (shader rewrites, ambient occlusion, graphics
// screen) left out: the game runs on ReGPU's console-accurate defaults. [mk9...] markers: the history of this glue
// (the first port it was written for); [pes2009]: what changed for PES 2009 (cvar and export names pes2009_*,
// the frame limit, no shader finder / button atlases yet).
#include "regpu_graphics_system.h"
#include "overlay.h"
#include "stack_dump.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>  // CommandLineToArgvW

#include <rex/cvar.h>
#include <rex/kernel/xboxkrnl/video.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/system/mmio_handler.h>
#include <rex/system/thread_state.h>
#include <rex/system/xmemory.h>
#include <rex/system/xthread.h>
#include <rex/system/xvideo.h>
#include <rex/ui/window.h>

#include <regpu/driver.h>
#include <regpu/regpu.h>

// [utf8] ReXGlue's cvars hold UTF-8; a std::string turned into a path is read in the ANSI code page, so a folder
// such as "D:\Yeni klasör" became "D:\Yeni klasÃ¶r" (a player, 28 Nov: shader cache in a second folder).
static std::filesystem::path PathFromUtf8(const std::string& s)
{
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n > 0 ? n : 0), L'\0');
    if (n > 0)
        MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return std::filesystem::path(w);
}

#ifdef PORT_PGO_GENERATE // [pgo] clang's profile runtime (CMake PORT_PGO=generate)
extern "C" int __llvm_profile_write_file(void);
extern "C" void __llvm_profile_reset_counters(void);
#endif

// Settings ReXGlue's own GPU plugin (rexgpu-xenos) defines; with this plugin loaded instead they
// would be unknown. The launcher passes all three.
REXCVAR_DEFINE_BOOL(vsync, true, "Display", "Wait for the display's refresh (ReGPU)");
REXCVAR_DEFINE_INT32(anisotropic_override, -1, "Display",
                     "Texture filtering: -1 the game's, 0 off, 1-5 1x-16x anisotropic (ReGPU)");
REXCVAR_DEFINE_INT32(resolution_scale, 1, "Display",
                     "Drawing size: 1 1280x720, 2 2560x1440, 3 3840x2160 (ReGPU)");

extern const char kPes2009PipelineSeed[];  // regpu\seed\pipelines.manifest, compiled in (CMakeLists.txt)
// PES 2009's shaders from the player's game files, compiled on the first start, and the screen shown meanwhile
// (pes2009_static_shaders.cpp: a stub for now, kPes2009ShaderFinder false; pes2009_boot_screen.cpp).
extern const bool kPes2009ShaderFinder;
std::vector<regpu::ScannedShader> Pes2009StaticShaders();
bool Pes2009StaticShadersSaved();
bool Pes2009BootScreen(const wchar_t* title, uint32_t done, uint32_t total, std::vector<uint8_t>& rgba);
void Pes2009BootScreenEnd();
bool Pes2009BootScreenSized(const wchar_t* title, uint32_t done, uint32_t total, uint32_t width, uint32_t height,
                            std::vector<uint8_t>& rgba);

// [pes2009] This process's exe path, with a buffer that grows past MAX_PATH (long install folders).
std::wstring Pes2009ExePath()
{
    std::wstring buf(512, L'\0');
    for (;;)
    {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), DWORD(buf.size()));
        if (n == 0)
            return std::wstring();
        if (n < buf.size())
        {
            buf.resize(n);
            return buf;
        }
        if (buf.size() >= 32768)
            return std::wstring();
        buf.resize(buf.size() * 2);
    }
}

// [mk9bootart] The player's game folder (pes2009_game_path, else <exe folder>\Game): the first-start screen and the
// pre-game window take their picture and music from [pes2009] pes09title.wmv at its root (pes2009_boot_screen.cpp).
// Empty when it is not a folder (a disc image). [pes2009] PES2009_GAME_DIR first (pes2009.exe sets it to the
// game_data_root of this run, offline_setup.cpp FinalizePaths) when it names a folder.
std::wstring Pes2009GameFolder()
{
    {
        wchar_t buf[4096] = {};
        const DWORD n = GetEnvironmentVariableW(L"PES2009_GAME_DIR", buf, DWORD(std::size(buf)));
        std::error_code ec;
        if (n && n < std::size(buf) && std::filesystem::is_directory(std::filesystem::path(buf), ec))
            return std::filesystem::path(buf).wstring();
    }
    std::string v = rex::cvar::GetFlagByName("pes2009_game_path");
    if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front())
        v = v.substr(1, v.size() - 2);
    std::error_code ec;
    std::filesystem::path p = std::filesystem::u8path(v);
    if (v.empty() || !std::filesystem::is_directory(p, ec))
    {
        p = std::filesystem::path(Pes2009ExePath()).parent_path() / L"Game";
    }
    return std::filesystem::is_directory(p, ec) ? p.wstring() : std::wstring();
}

// [mk9bootart] pes2009_game_path when it is a disc image (.iso): the boot screen copies its title movie out of it.
std::wstring Pes2009GameImage()
{
    std::string v = rex::cvar::GetFlagByName("pes2009_game_path");
    if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front())
        v = v.substr(1, v.size() - 2);
    std::error_code ec;
    const std::filesystem::path p = std::filesystem::u8path(v);
    return !v.empty() && std::filesystem::is_regular_file(p, ec) ? p.wstring() : std::wstring();
}

namespace glue2gpu
{
namespace
{
constexpr uint32_t kRegisterBase = 0x7FC80000;

rex::memory::Memory* g_memory = nullptr;
rex::runtime::FunctionDispatcher* g_dispatcher = nullptr;
rex::system::KernelState* g_kernel = nullptr;

// ReGPU's threads (vblank interrupt, command processor) are guest threads.
std::mutex g_threadsMutex;
std::vector<rex::system::object_ref<rex::system::XHostThread>> g_threads;

std::atomic<bool> g_running{ false };
std::atomic<uint64_t> g_swapCount{ 0 };

// "--name=value" from the command line ("" when absent): these settings are registered after
// ReXGlue parsed it.
std::string StartingFlag(const char* name)
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::string value;
    const std::wstring prefix = L"--" + std::wstring(name, name + strlen(name)) + L"=";
    for (int i = 1; argv && i < argc; i++)
        if (std::wstring_view(argv[i]).rfind(prefix, 0) == 0)
            for (const wchar_t* p = argv[i] + prefix.size(); *p; p++)
                value += char(*p);
    LocalFree(argv);
    return value;
}

uint32_t Alloc(bool physical, uint32_t size, uint32_t align)
{
    if (!physical)
        return g_memory->SystemHeapAlloc(size, align);
    // The 0xA0000000 view (64 KB pages), where ReGPU expects physical memory.
    constexpr uint32_t kPage = 64 * 1024;
    auto* heap = g_memory->LookupHeapByType(true, kPage);
    const uint32_t base = heap->heap_base();
    uint32_t address = 0;
    if (!heap->AllocRange(base, base + heap->heap_size() - 1, (size + kPage - 1) & ~(kPage - 1),
                          std::max(align, kPage),
                          rex::memory::kMemoryAllocationReserve | rex::memory::kMemoryAllocationCommit,
                          rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite,
                          /*top_down=*/true, &address))
    {
        REXLOG_ERROR("regpu: physical alloc of {:#x} bytes (align {:#x}) failed", size, align);
        return 0;
    }
    REXLOG_INFO("regpu: physical alloc {:#x} bytes at {:08X}", size, address);
    return address;
}

void CreateThread(const char* name, void (*body)(PPCContext&))
{
    auto* thread = new rex::system::XHostThread(g_kernel, 128 * 1024, 0, [body]() {
        body(*rex::system::XThread::GetCurrentThread()->thread_state()->context());
        return 0;
    });
    thread->set_name(name);
    thread->Create();
    std::lock_guard lock(g_threadsMutex);
    g_threads.emplace_back(thread);
}

uint32_t CurrentPcr()
{
    return rex::system::XThread::GetCurrentThread()->pcr_ptr();
}

// ReGPU sets r3/r4 (source, user data); ExecuteInterrupt takes the dispatcher's lock itself.
void GuestCall(PPCContext& ctx, uint32_t address)
{
    auto* thread = rex::system::XThread::GetCurrentThread();
    uint64_t args[] = { ctx.r3.u64, ctx.r4.u64 };
    g_dispatcher->ExecuteInterrupt(thread->thread_state(), address, args, 2);
}

// GLUE2GPU_WRITEBACK: which resolves are also written to guest memory, for titles that read them
// on the CPU. "some" (default): an image the first time it is resolved and again after 60 frames
// without it; "all" (deferred), "now", "none".
regpu::Writeback ResolveWriteback(const regpu::ResolveCopy& copy)
{
    static const std::string mode = std::getenv("GLUE2GPU_WRITEBACK") ? std::getenv("GLUE2GPU_WRITEBACK") : "some";
    regpu::Writeback w;
    if (mode == "none")
        return w;
    // [pes2009] The images the game makes its player textures from, every time: while a match loads it draws each player's kit and skin
    // (128x128), shirt name and number (256x64, 64x64) until the textures are in, then waits for the GPU, reads the result from memory and
    // makes the match's texture from it. Written only the first time ("some") it read an empty image: black players (seen since 29 Nov).
    // The write must land before the fence the game waits for: REGPU_WORKER_TRUE_FENCES (SetupGuestGpu below), or the referee and the shirt
    // backs stay black. PES2009_NO_PLAYER_WRITEBACK=1: as before (A/B).
    static const bool playerImages = std::getenv("PES2009_NO_PLAYER_WRITEBACK") == nullptr;
    if (playerImages && mode == "some" && !copy.depth && copy.format == 6 &&
        ((copy.width == 128 && copy.height == 128) || (copy.height == 64 && (copy.width == 64 || copy.width == 256))))
    {
        w.mode = regpu::Writeback::Mode::Deferred;
        return w;
    }
    if (mode == "some")
    {
        static std::mutex mutex;
        static std::unordered_map<uint64_t, uint64_t> lastSeen;  // image -> swap of its last resolve
        const uint64_t key = uint64_t(copy.base) << 32 ^ uint64_t(copy.width) << 18 ^ uint64_t(copy.height) << 6 ^
                             copy.format ^ (copy.depth ? 1ull << 63 : 0);
        const uint64_t now = g_swapCount.load(std::memory_order_relaxed);
        std::lock_guard lock(mutex);
        auto [it, fresh] = lastSeen.try_emplace(key, now);
        const bool stale = !fresh && now - it->second > 60;
        it->second = now;
        if (!fresh && !stale)
            return w;
    }
    w.mode = mode == "now" ? regpu::Writeback::Mode::Now : regpu::Writeback::Mode::Deferred;
    return w;
}

void InterruptLockAcquire(int) {}
void InterruptLockRelease() {}

// The title paces itself by VdQueryVideoMode's refresh rate ([pes2009] video_mode_refresh_rate = the Frame rate
// row, offline_setup.cpp ApplyFrameRate); ReGPU's vblank follows it.
void RefreshRateLoop()
{
    while (g_running)
    {
        rex::system::X_VIDEO_MODE mode;
        rex::kernel::xboxkrnl::VdQueryVideoMode(&mode);
        regpu::driver::SetRefreshRate(std::max(1.0, double(float(mode.refresh_rate))));
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
}

void SetSwitchDefault(const char* name, bool env_too)
{
    if (std::getenv(name))
        return;
    if (env_too)
        _putenv_s(name, "1");
    regpu::driver::SetSwitch(name, true);
}

// [mk9] F1 > SETTINGS > Upscaling (pes2009.exe's cvar pes2009_upscaler), read every frame: ReGPU switches the upscaler and
// its quality without a restart. DLSS / FSR 3 come from regpu-upscalers.dll; without it, or on a GPU without DLSS,
// ReGPU falls back to FSR 1. GLUE2GPU_UPSCALER (a test switch) wins.
void ApplyUpscalerSetting()
{
    if (std::getenv("GLUE2GPU_UPSCALER"))
        return;
    static std::string last = "\x01";
    const auto unquoted = [](std::string v) {
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
            v = v.substr(1, v.size() - 2);
        return v;
    };
    std::string value = unquoted(rex::cvar::GetFlagByName("pes2009_upscaler"));
    // "DLSS5 NR + FG" (pes2009_neural): neural rendering by regpu-nr.dll; it needs ReGPU's temporal path, so with
    // Upscaling off it runs DLAA (native resolution) underneath.
    // "on" = fast model, "full" = full model: regpu-nr.dll reads REGPU_NR_PRESET (2 fast, 1 full) every frame and
    // recreates its feature when it changes.
    const std::string nr_value = unquoted(rex::cvar::GetFlagByName("pes2009_neural"));
    const bool neural = nr_value == "on" || nr_value == "full";
    SetEnvironmentVariableA("REGPU_NR_PRESET", nr_value == "full" ? "1" : "2");
    // "Frame generation" (pes2009_framegen): off / fsr (AMD, ReGPU fsr3_fg.cpp; "on" from the first build) / dlss (NVIDIA,
    // dlssg.cpp); it needs the temporal path too.
    const std::string fg_value = unquoted(rex::cvar::GetFlagByName("pes2009_framegen"));
    const uint32_t framegen = fg_value == "dlss" ? 2u : (fg_value == "fsr" || fg_value == "on") ? 1u : 0u;
    if ((neural || framegen) && (value.empty() || value == "off"))
        value = "dlaa";
    const std::string key = value + (neural ? "+nr" + nr_value : "") + "+fg" + std::to_string(framegen) +
                            "+ms" + std::to_string(regpu::GetConfig().msaa);  // [livemsaa] (upscaling waits for MSAA off)
    if (key == last)
        return;
    last = key;
    regpu::GetConfig().neural = neural ? 1u : 0u;
    regpu::GetConfig().frameGeneration = framegen;
    using Up = regpu::Config::Upscaler;
    struct Mode { const char* name; Up upscaler; uint32_t quality; };
    static const Mode modes[] = { { "dlaa", Up::Dlss, 0 }, { "dlss_quality", Up::Dlss, 1 }, { "dlss_balanced", Up::Dlss, 2 },
        { "dlss_performance", Up::Dlss, 3 }, { "fsr_native", Up::Fsr3, 0 }, { "fsr_quality", Up::Fsr3, 1 },
        { "fsr_balanced", Up::Fsr3, 2 }, { "fsr_performance", Up::Fsr3, 3 } };
    regpu::Config& config = regpu::GetConfig();
    config.upscaler = Up::Off;
    config.quality = 1;
    for (const Mode& m : modes)
        if (value == m.name)
        {
            config.upscaler = m.upscaler;
            config.quality = m.quality;
        }
    // ReGPU's temporal path (motion vectors in a second, single-sample target) does not mix with MSAA: the setting
    // turns MSAA off, which applies after a restart; until then no upscaling.
    if (config.upscaler != Up::Off && config.msaa > 1)
    {
        config.upscaler = Up::Off;
        REXLOG_INFO("glue2gpu: upscaling {} waits for anti-aliasing to turn off (MSAA {}x is on)", value, config.msaa);
        return;
    }
    REXLOG_INFO("glue2gpu: upscaling {}{}{}", config.upscaler == Up::Off ? "off" : value, neural ? ", neural rendering on" : "",
                framegen == 2 ? ", DLSS frame generation" : framegen == 1 ? ", FSR frame generation" : "");
}
// [liveaniso] F1 > SETTINGS > Texture filtering, read every frame like the upscaler:
// ReGPU writes the new samplers into the next bank and the draws switch to it (renderer.cpp SamplerTable()).
void ApplyTextureFiltering()
{
    static std::string last = "\x01";
    const std::string aniso = rex::cvar::GetFlagByName("anisotropic_override");
    if (aniso == last)
        return;
    const bool first = last == "\x01";
    last = aniso;
    const int level = aniso.empty() ? -1 : std::atoi(aniso.c_str());
    regpu::SetAnisotropy(level <= 0 ? level : 1 << (level - 1));
    if (!first)
        REXLOG_INFO("glue2gpu: texture filtering {} (live)", aniso);
}
// [livemsaa] [liveres] F1 > SETTINGS > Anti-aliasing and Resolution while the game runs:
// regpu::SetMsaa / SetOutputSize, which the renderer takes at the start of its next frame (the GPU idle).
void ApplyLiveRender()
{
    const auto unquoted = [](std::string v) {
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
            v = v.substr(1, v.size() - 2);
        return v;
    };
    static std::string lastMsaa = "\x01", lastRender = "\x01";
    const std::string msaa = unquoted(rex::cvar::GetFlagByName("pes2009_msaa"));
    if (msaa != lastMsaa)
    {
        const bool first = lastMsaa == "\x01";
        lastMsaa = msaa;
        const int n = std::atoi(msaa.c_str());
        if (!first)
        {
            regpu::SetMsaa(n == 2 || n == 4 || n == 8 ? uint32_t(n) : 1u);
            REXLOG_INFO("glue2gpu: anti-aliasing {} (live)", msaa);
        }
    }
    const std::string render = unquoted(rex::cvar::GetFlagByName("pes2009_render"));
    if (render != lastRender)
    {
        const bool first = lastRender == "\x01";
        lastRender = render;
        uint32_t w = 0, h = 0;
        if (render == "720p") { w = 1280; h = 720; }
        else if (render == "1080p") { w = 1920; h = 1080; }
        else if (render == "1440p") { w = 2560; h = 1440; }
        else if (render == "4k") { w = 3840; h = 2160; }
        if (!first && w)
        {
            regpu::SetOutputSize(w, h);
            REXLOG_INFO("glue2gpu: resolution {} ({}x{}, live)", render, w, h);
        }
    }
}
// [pes2009] F1 > SETTINGS > Frame rate (cvar pes2009_fps_limit: 30, 60, 120, 144, 165, 180 or 240; anything else 60),
// live: regpu::SetFrameLimit when the value (or vsync) changes, a string compare every frame otherwise. vsync is
// passed on as it is set (the game sets it true): the cap never turns vsync off or on, so with vsync a cap above the
// screen's refresh shows the screen's rate. The guest's vblank rate follows the same row (RefreshRateLoop).
uint32_t FrameLimitValue(const std::string& v)
{
    const int n = std::atoi(v.c_str());
    for (const int ok : { 30, 60, 120, 144, 165, 180, 240 })
        if (n == ok)
            return uint32_t(n);
    return 60;
}
void ApplyFrameLimit()
{
    const auto unquoted = [](std::string v) {
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
            v = v.substr(1, v.size() - 2);
        return v;
    };
    static std::string last = "\x01";
    const std::string key = unquoted(rex::cvar::GetFlagByName("pes2009_fps_limit")) + "|" + rex::cvar::GetFlagByName("vsync");
    if (key == last)
        return;
    const bool first = last == "\x01";
    last = key;
    const uint32_t fps = FrameLimitValue(unquoted(rex::cvar::GetFlagByName("pes2009_fps_limit")));
    const bool vsync = rex::cvar::GetFlagByName("vsync") != "false";
    // (the first present: nothing to do when Config already holds these values from SetupGuestGpu)
    if (first && fps == regpu::GetConfig().maxFps && vsync == regpu::GetConfig().vsync)
        return;
    regpu::SetFrameLimit(fps, vsync);
    if (!first)
        REXLOG_INFO("glue2gpu: frame limit {} fps, vsync {} (live)", fps, vsync);
}
void PresentOverlayPes2009(void* queue, void* back_buffer)
{
    ApplyUpscalerSetting();
    ApplyTextureFiltering();
    ApplyLiveRender();
    ApplyFrameLimit();
    OverlayPresent(queue, back_buffer);
}

// [pes2009] The compiled-in seed without its header comment lines ("# ..."): null when nothing is left.
const char* PipelineSeedText()
{
    const char* p = kPes2009PipelineSeed;
    while (*p == '#' || *p == '\r' || *p == '\n')
    {
        if (*p == '#')
            while (*p && *p != '\n')
                p++;
        else
            p++;
    }
    return *p ? p : nullptr;
}
}  // namespace

ReGpuGraphicsSystem::~ReGpuGraphicsSystem() { Shutdown(); }

X_STATUS ReGpuGraphicsSystem::SetupPresentation(rex::ui::WindowedAppContext*)
{
    // ReGPU creates its device in regpu::Start(), which needs Host filled (SetupGuestGpu).
    presentation_ = true;
    return X_STATUS_SUCCESS;
}

void ReGpuGraphicsSystem::FillHost()
{
    regpu::Host& host = regpu::GetHost();
    host.base = g_memory->virtual_membase();
    host.physicalSection = nullptr;
    host.alloc = Alloc;
    host.createThread = CreateThread;
    host.currentPcr = CurrentPcr;
    host.guestCall = GuestCall;
    host.interruptLockAcquire = InterruptLockAcquire;
    host.interruptLockRelease = InterruptLockRelease;
    host.logThreadStacks = LogThreadStacks;
    host.resolveWriteback = ResolveWriteback;
    // [nrlate] DLSS 5 NR after the game's colour grading (close-ups, replays, cutscenes: the two versions of its last
    // full-screen step, before the depth of field). Pitch views have no grading of their own: NR stays on the scene there.
    host.neuralAfterDraw = [](uint64_t, uint64_t ps) { return ps == 0xDC4D458EF844BCABull || ps == 0xC3997F768077E84Cull; };
    // DLAA: NVIDIA's default model smears the grass sideways while the camera moves (grass detail 4.6 against 5.7 with M,
    // 23 Dec); FIFA 08 found dark lines with it too. The environment still wins, for tests.
    if (!std::getenv("REGPU_DLAA_PRESET")) _putenv_s("REGPU_DLAA_PRESET", "M");
    // [seed] 419 pipelines of our test runs are in the plugin (regpu/seed): a new player builds them once behind the
    // progress screen instead of waiting in the first match (GRAPHICS.md 54).
    if (!std::getenv("REGPU_SEED_BLOCKING")) _putenv_s("REGPU_SEED_BLOCKING", "1");
    host.onSwap = [](uint64_t frame) { g_swapCount.store(frame, std::memory_order_relaxed); };
    host.presentOverlay = PresentOverlayPes2009; // ReXGlue's ImGui dialogs (overlay.cpp), after the live settings
    // Pipelines seen on other PCs: built as soon as their shaders exist (REGPU_NO_SEED_PIPELINES=1: off).
    // [pes2009] the shipped seed is empty (a header comment only) until players' manifests are merged in.
    if (PipelineSeedText())
        host.pipelineSeed = [] { return PipelineSeedText(); };
    // Every shader of the game compiled on the first start, behind a progress screen
    // (REGPU_NO_STATIC_SHADERS=1: as before, compiled as the game makes them).
    // [pes2009] Only once PES 2009 has a shader finder (pes2009_static_shaders.cpp): until then Host::staticShaders
    // stays unset, so no first-start search or compile screen; ReGPU's memory scan finds the shaders in play.
    if (kPes2009ShaderFinder)
    {
        host.staticShaders = Pes2009StaticShaders;
        host.staticShadersSaved = Pes2009StaticShadersSaved;
    }
    host.bootScreen = Pes2009BootScreen;
    host.bootScreenEnd = Pes2009BootScreenEnd;
    host.bootScreenSized = Pes2009BootScreenSized; // [mk9bootsharp] sharp at the output's size
}

X_STATUS ReGpuGraphicsSystem::SetupGuestGpu(rex::runtime::FunctionDispatcher* dispatcher,
                                            rex::system::KernelState* kernel_state)
{
    g_dispatcher = dispatcher;
    g_memory = dispatcher->memory();
    g_kernel = kernel_state;
    FillHost();

    for (const char* name : { "vsync", "anisotropic_override", "resolution_scale" })
        if (const std::string v = StartingFlag(name); !v.empty())
            rex::cvar::SetFlagByName(name, v);

    regpu::Config& config = regpu::GetConfig();
    // [pes2009] The frame cap is the Frame rate row (pes2009_fps_limit, default 60; ApplyFrameLimit keeps it live);
    // vsync as set (the game sets it true). [mk9] had a fixed 60 with vsync and no cap without.
    config.vsync = rex::cvar::GetFlagByName("vsync") != "false";
    {
        std::string v = rex::cvar::GetFlagByName("pes2009_fps_limit");
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
            v = v.substr(1, v.size() - 2);
        config.maxFps = FrameLimitValue(v);
    }
    const int scale = std::clamp(std::atoi(rex::cvar::GetFlagByName("resolution_scale").c_str()), 1, 3);
    config.width = 1280 * uint32_t(scale);
    config.height = 720 * uint32_t(scale);
    if (const char* res = std::getenv("GLUE2GPU_RES"))
        std::sscanf(res, "%ux%u", &config.width, &config.height);
    if (const char* up = std::getenv("GLUE2GPU_UPSCALER"))
    {
        const std::string u = up;
        config.upscaler = u == "fsr1" ? regpu::Config::Upscaler::Fsr1 : regpu::Config::Upscaler::Off;
    }
    config.windowTitle = L"PES 2009 (ReGPU)";
    // Present in ReXGlue's window (input, focus, fullscreen stay ReXGlue's).
    if (!std::getenv("GLUE2GPU_OWN_WINDOW"))
        if (auto* runtime = rex::Runtime::instance(); runtime && runtime->display_window())
            config.hostWindow = runtime->display_window()->GetNativeWindowHandle();
    if (cacheRoot_.empty())
        if (const std::string root = rex::cvar::GetFlagByName("cache_root"); !root.empty())
            cacheRoot_ = PathFromUtf8(root);
    // Not beside pes2009.exe: testers replace bin\ with every update. The launcher's userdata\cache.
    if (cacheRoot_.empty())
        if (const std::string user = rex::cvar::GetFlagByName("user_data_root"); !user.empty())
            cacheRoot_ = PathFromUtf8(user) / "cache";
    if (!cacheRoot_.empty())
        config.userDir = cacheRoot_ / "regpu";
    {
        const std::string aniso = rex::cvar::GetFlagByName("anisotropic_override");
        const int level = aniso.empty() ? -1 : std::atoi(aniso.c_str());
        regpu::SetAnisotropy(level <= 0 ? level : 1 << (level - 1));
    }
    {
        // Anti-aliasing (pes2009.exe's setting pes2009_msaa: 1 off, 2, 4, 8): ReGPU draws the game's render targets
        // multisampled and resolves them; it drops to the most the graphics card supports.
        const int samples = std::atoi(rex::cvar::GetFlagByName("pes2009_msaa").c_str());
        config.msaa = (samples == 2 || samples == 4 || samples == 8) ? uint32_t(samples) : 1u;
    }

    g_memory->AddVirtualMappedRange(kRegisterBase, 0xFFFF0000, 0x0000FFFF, this,
                                    reinterpret_cast<rex::runtime::MMIOReadCallback>(ReadRegisterThunk),
                                    reinterpret_cast<rex::runtime::MMIOWriteCallback>(WriteRegisterThunk));

    // ReGPU switches Glue2GPU turns on for ReXGlue ports (each can be set to 0 in the environment).
    // Console behaviour: resolves into the image's own base, gamma-encoded fetches and resolves of
    // k_8_8_8_8_GAMMA, vertex fetches not bounded by the fetch constant's size, filtering from the
    // fetch constant, fences written when the command processor reaches them.
    SetSwitchDefault("REGPU_RESOLVE_IMAGE_BASE", true);
    SetSwitchDefault("REGPU_TEXTURE_GAMMA", true);
    SetSwitchDefault("REGPU_RESOLVE_GAMMA", false);
    SetSwitchDefault("REGPU_NO_FETCH_BOUNDS", false);
    SetSwitchDefault("REGPU_ANISO_FROM_FETCH", false);
    SetSwitchDefault("REGPU_EARLY_FENCES", true);
    // [pes2009] A fence behind a small resolve lands after that resolve is in memory (the player textures, ResolveWriteback above). Fences
    // without one still land at once.
    SetSwitchDefault("REGPU_WORKER_TRUE_FENCES", true);
    // Performance: draws translated on a thread of their own; one sample per 2D fetch.
    if (!std::getenv("GLUE2GPU_NO_DRAW_THREAD") && !std::getenv("REGPU_DRAW_THREAD"))
        _putenv_s("REGPU_DRAW_THREAD", "1");
    if (!std::getenv("GLUE2GPU_NO_LEAN_FETCH") && !std::getenv("REGPU_LEAN_FETCH"))
        _putenv_s("REGPU_LEAN_FETCH", "1");
    // Shaders and pipelines build in the background; a draw whose pipeline isn't ready yet is
    // skipped until the game has settled, then waited for (no lost one-time draws).
    SetSwitchDefault("REGPU_ASYNC_SHADERS", false);
    SetSwitchDefault("REGPU_ASYNC_PIPELINES", false);
    if (!std::getenv("GLUE2GPU_SETTLED_SKIP"))
        SetSwitchDefault("REGPU_NO_SETTLED_SKIP", false);
    SetSwitchDefault("REGPU_NO_TILE_MERGE", false);
    // [pes2009] PES 2009 draws 1280x720 as two 640-wide column tiles; only the left tile's resolve clears, and on the
    // console that clear covers both columns (shared EDRAM). Without this the right half kept old depth/stencil and the
    // main menu box was cut at x = 50%.
    SetSwitchDefault("REGPU_CLEAR_EXTEND_COLUMNS", true);
    // [pes2009] The pitch pre-render is darkened by a shadow mask kept in the alpha of an 8888 target that shares EDRAM
    // with a depth/stencil rect clear (word 00FFFEFF = alpha 0, "lit"); the mask is then copied as k_8. ReGPU filled
    // the aliased colour with alpha 1 and copied k_8 from red, so the whole pitch came out black on ReGPU.
    SetSwitchDefault("REGPU_ALIASED_DEPTH_FILL_EXACT", true);
    SetSwitchDefault("REGPU_K8_RESOLVE_ALPHA", true);

    REXLOG_INFO("glue2gpu: ReGPU {}x{}, vsync {}, cache {}", config.width, config.height, config.vsync,
                reinterpret_cast<const char*>(config.userDir.u8string().c_str())); // [utf8] run.log is UTF-8
#ifdef PORT_PGO_GENERATE
    // [pgo] Profile-guided build, first stage: counters reset PORT_PGO_START s in (past boot and menus) and
    // written PORT_PGO_SECONDS later, since a profiled run usually ends with the game closed by force.
    std::thread([] {
        const auto secs = [](const char* name, int fallback) {
            const char* v = std::getenv(name);
            return std::chrono::seconds(v ? std::atoi(v) : fallback);
        };
        std::this_thread::sleep_for(secs("PORT_PGO_START", 70));
        __llvm_profile_reset_counters();
        REXLOG_INFO("pgo: counting from now");
        std::this_thread::sleep_for(secs("PORT_PGO_SECONDS", 60));
        REXLOG_INFO("pgo: profile written ({})", __llvm_profile_write_file());
    }).detach();
#endif
    regpu::Start();
    started_ = true;
    g_running = true;
    std::thread(RefreshRateLoop).detach();
    return X_STATUS_SUCCESS;
}

uint32_t ReGpuGraphicsSystem::ReadRegisterThunk(void*, ReGpuGraphicsSystem*, uint32_t addr)
{
    return regpu::driver::ReadRegister((addr & 0xFFFF) >> 2);
}

void ReGpuGraphicsSystem::WriteRegisterThunk(void*, ReGpuGraphicsSystem*, uint32_t addr, uint32_t value)
{
    regpu::driver::WriteRegister((addr & 0xFFFF) >> 2, value);
}

void ReGpuGraphicsSystem::SetInterruptCallback(uint32_t callback, uint32_t user_data)
{
    regpu::driver::SetInterruptCallback(callback, user_data);
}

void ReGpuGraphicsSystem::InitializeRingBuffer(uint32_t ptr, uint32_t size_log2)
{
    regpu::driver::InitializeRingBuffer(ptr, size_log2);
}

void ReGpuGraphicsSystem::EnableReadPointerWriteBack(uint32_t ptr, uint32_t block_size_log2)
{
    regpu::driver::EnableReadPointerWriteBack(ptr, block_size_log2);
}

void ReGpuGraphicsSystem::InitializeShaderStorage(const std::filesystem::path& cache_root, uint32_t, bool)
{
    cacheRoot_ = cache_root;
}

void ReGpuGraphicsSystem::Shutdown()
{
    if (!started_)
        return;
    started_ = false;
    g_running = false;
    regpu::SaveCaches();
}
}  // namespace glue2gpu

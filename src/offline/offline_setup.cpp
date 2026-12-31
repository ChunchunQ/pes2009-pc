// PES 2009 PC port, public (offline) build: see offline_setup.h.
#include "offline_setup.h"

#include <cstdlib>
#include <fstream>
#include <string>
#include <system_error>
#include <thread>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/system/gpu_plugin.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "../update/nobk_update.h"
#endif

// The public half of the update signing key (update_public_key.txt, CMakeLists.txt); "" = no updates.
#ifndef NOBK_UPDATE_KEY
#define NOBK_UPDATE_KEY ""
#endif

// The settings the ReGPU glue (regpu/src/regpu_graphics_system.cpp) reads by name. Change them in pes2009.toml.
REXCVAR_DEFINE_STRING(pes2009_render, "auto", "PES 2009", "Render resolution: auto (from the screen), 720p, 1080p, 1440p or 4k");
REXCVAR_DEFINE_INT32(pes2009_msaa, 1, "PES 2009", "Anti-aliasing (MSAA) samples per pixel: 1 (off), 2, 4 or 8");
REXCVAR_DEFINE_STRING(pes2009_upscaler, "off", "PES 2009",
                      "Upscaling: off, dlaa, dlss_quality, dlss_balanced, dlss_performance (NVIDIA), fsr_native, fsr_quality, fsr_balanced, fsr_performance (AMD)");
REXCVAR_DEFINE_STRING(pes2009_neural, "off", "PES 2009",
                      "DLSS 5 neural rendering: off, on (fast model) or full (nvngx_dlssnr.dll beside the exe, NVIDIA RTX)");
REXCVAR_DEFINE_STRING(pes2009_framegen, "off", "PES 2009", "Read by the renderer; frame generation is not supported in this game");
REXCVAR_DEFINE_INT32(pes2009_fps_limit, 60, "PES 2009", "Read by the renderer. Always 60: the speed of a match follows the frame rate");
REXCVAR_DEFINE_STRING(pes2009_language, "auto", "PES 2009", "Language of the game: auto, en, fr, de, es, it or pt (what your disc has)");
REXCVAR_DEFINE_STRING(pes2009_game_path, "", "PES 2009", "The game files: a folder with default.xex (empty: <exe folder>\\Game)");

namespace pes2009 {
namespace {
std::filesystem::path g_root;

#if defined(_WIN32)
// Asks once when a newer build is published, downloads it (signed, nobk_update.cpp) and puts it in place for the next start.
void UpdateThread() {
  using nobk::update::Phase;
  auto wait = [](Phase a, Phase b) {
    for (;;) {
      const Phase p = nobk::update::Get().phase;
      if (p != a && p != b) return p;
      Sleep(500);
    }
  };
  if (wait(Phase::Checking, Phase::Off) != Phase::Available) return;
  const auto s = nobk::update::Get();
  const std::wstring latest(s.latest.begin(), s.latest.end());
  if (MessageBoxW(nullptr, (L"A newer version of PES 2009 for PC is out (" + latest + L").\n\nDownload it now? You can go on playing; it is used from the next start.").c_str(),
                  L"PES 2009", MB_YESNO | MB_ICONINFORMATION | MB_SETFOREGROUND) != IDYES)
    return;
  nobk::update::Download();
  Sleep(1000);
  if (wait(Phase::Available, Phase::Downloading) == Phase::Ready && nobk::update::Apply())
    MessageBoxW(nullptr, L"The new version is in place. Close the game and start it again to use it.", L"PES 2009", MB_OK | MB_ICONINFORMATION);
  else
    MessageBoxW(nullptr, L"The update did not work this time. The game stays as it is and asks again at the next start.", L"PES 2009", MB_OK | MB_ICONWARNING);
}
#endif

std::string Utf8(const std::filesystem::path& p) {
  const auto u8 = p.u8string();
  return std::string(u8.begin(), u8.end());
}

bool HasGame(const std::filesystem::path& p) {
  std::error_code ec;
  return !p.empty() && std::filesystem::is_regular_file(p / "default.xex", ec);
}

// The keyboard plays player 1. A key set in pes2009.toml (keybind_<id>) wins.
constexpr struct { const char* id; const char* key; } kKeys[] = {
    {"lstick_up", "W"},      {"lstick_down", "S"},    {"lstick_left", "A"},     {"lstick_right", "D"},
    {"a", "J"},              {"b", "K"},              {"x", "U"},               {"y", "I"},
    {"right_shoulder", "Shift"}, {"right_trigger", "Space"}, {"left_shoulder", "Q"}, {"left_trigger", "E"},
    {"dpad_up", "Up"},       {"dpad_down", "Down"},   {"dpad_left", "Left"},    {"dpad_right", "Right"},
    {"lstick_press", "F"},   {"rstick_press", "H"},   {"start", "Return"},      {"back", "Backspace"},
};

// Is `key` set at the start of a line of pes2009.toml?
bool InToml(const std::string& key) {
  std::ifstream in(g_root / "pes2009.toml");
  for (std::string line; std::getline(in, line);)
    if (line.compare(0, key.size(), key) == 0 && line.find_first_not_of(" \t", key.size()) == line.find('=')) return true;
  return false;
}

std::string RenderChoice() {
  const std::string r = REXCVAR_GET(pes2009_render);
  if (r == "720p" || r == "1080p" || r == "1440p" || r == "4k") return r;
#if defined(_WIN32)
  const int h = GetSystemMetrics(SM_CYSCREEN);
  return h <= 900 ? "720p" : h <= 1200 ? "1080p" : h <= 1600 ? "1440p" : "4k";
#else
  return "1080p";
#endif
}

// What the game's XGetLanguage gets. auto: English when the disc has it (rv0c_e.img), else Spanish.
const char* LanguageId(const std::filesystem::path& game) {
  const std::string l = REXCVAR_GET(pes2009_language);
  if (l == "en") return "1";
  if (l == "de") return "3";
  if (l == "fr") return "4";
  if (l == "es") return "5";
  if (l == "it") return "6";
  if (l == "pt") return "9";
  std::error_code ec;
  return std::filesystem::exists(game / "rv0c_e.img", ec) || !std::filesystem::exists(game / "rv0c_s.img", ec) ? "1" : "5";
}
std::filesystem::path g_game;
}  // namespace

void ConfigurePaths(rex::PathConfig& paths) {
#if defined(_WIN32)
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);   // the screen's real size
#endif
  g_root = rex::filesystem::GetExecutableFolder();
  if (paths.game_data_root.empty()) {   // --game_data_root on the command line wins
    std::filesystem::path game = std::filesystem::u8path(std::string(REXCVAR_GET(pes2009_game_path)));
    if (!HasGame(game)) game = g_root / "Game";
    paths.game_data_root = game;
  }
  g_game = paths.game_data_root;
  if (rex::cvar::Query<std::string>("user_data_root").empty()) paths.user_data_root = g_root / "userdata";
  if (rex::cvar::Query<std::string>("cache_root").empty()) paths.cache_root = paths.user_data_root / "cache";
  // ReGPU reads its cache folder from these cvars
  rex::cvar::SetFlagByName("user_data_root", Utf8(paths.user_data_root));
  rex::cvar::SetFlagByName("cache_root", Utf8(paths.cache_root));
}

void ApplyStartSettings(rex::RuntimeConfig& config) {
#if defined(_WIN32)
  _putenv_s("REGPU_NO_OVERLAY", "1");   // ReGPU's shader compiler panel stays off
#endif
  config.gpu_plugin = "regpu";
  rex::cvar::SetFlagByName("gpu_plugin", "regpu");
  rex::cvar::SetFlagByName("gpu_backend", "d3d12");
  // ReGPU's own cvars (resolution_scale, anisotropic_override) exist once its DLL is loaded
  if (!config.graphics) config.graphics = rex::system::LoadGpuPlugin("regpu", "d3d12");
  if (!config.graphics) REXLOG_ERROR("[pes2009] rexgpu-regpu.dll didn't load: build it with build_regpu.bat (BUILDING.md)");
  if (!InToml("mnk_mode")) rex::cvar::SetFlagByName("mnk_mode", "true");
  for (const auto& k : kKeys)
    if (!InToml(std::string("keybind_") + k.id)) rex::cvar::SetFlagByName(std::string("keybind_") + k.id, k.key);
  // The match runs by the screen clock the console gives it: 60, always (at 120 it plays twice as fast)
  rex::cvar::SetFlagByName("vsync", "true");
  rex::cvar::SetFlagByName("pes2009_fps_limit", "60");
  rex::cvar::SetFlagByName("pes2009_framegen", "off");
  rex::cvar::SetFlagByName("video_mode_refresh_rate", "60");
  rex::cvar::SetFlagByName("user_language", LanguageId(g_game));
  const std::string render = RenderChoice();
  rex::cvar::SetFlagByName("resolution_scale", render == "720p" ? "1" : render == "4k" ? "3" : "2");
#if defined(_WIN32)
  if (render == "1080p") _putenv_s("GLUE2GPU_RES", "1920x1080");   // not a whole multiple of 720p
#endif
  if (rex::cvar::Query<int32_t>("anisotropic_override") < 0) rex::cvar::SetFlagByName("anisotropic_override", "5");   // 16x
  REXLOG_INFO("[pes2009] offline build: rendering at {}", render);
}

rex::PathConfig FinalizePaths(const rex::PathConfig& defaults) {
  rex::PathConfig paths = defaults;
  if (!HasGame(paths.game_data_root))
    REXLOG_ERROR("[pes2009] no default.xex in {}: put the game's files there (README.md)", Utf8(paths.game_data_root));
  else
    REXLOG_INFO("[pes2009] game files: {}", Utf8(paths.game_data_root));
  rex::cvar::SetFlagByName("pes2009_game_path", Utf8(paths.game_data_root));
#if defined(_WIN32)
  // the ReGPU glue's first-start shader search and boot screen read the game from here
  SetEnvironmentVariableW(L"PES2009_GAME_DIR", paths.game_data_root.wstring().c_str());
  // Updates of this open build have their own address: the full build's would put the full build here.
  nobk::update::Start({"pes2009-open", L"nobkonline.com", L"/pes2009/update-open/latest.txt", NOBK_UPDATE_KEY, g_root, paths.user_data_root / "update"});
  std::thread(UpdateThread).detach();
#endif
  return paths;
}

}  // namespace pes2009

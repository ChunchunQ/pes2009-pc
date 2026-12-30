// pes2009 - Pro Evolution Soccer 2009 (Xbox 360, Europe, title 4B4E07F0) on ReXGlue: the app, public (offline) build.
// Paths and settings: src/offline. The renderer is ReGPU (rexgpu-regpu.dll, Direct3D 12).
#pragma once

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/runtime.h>
#include <rex/system/gpu_plugin.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/windowed_app_context.h>

#include "offline/offline_setup.h"

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

inline constexpr const char* kWindowTitle = "PES 2009";

class Pes2009App : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<Pes2009App>(new Pes2009App(ctx, "pes2009", PPCImageConfig));
  }

  // <folder of pes2009.exe>\Game, \userdata and the log are found here.
  void OnConfigurePaths(rex::PathConfig& paths) override { pes2009::ConfigurePaths(paths); }

  void OnPreSetup(rex::RuntimeConfig& config) override { pes2009::ApplyStartSettings(config); }

#if defined(_WIN32)
  // ReGPU (rexgpu-regpu.dll) has no ReXGlue presenter: its own drawer records the ImGui overlays (the SDK's dialogs) on the UI thread and ReGPU's Present draws the latest one.
  // The exports are the glue's (regpu/src/regpu_graphics_system.cpp, [pes2009] names): a ReGPU build without them
  // only loses those dialogs (logged), the game runs.
  std::unique_ptr<rex::ui::ImmediateDrawer> OnCreateImmediateDrawer() override {
    HMODULE regpu = GetModuleHandleW(L"rexgpu-regpu.dll");
    if (!regpu)
      return nullptr;
    using CreateFn = rex::ui::ImmediateDrawer* (*)();
    using SetCallbackFn = void (*)(bool (*)(void*, uint32_t, uint32_t), void*);
    auto create = reinterpret_cast<CreateFn>(GetProcAddress(regpu, "pes2009_regpu_create_overlay_drawer"));
    auto set_callback =
        reinterpret_cast<SetCallbackFn>(GetProcAddress(regpu, "pes2009_regpu_set_overlay_callback"));
    overlay_capture_ = reinterpret_cast<CaptureFn>(GetProcAddress(regpu, "pes2009_regpu_overlay_capture"));
    if (!create || !set_callback || !overlay_capture_) {
      REXLOG_WARN("ReGPU overlay exports (pes2009_regpu_*) missing: no dialogs");
      return nullptr;
    }
    std::unique_ptr<rex::ui::ImmediateDrawer> drawer(create());
    overlay_drawer_ = drawer.get();
    set_callback(&Pes2009App::OverlayAtPresent, this);
    REXLOG_INFO("ReGPU overlay: ImGui dialogs drawn at Present");
    return drawer;
  }

  void OnShutdown() override { overlay_drawer_ = nullptr; }
#endif

  std::optional<rex::PathConfig> OnFinalizePaths(const rex::PathConfig& defaults,
                                                 std::function<void(rex::PathConfig)> resume) override {
    (void)resume;
    return pes2009::FinalizePaths(defaults);
  }

  void OnPostSetup() override {
    if (window()) window()->SetTitle(kWindowTitle);
  }

 private:
#if defined(_WIN32)
  using CaptureFn = void (*)(rex::ui::ImmediateDrawer*, uint32_t, uint32_t,
                             void (*)(void*, rex::ui::UIDrawContext&), void*);

  // ReGPU's Present thread: says whether anything is to be drawn and records the next frame on the UI thread (ImGui
  // only runs there).
  static bool OverlayAtPresent(void* user, uint32_t w, uint32_t h) {
    auto* app = static_cast<Pes2009App*>(user);
    if (!app->overlay_drawer_ || !app->imgui_drawer() || !app->imgui_drawer()->HasDialogs())
      return false;
    if (!app->overlay_capture_pending_.exchange(true)) {
      app->app_context().CallInUIThread([app, w, h] {
        if (app->overlay_drawer_ && app->imgui_drawer())
          app->overlay_capture_(app->overlay_drawer_, w, h,
                                [](void* u, rex::ui::UIDrawContext& ctx) {
                                  static_cast<Pes2009App*>(u)->imgui_drawer()->Draw(ctx);
                                },
                                app);
        app->overlay_capture_pending_.store(false);
      });
    }
    return true;
  }

  rex::ui::ImmediateDrawer* overlay_drawer_ = nullptr;  // owned by ReXApp
  CaptureFn overlay_capture_ = nullptr;
  std::atomic<bool> overlay_capture_pending_{false};
#endif
};

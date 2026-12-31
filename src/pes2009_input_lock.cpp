// [inputlock] The game asks for the controllers from several threads. At every question the SDK (bd833a2) builds its list of devices anew
// (InputSystem::RefreshDevices), without a lock: two threads at once and the heap is broken, the game ends (seen after a few minutes in the
// menus). One at a time here.
#include <mutex>

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <Windows.h>

namespace {
std::mutex g_input;
PPCFunc* Original(const char* name) { return reinterpret_cast<PPCFunc*>(GetProcAddress(GetModuleHandleW(L"rexruntime.dll"), name)); }
}  // namespace

#define ONE_AT_A_TIME(name)                             \
  REX_EXTERN(name) {                                    \
    static PPCFunc* const original = Original(#name);   \
    std::lock_guard<std::mutex> lock(g_input);          \
    original(ctx, base);                                \
  }
ONE_AT_A_TIME(__imp__XamInputGetCapabilities)
ONE_AT_A_TIME(__imp__XamInputGetKeystrokeEx)
ONE_AT_A_TIME(__imp__XamInputGetState)
ONE_AT_A_TIME(__imp__XamInputSetState)

// PES 2009 PC port, public (offline) build: paths and settings.
//  - finds the game in <folder of pes2009.exe>\Game (a folder with default.xex) or where --game_data_root points,
//  - keeps saves and the shader cache in <folder of pes2009.exe>\userdata,
//  - reads the settings from pes2009.toml beside the exe (the cvars in offline_setup.cpp; see README.md "Settings"),
//  - uses the ReGPU renderer (rexgpu-regpu.dll beside the exe).
#pragma once

#include <filesystem>

namespace rex {
struct PathConfig;
struct RuntimeConfig;
}  // namespace rex

namespace pes2009 {

void ConfigurePaths(rex::PathConfig& paths);
void ApplyStartSettings(rex::RuntimeConfig& config);
rex::PathConfig FinalizePaths(const rex::PathConfig& defaults);

}  // namespace pes2009

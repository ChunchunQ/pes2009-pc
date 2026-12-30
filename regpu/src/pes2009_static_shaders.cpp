// [pes2009] Host::staticShaders for PES 2009: every shader in the player's game files, for ReGPU to compile on the
// first start behind the boot screen (pes2009_boot_screen.cpp).
//
// [mk9] The finder this glue came with (port-kit regpu/src/*_static_shaders.cpp) searched Unreal Engine 3 packages
// (Asset\*.xxx, LZO chunks, XGMicrocode containers). PES 2009 is not UE3: its data is in Konami's .img archives at the disc's root, so that finder
// cannot be reused. Until PES 2009's own finder exists this one finds nothing, and the glue leaves
// Host::staticShaders unset (kPes2009ShaderFinder below): no first-start search or compile screen, and ReGPU's
// memory scan finds the shaders while the game runs (as in the first-light test with the earlier port's DLL, 29 Nov).
//
// TODO PES 2009 shader finder: Konami .img archives (cv0X.img / WESYS); see PES6.md 4. When it is written: read the
// game folder (PES2009_GAME_DIR) or, for a disc image, the files in place (Pes2009IsoFiles, pes2009_iso.h),
// trim each microcode with ucode::UsedDwords (ReGPU's runtime hash), save the list in
// <cache>\regpu\pes2009_static_shaders.bin (the player's own data, never shipped), and set kPes2009ShaderFinder.
#include <filesystem>
#include <system_error>
#include <vector>

#include "regpu/regpu.h"

// Read by regpu_graphics_system.cpp: false while the finder is this stub.
extern const bool kPes2009ShaderFinder = false;

bool Pes2009StaticShadersSaved()
{
    std::error_code ec;
    return std::filesystem::exists(regpu::GetConfig().userDir / "pes2009_static_shaders.bin", ec);
}

std::vector<regpu::ScannedShader> Pes2009StaticShaders()
{
    return {};
}

# Building

Windows 10 / 11, x64. Everything below runs from the repository folder.

## 1. Tools
- Visual Studio 2022 or newer with **Desktop development with C++** and **C++ Clang tools for Windows** (clang-cl / clang++),
  Windows SDK **10.0.26100.0**.
- CMake 3.25 or newer and Ninja (both come with Visual Studio; or install them and put them on `PATH`).
- Python 3 as `py` (ReGPU embeds its compute shaders with it).
- Git.

## 2. The ReXGlue SDK
The port is built against the ReXGlue SDK at commit **`bd833a2`** ("feat(codegen): add sync fences ..."):

```bat
git clone https://github.com/rexglue/rexglue-sdk.git third_party\rexglue-sdk
git -C third_party\rexglue-sdk checkout bd833a2
git -C third_party\rexglue-sdk submodule update --init --recursive
build_sdk.bat
```

`build_sdk.bat` builds it (Release, clang, Vulkan on) and installs it into `.\sdk` (log `build_sdk.log`; it takes a
while the first time).

## 3. Your game's executable
Copy `default.xex` from your own game (the root of the disc, or the folder you extracted it to) into `assets\`:

```
assets\default.xex
```

The codegen lists in `config\` are made for the disc with Spanish, Italian and Portuguese (SHA-256 of its `default.xex`:
`ccb234f2a956d64b3fcccdefda4301e94f6ec5148da5774ffb9525b5bca8980c`). Build from that one; the finished game also reads the files of the
English disc.

From a disc image you can extract the files with `py tools\py\xiso_extract.py <image.iso> Game`.
Nothing in `assets\`, `Game\` or `generated\` may ever be committed (`.gitignore`).

## 4. Codegen and the game
```bat
codegen.bat
build_game.bat
```
`codegen.bat` recompiles `assets\default.xex` into `generated\` (and applies `tools\windows\fix_vpkd3d.ps1`);
`build_game.bat` builds `out\build\win-amd64-release\pes2009.exe`.

## 5. The renderer (ReGPU on Direct3D 12)
`build_regpu.bat` builds `rexgpu-regpu.dll` from `regpu\` + `third_party\ReGPU` and copies it beside the exe. It needs:
- `third_party\dxc\bin\x64\dxc.exe`, `dxcompiler.dll`, `dxil.dll`: Microsoft's DirectXShaderCompiler release
  (github.com/microsoft/DirectXShaderCompiler, releases, `dxc_*.zip`, extracted into `third_party\dxc`).
- `third_party\FidelityFX\Kits\FidelityFX`: AMD FidelityFX SDK (github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK,
  FSR 1 headers).
- Optional, NVIDIA DLSS / DLAA / DLSS 5: NVIDIA's DLSS SDK (github.com/NVIDIA/DLSS) in `third_party\dlss` (`include\nvsdk_ngx.h`,
  `lib\...`), together with the FidelityFX SDK's `signedbin` folder. Without them the plugin builds without upscaling. DLSS 5 also needs
  `nvngx_dlssnr.dll` beside the exe at run time.

The game does not start without `rexgpu-regpu.dll`: ReGPU is its only renderer.

## 6. Run
Put the game's files (the folder with `default.xex`) into `Game\` beside
`pes2009.exe`, or start it with `--game_data_root=<folder>`. Saves and the shader cache go to `userdata\` beside the exe.

Updates (`src\update`) come from `nobkonline.com/pes2009/update-open/` and only when they are signed with a key of `update_public_key.txt`. Delete the
keys in that file to build without updates.

Checked on 31 Dec 2026 from a clean tree: codegen, `pes2009.exe` and `rexgpu-regpu.dll` built against the SDK at `bd833a2` with Visual
Studio 2026's clang; the game ran on Direct3D 12 from the opening film into a match.

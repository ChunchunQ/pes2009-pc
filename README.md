# PES 2009 for PC

Pro Evolution Soccer 2009, the Xbox 360 game, running natively on Windows. The game's own code is statically recompiled with
[ReXGlue](https://github.com/rexglue/rexglue-sdk) and drawn by [ReGPU](third_party/ReGPU) on Direct3D 12.

![Messi in PES 2009 on PC](docs/img/messi.jpg)

## Play it

**[Full version, with how to play](https://nobkonline.com/pes2009/how-to-play/)** (Windows 10 / 11): online play, the 2008-09 season's
names, crests, kits and faces, and a commentary pack.

**[Releases](https://github.com/ChunchunQ/pes2009-pc/releases)** here have the same game without the season's licensed content and without
the commentary pack: you play with the teams of your own disc.

**You need your own PES 2009 disc for Xbox 360** (Europe; both work: the English one and the Spanish, Italian and Portuguese one).
This project does not share the game, discs or ISO files. Please do not ask for them here.

Both have online play through [NOBK Online](https://nobkonline.com/pes2009/) (quick match, ranked matches, rooms up to 2 v 2, Legends for
four), the settings panel (F1) and automatic updates. **The code of the online part and of the F1 panel is not in this repository**: our live
servers for all our games share it, so it stays private for security reasons. What you build from here runs offline: Champions League,
Exhibition, Become a Legend, Master League, League and Cup, Training and Edit.

## What it does

- Up to 4K, at a steady 60 fps. The speed of a match follows the frame rate, so the game stays at 60.
- NVIDIA DLSS, DLAA and DLSS 5 neural rendering, AMD FSR, MSAA and anisotropic filtering.
- Xbox and PlayStation controllers, or the keyboard with a football layout.
- The first start prepares the game's shaders behind a progress screen, so the matches do not stop for them.

Pictures from the full version:

| | |
|---|---|
| ![In a match](docs/img/match.jpg) | ![A replay](docs/img/replay.jpg) |
| ![The stadium](docs/img/stadium.jpg) | ![The pitch](docs/img/pitch.jpg) |
| ![The main menu](docs/img/menu.jpg) | ![Choosing the teams](docs/img/teams.jpg) |

DLSS 5 off and on, the same frame:

![DLSS 5 off and on](docs/img/dlss5_1.jpg)
![DLSS 5 off and on](docs/img/dlss5_2.jpg)
![DLSS 5 off and on](docs/img/dlss5_3.jpg)

## Build it

See [BUILDING.md](BUILDING.md).

| Path | What |
|---|---|
| `src/` | the app, the console camera calls a PC does not have, one controller question at a time; `src/offline/` paths and settings |
| `src/update/` | the updater: signed updates, checked with the public keys in `update_public_key.txt` |
| `config/`, `pes2009_manifest.toml` | ReXGlue codegen configuration |
| `regpu/` | the renderer plugin for this game: boot screen, shader list, overlay, DLSS 5 bridge |
| `third_party/ReGPU/` | ReGPU (Direct3D 12) with the changes the port needs |
| `tools/` | build scripts and helpers for disc images |
| `recomplauncher.json` | the game's setup and settings for [RecompLauncher](https://recomplauncher.com); in a release zip it goes beside `pes2009.exe` |

Settings are in `pes2009.toml` beside `pes2009.exe`, for example:

```toml
pes2009_render = "auto"          # auto (from your screen), 720p, 1080p, 1440p, 4k
pes2009_language = "auto"        # auto, en, fr, de, es, it, pt (what your disc has)
pes2009_msaa = 1                 # 1, 2, 4, 8
pes2009_upscaler = "off"         # off, dlaa, dlss_quality, dlss_balanced, dlss_performance, fsr_native, fsr_quality, ...
pes2009_neural = "off"           # DLSS 5: off, on (fast), full; needs NVIDIA's nvngx_dlssnr.dll beside the exe and an RTX card
```

Keyboard: W A S D move, J pass, K long pass, U shoot, I through ball, Shift sprint, Space dribble, Q switch player, Enter pause.

## Credits and licences

- This port: MIT ([LICENSE](LICENSE)).
- [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), BSD, with portions from [Xenia](https://xenia.jp).
- [ReGPU](https://github.com/zer0ducksgiven/ReGPU) and [Glue2GPU](https://github.com/zer0ducksgiven/Glue2GPU) by zer0ducksgiven, MIT.
- Licence texts of the parts inside ReGPU: [docs/licenses](docs/licenses).

Pro Evolution Soccer is a trademark and copyright of Konami. Club names, crests and players belong to their owners. This project is not
affiliated with or endorsed by any of them.

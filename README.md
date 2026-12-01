# MDK for PS5

![Platform: PS5 homebrew](https://img.shields.io/badge/platform-PS5%20homebrew-003791)
![Title ID: PPSA99216](https://img.shields.io/badge/title-PPSA99216-lightgrey)
![Based on MDK SDL 1.2.6](https://img.shields.io/badge/based%20on-MDK%20SDL%201.2.6-brightgreen)
![.NET 10 NativeAOT](https://img.shields.io/badge/.NET-10%20NativeAOT-512bd4?logo=dotnet&logoColor=white)
![SDL3](https://img.shields.io/badge/SDL-3-blue)

[MDK](https://en.wikipedia.org/wiki/MDK_(video_game)) (Shiny Entertainment, 1997) running natively on a
jailbroken PlayStation 5, as the homebrew title **PPSA99216**.

This is my port of [nautilusbits/mdk-sdl](https://github.com/nautilusbits/mdk-sdl), the fan
rewrite of MDK in C# and SDL3, to the PS5. The game code is upstream's version 1.2.6. The work here is
everything it took to run it on the console: the .NET runtime, built from source as a PS5 program, SDL3
drawing through Vulkan on the console's own GPU driver, and a list of console quirks worked around one
crash at a time.

> [!IMPORTANT]
> **You need your own copy of the original game.** Nothing in this repository or its releases contains
> MDK's data: no levels, textures, sounds, music or videos. You copy the data folders from your installed
> copy (GOG or Steam) to the console yourself.

## What works

- The whole game starts, plays and quits cleanly on the console: menus, the fall, levels, music,
  sounds and the pause menu.
- 4K (3840x2160) at 60 Hz with vsync, rendered with SDL_GPU on Vulkan.
- DualSense controller: sticks walk and look, buttons as in the desktop version.
- The **enhanced look** (filtered textures, sky lighting and shadows, lights, ambient occlusion, glow,
  haze), **anti-aliasing** 2x or 4x, and the **HD textures** mod. Turn them on in Options, Graphics.

A full play-through is still in progress (see [Status](#status)).

## Install

You need a jailbroken PS5 with a homebrew launcher and a way to copy files to it (FTP).

1. Download `MDK-PS5-PPSA99216-<version>.zip` from [Releases](https://github.com/dragonscales123/mdk-sdl-PS5/releases)
   and copy its `PPSA99216` folder to `/data/homebrew/PPSA99216/` on the console.
2. From your installed MDK, copy the folders **`TRAVERSE`**, **`FALL3D`**, **`STREAM`** and **`MISC`** into
   the same folder, beside `eboot.bin`. With the GOG version these are in the game's install folder.
3. Launch **MDK** from the homebrew launcher.

```
/data/homebrew/PPSA99216/
├── eboot.bin
├── sce_module/libc.prx
├── sce_sys/param.json, icon0.png
├── TRAVERSE/  FALL3D/  STREAM/  MISC/    ← from your copy of the game
└── mods/hd-textures/                     ← optional, see below
```

Settings, saves and logs are written to the same folder.

### HD textures (optional)

The HD textures are the game's textures upscaled 2x by an AI upscaler. They have to be made on a PC with a
Vulkan graphics card, from your own copy of the game:

1. Run upstream's [desktop release](https://github.com/nautilusbits/mdk-sdl/releases) with your MDK
   install, and choose Options, Mods, **Make HD textures**.
2. Copy the `mods` folder it creates (next to the program) to `/data/homebrew/PPSA99216/mods/`.
3. On the console, choose **Options, Graphics, Look: Enhanced**, then turn on the mod in **Options, Mods**.

The textures are made from the game's own art, so keep them to yourself and don't share them.

## Status

| Step | What | |
|---|---|---|
| E1 | Can a PS5 title run .NET? A probe for TLS, signals and memory | ✅ |
| E2 | The .NET NativeAOT runtime built for the PS5; a C# "hello" title | ✅ |
| E3 | SDL3 with SDL_GPU on the console's Vulkan driver; controller and audio | ✅ |
| E4 | MDK itself: main menu, levels, enhanced look, HD textures | ✅ |
| E5 | Full play-through: every level, rides, cutscenes, saves; controller hints | in progress |
| E6 | Polish and a 1.0 release | |

Known issues:

- The in-game hints still name keyboard keys ("Quick save: F2", "Quick load: F9"). Use the pause
  menu's Quick save and Quick load.
- Not every level has been played through on the console yet. Please report anything that breaks.

## Reporting a problem

Open an [issue](https://github.com/dragonscales123/mdk-sdl-PS5/issues) with what you did and what happened,
and attach these files from `/data/homebrew/PPSA99216/`:

| File | What it holds |
|---|---|
| `mdk.log` | The game's log |
| `console.txt` | Console output, including .NET's fatal errors |
| `boot.txt` | Start-up steps and the console workarounds |
| `crash.txt` | The last crash: signal, registers and backtrace |

## Building it yourself

The build runs in WSL (Ubuntu 24.04) with the .NET 10 SDK, clang/lld 20 and the PS5 homebrew toolchain
(PS5 payload SDK and PS5_Vulkan). Everything PS5-specific lives in [`ps5/`](ps5/):

```sh
git clone -b ps5-port https://github.com/dragonscales123/mdk-sdl-PS5 && cd mdk-sdl-PS5
bash ps5/nativeaot/build-runtime.sh   # once: the .NET runtime for the PS5
bash ps5/sdl/build-sdl.sh             # once: SDL3 for the PS5
bash ps5/mdk/build.sh                 # MDK itself → ps5/ps5-dist/PPSA99216/
```

Details are in [ps5/README.md](ps5/README.md). The engineering notes, covering what the console allows,
what it doesn't and how each problem was solved, are in [ps5/PS5_PORT_PLAN.md](ps5/PS5_PORT_PLAN.md).

## How it works, in short

- **Game code**: upstream's C# is compiled ahead of time with .NET NativeAOT. A small `MDK_PS5` build switch
  points it at the title folder and turns off desktop-only features.
- **.NET runtime**: built from the dotnet/runtime source as a FreeBSD program with the PS5 toolchain. Its
  garbage collector runs on the console's direct memory, and it gets a readable copy of the game's
  machine code, because PS5 code pages are execute-only.
- **Graphics and input**: SDL 3.4 with the PS5 backend from the rexglue SDK, plus SDL_GPU drawing through
  RADV (Mesa's Vulkan driver) linked into the title.
- **Console quirks**: titles start without stdin, stdout or stderr, can't duplicate file handles, can't
  `lstat` files, and have a broken `getcwd`. Small wrappers in `ps5/tools/` paper over each one.

## Branches

- **`ps5-port`** (default): MDK SDL 1.2.6 with the PS5 port. Releases are made from it.
- **`main`**: follows upstream, which has since moved to version 2.0.0, a C++ rewrite.

## Credits

- **MDK SDL** by Marek Draškaba ([nautilusbits/mdk-sdl](https://github.com/nautilusbits/mdk-sdl)): the port
  of MDK this is built on. Its README documents the game features, options and controls.
- **rexglue SDK**: the PS5 backend for SDL3.
- **PS5 homebrew toolchain**: the PS5 payload SDK and PS5_Vulkan (Mesa RADV for the PS5).
- **.NET** (dotnet/runtime) and **SDL** for the runtime and platform layer.

## Legal

This is an unofficial fan project, not affiliated with Shiny Entertainment, Sony, or the current rights
holders of MDK. MDK and its data are the property of their respective owners.

This repository and its releases contain only code, documentation and tools. They don't include or
distribute any data or artwork from the game. To play you need a legally obtained copy of the original MDK.

## Licence

MDK SDL: Copyright © 2026 Marek Draškaba. PS5 port: Copyright © 2026 dragonscales123.

This program is free software: you can redistribute it and/or modify it under the terms of the
**GNU General Public License, version 3** as published by the Free Software Foundation. It is distributed
in the hope that it will be useful, but WITHOUT ANY WARRANTY, without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See [LICENSE](LICENSE) for the full text.

The licence covers this project's own code. It says nothing about the original game's data, which
belongs to its rights holders and is not distributed here.

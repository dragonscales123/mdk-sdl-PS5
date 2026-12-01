# MDK on PS5 (homebrew title PPSA99216)

This branch (`ps5-port`) is MDK SDL 1.2.6 (C#, .NET 10 NativeAOT, SDL3) with an `MDK_PS5` build for a
jailbroken PS5, plus this folder: the scripts that build the .NET runtime, SDL3 and MDK for the console
and link them into a homebrew title.

> **You need the original game.** Nothing here contains MDK's data. Copy the `TRAVERSE`, `FALL3D`, `STREAM`
> and `MISC` folders from your own installed copy (GOG, Steam) to the console beside `eboot.bin`.

Status: MDK starts, plays and exits on the console at 3840x2160 @ 60 Hz, with the enhanced look,
anti-aliasing and the HD textures mod. A full play-through is in progress. Notes, findings and
plans: [PS5_PORT_PLAN.md](PS5_PORT_PLAN.md).

## What you need

- WSL (Ubuntu 24.04) with clang/lld 20, cmake, ninja, git, curl, python3, and the .NET 10 SDK.
- The PS5 toolchain in `~/bluedragon-ps5` (the same one as the re:Blue and Fable II ports): the PS5 payload SDK
  (with the ps5platform layer) and PS5_Vulkan (RADV linked into the title, `ps5-native-tool`).
  `PS5_PAYLOAD_SDK` and `PS5_VULKAN_DIR` point elsewhere.
- Scratch space in `~/mdk-ps5` (`MDK_PS5_WORK` to change): the runtime, SDL and dxc builds go there.

## Build

Clone the repo inside WSL (not on a Windows drive: building there is much slower), then:

```sh
bash ps5/nativeaot/build-runtime.sh   # once: .NET runtime + System.Native for the PS5 (from dotnet/runtime)
bash ps5/sdl/build-sdl.sh             # once: SDL 3.4.14 with the PS5 patches, SDL_GPU on
bash ps5/mdk/build.sh                 # MDK itself
```

The title lands in `ps5/ps5-dist/PPSA99216/` (`eboot.bin`, `sce_sys/`, `sce_module/`) and the unstripped
ELF for crash reports in `ps5/symbols/mdk.elf`. `MDK_PS5_OUT=/mnt/c/...` writes both to a Windows folder instead.

## Install and run

Copy `PPSA99216/` to `/data/homebrew/PPSA99216/` on the console, with the four game folders beside
`eboot.bin`, and launch it from the homebrew launcher. HD textures: make them with the desktop build
(Options, Mods, "Make HD textures") and copy its `mods` folder to `/data/homebrew/PPSA99216/mods/`.
They are made from your copy of the game: don't share them.

After a launch, `/app0` (= `/data/homebrew/PPSA99216/`) holds:

| File | What |
|---|---|
| `mdk.log` | MDK's log |
| `console.txt` | Console output, including .NET's fatal error messages |
| `boot.txt` | Start-up breadcrumbs and the title's console-specific workarounds |
| `crash.txt` | Signal, registers and backtrace of the last crash (offsets = address − 0x400000, for `symbols/mdk.elf`) |

## The folder

| Path | What |
|---|---|
| `mdk/build.sh` | Publishes MDK (NativeAOT, linux-x64 managed code, dxc for SPIR-V shaders) and links the title |
| `nativeaot/` | Builds the NativeAOT runtime and System.Native as FreeBSD with the PS5 toolchain; `patches/runtime-ps5.patch` (GC memory on direct memory, execute-only code, module bounds) |
| `sdl/` | SDL 3.4.14 for the PS5: rexglue-sdk's `sdl-ps5.patch` and `sdl-ps5-gpu.patch` (SDL_GPU accepts RADV) |
| `tools/link-title.sh` | Links a title: TLS layout, a readable copy of managed code, libc shims, wraps, fake SELF |
| `tools/ps5_title.c`, `ps5_libc_shim.c`, `ps5_crypto.c`, `tls_init.c` | Title start/exit, crash reports, console workarounds, missing libc and crypto functions, native TLS init |
| `sce_sys/` | `param.json` and a placeholder icon |
| `hello/`, `sdltest/`, `probes/runtime/` | The test titles used along the way (runtime probe, C# hello, SDL_GPU and pad test) |

## Credits and licence

MDK SDL: nautilusbits/mdk-sdl (GPL-3.0). `sdl/patches/sdl-ps5.patch` comes from the rexglue SDK's PS5 port.
The PS5 changes are under the same licence as the project (GPL-3.0). MDK is © Shiny Entertainment; no game data
or official artwork is included.

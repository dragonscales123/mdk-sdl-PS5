# MDK on PS5: port plan

Source: nautilusbits/mdk-sdl (MDK in C# 14 / .NET 10, NativeAOT, SDL3 + SDL_GPU, ~54k lines).
Target: a jailbroken PS5 homebrew title, **PPSA99216** (shown as "MDK"), built with the same toolchain as
re:Blue (PPSA99213) and Fable II (PPSA99214): ps5-payload-sdk, PS5_Vulkan (RADV linked into the
title), clang/lld 20, `ps5-native-tool` for the fake SELF.

Game data: the owner's GOG install (`TRAVERSE`, `FALL3D`, `STREAM`, `MISC` are all the port reads).
Never published or packaged.

## Why this is doable

| Need | PS5 status |
|---|---|
| SDL3 video (fullscreen, Vulkan via VK_KHR_display), audio, pads, filesystem | **Exists**: rexglue-sdk-PS5 `tools/patches/sdl-ps5.patch` (used by re:Blue and Fable II). |
| SDL_GPU (the game's renderer) on Vulkan | RADV in the title; SDL_GPU's Vulkan backend goes through the patch's `Vulkan_LoadLibrary`. Needs `SDL_GPU` turned on in the PS5 SDL build. |
| Shaders | HLSL to SPIR-V with dxc (already supported by the project). |
| C# runtime | **The real work.** NativeAOT has no PS5 target. Plan below. |

The game's SDL use is modest (about 110 functions: GPU, audio streams, gamepads, events,
properties, PNG loading), all covered by the PS5 backend.

## The C# runtime plan (NativeAOT)

1. **ILC** (the NativeAOT compiler) compiles all managed code for `linux-x64` into one object
   file (`-p:NativeLib=Static`). Its managed code reaches the OS only through `System.Native`
   (`SystemNative_*` exports, which hide struct layouts and errno values), so the Linux build of
   the managed side is fine on a FreeBSD-like system.
2. **The native runtime** is built from dotnet/runtime source (the tag matching the ILCompiler
   package) **with the PS5 toolchain as FreeBSD** (`prospero.cmake` already says
   `CMAKE_SYSTEM_NAME FreeBSD`): `nativeaot/Runtime` (GC, thread suspension, exception dispatch,
   its bundled libunwind), the bootstrapper, and `System.Native`. A Linux-built runtime cannot
   be used: ucontext/mcontext layouts, errno, signals and `struct stat` all differ.
3. **Link** it all with the existing title recipe (link-title.sh pattern): CRT, the platform layer's
   libc wraps, the RADV archive, SDL3 (static, DirectPInvoke so `SDL3` imports bind at link time).

Known risks and how each is handled:

- **TLS**: ILC emits native ELF TLS (`__tls_get_addr`, TPOFF), the PS5 toolchain uses emulated
  TLS. The console's loader handles native TLS for modules (PS5_Vulkan's libc.prx carries
  DTPMOD64 relocations and imports `__tls_get_addr`), so it should work in a title. **Probe E1**
  checks it.
- **GC thread suspension**: `pthread_kill` + a handler reading `mc_rip`/`mc_rsp`. Fable's
  profiler already does this with SIGPROF. E1 checks SIGUSR2 and SIGRTMIN; the runtime's
  activation signal can be changed if needed.
- **GC memory**: the GC reserves a large range then commits with `mprotect`. A title's own
  mappings count against flexible memory (param.json asks for 1 GiB). E1 measures reservation
  sizes and the commit budget. Fallbacks: `GCHeapHardLimit` (shrinks the reservation), or route
  the GC's `VirtualReserve/Commit` to direct memory (`ps5platform`), as rexglue's
  `memory_ps5.cpp` does.
- **No /proc**: `AppContext.BaseDirectory` and similar fall back badly; the PS5 build sets
  paths explicitly (`/app0`).
- **libc gaps**: the platform layer covers most; missing ones get `ps5_` versions bound with
  `--defsym`, as the existing titles do.

## Game-side changes (a `MDK_PS5` build constant)

- Data from `/app0/` (the four game folders copied beside `eboot.bin`); settings, saves and logs
  written there too.
- Gamepad only: hide mouse/keyboard-only options, no text entry (save names get defaults or an
  on-screen picker), touch pad click = Back.
- Off: HD textures generator (runs Real-ESRGAN as a process), HTTP downloads, window and display
  options, VR/gyro.
- On exit, ask the shell to close (titles must not `exit()`).
- Logs to `/app0/logs/` and early breadcrumbs to `/app0/boot.txt`, as the other titles.

## E1 findings (runtime probe 3, 2026-11-21)

| Need | Result |
|---|---|
| Native ELF TLS | **Works with two fixes**, both in `probes/runtime/` and reused by the port: (1) a patched copy of PS5_Vulkan's `ps5-pie.ld` with a `PT_TLS` header and `.tdata`/`.tbss` right after `.dynamic` (inside the data segment's file part, which `ps5-native-tool` sizes from ordinary sections only); (2) `tls_init.c`: the console's loader sizes and places each thread's block but never copies the `.tdata` image, so the main thread copies it from `.preinit_array` and every thread the title starts copies it in a `pthread_create` trampoline (our objects' `pthread_create` renamed to `mdk_pthread_create` with objcopy). All four TLS models agree; lld relaxes them to local-exec. |
| Signals to a thread, reading `mc_rip`/`mc_rsp` | Works for SIGUSR2 (31) and SIGRTMIN (65). |
| `mmap` reservations | Refused even at 1 GiB (ENOMEM); anonymous commits stop at 960 MiB (the 1 GiB flexible budget). **The GC must not use mmap.** |
| `ps5_vrange_reserve/commit/decommit/release` (direct memory, platform layer) | Reserves up to 256 GiB; commits come back zeroed, also after decommit + recommit; a single 256 MiB commit works. **The GC's OS layer maps onto these.** Quirk: a commit at offset 0 of a fresh 64 GiB reservation failed with 0x80020016 (EINVAL) while commits further in work; the GC layer reserves a guard at the front until this is understood. Total direct-memory budget not measured yet. |
| Startup odds and ends | 16 CPUs, clocks, `getrlimit`, `sigaltstack`, `pthread_attr_get_np` work; main stack 2 MiB; no `/proc` (expected). |

## E2 findings (hello title, 2026-11-24)

C# runs on the console: exceptions, stack traces, GC (finalizers, collections while threads run), threads with
thread statics, the thread pool, files, and hardware faults turned into exceptions all pass (`hello/`).
What it took, beyond E1:

- **Runtime** (`nativeaot/build-runtime.sh`, `patches/runtime-ps5.patch`): built from dotnet/runtime at the installed
  version's tag with the payload SDK as FreeBSD, native TLS. GC memory from `ps5_vrange_*`; module handle from the
  image bounds (the platform's `dladdr` always fails); libunwind in baremetal mode (`__eh_frame*` symbols);
  `pthread_set_name_np`; no `_Name` aliases in the assembly helpers (they became imports the converter refuses).
- **Execute-only code**: reading program code faults (`SYSTEM_XO_VIOLATION`). The runtime decodes managed code in the
  SIGFPE handler and in epilogue checks when suspending threads, so `tools/link-title.sh` links twice and puts an
  exact copy of `__managedcode` in `.rodata` (`__mdk_codemirror`); the runtime reads that (`Ps5CodeMirror.h`).
- **libc gaps**: `tools/ps5_libc_shim.c` (pipe2, posix_fadvise, pathconf work; process/user/group/fifo calls fail cleanly).
- **zlib**: RADV's archive already has zlib 1.3.1; .NET's zlib-ng (`libz.a`) is left out.
- **Directories**: the platform's `ps5_readdir` leaves `d_namlen` 0, so System.Native is built without it
  (`HAVE_DIRENT_NAME_LEN=0`).
- **C# build**: `dotnet publish` (linux-x64, PublishAot) with `tools/capture-link.sh` as the linker, which keeps
  ILC's object; the title is linked by `tools/link-title.sh`.

## E3 findings (SDL test title, 2026-11-24)

SDL3 works from C# on the console: SDL_GPU on Vulkan (RADV, Mesa 26.2.0) presents 3840x2160 through
VK_KHR_display at a steady 60 fps (vsync, B8G8R8A8_UNORM swapchain), the DualSense arrives as a gamepad with
button and axis events, and audio streams play (48 kHz stereo float). What it took (`sdl/`, `sdltest/`):

- SDL 3.4.14 (rexglue-sdk-PS5's pinned commit) with rexglue's `sdl-ps5.patch`, rexglue's PS5 options plus
  `SDL_GPU` on and `SDL_SENSOR` off, as a static library bound to the C# binding with `DirectPInvoke` (`SDL3`).
- **`sdl-ps5-gpu.patch`**: SDL_GPU drops drivers reporting conformance below 1.0, and the PS5's RADV reports
  0.0.0.0; PS5 builds skip that check (the device has every feature and extension SDL requires).
- SDL's log can be routed into a title's log (`SDL_SetLogOutputFunction` with an `UnmanagedCallersOnly` callback);
  `sdltest/vkdiag.c` reports what the driver exposes, in SDL's terms.

## E4 findings (MDK runs, 2026-11-25)

**MDK plays on the console**: main menu, a new game through the fall into level 7, music, the pause menu, and a
clean exit (status 0, closed through the shell). 3840x2160 @ 59.94 Hz, VSYNC, SDL_GPU on RADV; level 7 loads in
269 ms. The enhanced look, anti-aliasing and the HD textures mod (made on a PC, copied to `/app0/mods/`) work.
Console facts found on the way, all handled in `tools/` (`ps5_libc_shim.c`, `ps5_title.c`, `link-title.sh` wraps):

- **`getcwd`** from libSceLibcInternal jumps to an unmapped address: the shim returns `/app0`.
  `isatty` and `getnameinfo` are exported by no console module: shimmed too.
- **No file descriptors 0, 1, 2** at title start, and they cannot be created: `dup2` onto them gives EPERM.
- **Descriptors cannot be duplicated at all**: `fcntl` `F_DUPFD`/`F_DUPFD_CLOEXEC` give EINVAL, `dup` gives EPERM.
  .NET's Console dups 0/1/2, so `--wrap=fcntl` turns a copy of 0/1/2 into a fresh open of `/app0/console.txt`
  (stdout/stderr) or `/dev/null` (stdin). `--wrap=write` sends failed writes to 1/2/stand-ins to `console.txt`
  and never fails them.
- **`SystemNative_InitializeTerminalAndSignalHandling` fails** (EINVAL) and .NET's Console throws on it before
  the first write: wrapped, logged, reported as success (a title has no terminal or SIGINT/SIGCHLD).
- **`lstat` on any file gives EPERM** (existing or not), while `stat` works; .NET's `File.Exists` uses lstat, so
  MDK reported "data not found". The `SystemNative_LStat` wrap answers EPERM with `stat` (no symlinks in a title).
- **The klog stream is not always reachable**, so `ps5_title.c` writes its own `/app0/crash.txt` (signal,
  registers, frame-pointer walk, title-code words on the stack; offsets = address - 0x400000), and
  `boot.txt` logs the descriptor probes, stand-ins, terminal init and the first 30 stat/lstat calls.

Follow-ups for E5: hints still name keyboard keys ("Quick save: F2 Quick load: F9"); the startup also probes
for the 1996 beta's data (BETA96) on every launch (harmless); "Window icon: That operation is not supported"
(harmless); drop or trim the stat logging once things are stable.

## Steps

| Step | What | Done when |
|---|---|---|
| ~~E1~~ done | Runtime probe title (`ps5/probes/runtime`): TLS, signals, reserve/commit, misc | `runtime-probe.txt` read back from the console |
| ~~E2~~ done | Build NativeAOT runtime + System.Native for PS5; "hello" C# title (file write, threads, GC, exceptions) | Hello title runs and writes its log |
| ~~E3~~ done | SDL3 with SDL_GPU for PS5; C# SDL_GPU clear-screen + pad test | Colour changes with the pad |
| ~~E4~~ done | MDK itself with the `MDK_PS5` changes, SPIR-V shaders, data in `/app0` | Main menu on the TV (2026-11-25, and level 7 played) |
| **E5** | Play-through: levels, rides, saves, audio, movies; performance; pad hints | Whole game playable |
| E6 | Packaging, docs, release (source only, no game data) | Release published |

## Where things live

- Repo: `dragonscales123/mdk-sdl-PS5`, branch `ps5-port` = MDK 1.2.6 (C#) with the `MDK_PS5` changes, and
  `ps5/` with these scripts. `main` follows upstream (2.0.0, the C++ rewrite).
- WSL: toolchain shared at `~/bluedragon-ps5`; work tree (runtime, SDL, dxc builds) at `~/mdk-ps5`.
- Outputs: `ps5/ps5-dist/PPSA99216/` and `ps5/symbols/` (or under `MDK_PS5_OUT`); not committed.
- Console: `/data/homebrew/PPSA99216/` (= `/app0`); after a launch read `boot.txt`, `crash.txt`,
  `console.txt`, `mdk.log`.

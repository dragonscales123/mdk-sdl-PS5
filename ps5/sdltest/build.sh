#!/usr/bin/env bash
# MDK PS5 - build the SDL3 test title (step E3) as PPSA99216: C# through
# ppy.SDL3-CS, compiled by NativeAOT, linked with the PS5 runtime
# (nativeaot/build-runtime.sh) and SDL (sdl/build-sdl.sh).
#
#   bash build.sh
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
work_root=$(cd -- "$here/.." && pwd)     # ps5
work=${MDK_PS5_WORK:-$HOME/mdk-ps5}
runtime=$work/runtime-ps5/lib
sdl=$work/sdl-ps5/lib/libSDL3.a
[[ -f $runtime/libRuntime.WorkstationGC.a ]] || { echo "no PS5 runtime: run nativeaot/build-runtime.sh first" >&2; exit 2; }
[[ -f $sdl ]] || { echo "no PS5 SDL: run sdl/build-sdl.sh first" >&2; exit 2; }

proj=$work/sdltest
mkdir -p "$proj" "$work/tools"
cp "$here/SdlTest.csproj" "$here/Program.cs" "$proj/"
cp "$work_root/tools/capture-link.sh" "$work/tools/capture-link.sh"
chmod +x "$work/tools/capture-link.sh"

capture=$work/build/sdltest-capture
rm -rf "$capture"
# ILC's compile and link steps skip themselves when their outputs are up to date,
# and then the capture sees nothing: clear the previous native outputs first.
rm -rf "$proj/obj/Release/net10.0/linux-x64/native" "$proj/bin/Release/net10.0/linux-x64/publish"
echo "--- dotnet publish (NativeAOT, linux-x64 managed code)"
MDK_CAPTURE_DIR=$capture dotnet publish "$proj/SdlTest.csproj" -c Release -r linux-x64 \
    -p:CppCompilerAndLinker="$work/tools/capture-link.sh" -nologo -v:minimal
[[ -f $capture/managed.o ]] || { echo "the publish captured no managed object ($capture)" >&2; exit 1; }

echo "--- vkdiag.c (Vulkan report)"
first_dir() { local d; for d in "$@"; do [[ -n $d && -d $d ]] && { echo "$d"; return; }; done; echo "${1:-}"; }
sdk=${PS5_PAYLOAD_SDK:-$(first_dir "$HOME/bluedragon-ps5/PS5_VulkanTemplate/.deps/native/ps5-payload-sdk" \
    "$HOME/bluedragon-ps5/PS5_PayloadSDK/host")}
vulkan=${PS5_VULKAN_DIR:-$(first_dir "$HOME/bluedragon-ps5/PS5_Vulkan")}
export PS5_CLANG=${PS5_CLANG:-$(command -v clang-20 || command -v clang || true)}
PS5_PAYLOAD_SDK="$sdk" sh "$vulkan/tooling/prospero-clang18" -std=c11 -O1 -g \
    -I"$work/sdl3/include" -I"$work/sdl3/src/video/khronos" \
    -c "$here/vkdiag.c" -o "$capture/vkdiag.o"

echo "--- link the title"
archives=()
for a in "$runtime"/*.a; do
    [[ ${a##*/} == libz.a ]] || archives+=("$a")   # RADV's archive has zlib already
done
bash "$work_root/tools/link-title.sh" --title-id PPSA99216 --name "MDK PS5 (SDL test)" \
    --out "$work_root/ps5-dist" --keep-elf "$work_root/symbols/sdltest.elf" \
    "$capture/managed.o" "$capture/vkdiag.o" "$runtime/libbootstrapper.o" "$sdl" "${archives[@]}"
echo "==> install ps5-dist/PPSA99216/ at /data/homebrew/PPSA99216/ and launch it; it writes /app0/sdltest.log"

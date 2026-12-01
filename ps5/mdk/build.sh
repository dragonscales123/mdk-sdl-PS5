#!/usr/bin/env bash
# MDK PS5 - build MDK (nautilusbits/mdk-sdl, C# and SDL3) as the PS5 title PPSA99216 (step E4).
#
#   bash build.sh
#
# Run in WSL after nativeaot/build-runtime.sh and sdl/build-sdl.sh, from a clone of
# dragonscales123/mdk-sdl-PS5 (branch ps5-port: MDK 1.2.6 with the MDK_PS5 changes). It
#   1. builds this checkout's source (MDK_SRC to use another);
#   2. fetches the DirectXShaderCompiler's Linux release into ~/mdk-ps5/dxc (MDK compiles its
#      HLSL shaders to SPIR-V while building) unless DXC is set;
#   3. publishes Mdk.App with NativeAOT for linux-x64 (the managed side) and links the title with
#      the PS5 runtime and SDL (tools/link-title.sh).
# Writes ps5/ps5-dist/PPSA99216/ (eboot.bin, sce_sys, sce_module) and ps5/symbols/mdk.elf, or the
# same under MDK_PS5_OUT (e.g. a Windows folder: MDK_PS5_OUT=/mnt/c/Users/<you>/Desktop/MDKPS5/ps5).
# The game's own files are not part of it: they are on the console beside eboot.bin.
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
work_root=$(cd -- "$here/.." && pwd)     # ps5/
out_root=${MDK_PS5_OUT:-$work_root}
work=${MDK_PS5_WORK:-$HOME/mdk-ps5}
runtime=$work/runtime-ps5/lib
sdl=$work/sdl-ps5/lib/libSDL3.a
src=${MDK_SRC:-$(cd -- "$work_root/.." && pwd)}
[[ -f $runtime/libRuntime.WorkstationGC.a ]] || { echo "no PS5 runtime: run nativeaot/build-runtime.sh first" >&2; exit 2; }
[[ -f $sdl ]] || { echo "no PS5 SDL: run sdl/build-sdl.sh first" >&2; exit 2; }
[[ -f $src/src/Mdk.App/Mdk.App.csproj ]] || { echo "no MDK source in $src (set MDK_SRC)" >&2; exit 2; }
for tool in curl python3 dotnet; do
    command -v $tool > /dev/null || { echo "missing $tool" >&2; exit 2; }
done

# 2. dxc with SPIR-V (the release's bin/dxc and lib/libdxcompiler.so).
dxc=${DXC:-}
if [[ -z $dxc ]]; then
    dxc_dir=$work/dxc
    if [[ ! -x $dxc_dir/bin/dxc ]]; then
        echo "--- fetching the DirectXShaderCompiler (Linux release)"
        url=$(curl -fsSL https://api.github.com/repos/microsoft/DirectXShaderCompiler/releases/latest |
            python3 -c 'import json, sys
release = json.load(sys.stdin)
print(next(a["browser_download_url"] for a in release["assets"] if a["name"].startswith("linux_dxc") and a["name"].endswith(".tar.gz")))')
        rm -rf "$dxc_dir"
        mkdir -p "$dxc_dir"
        curl -fsSL "$url" | tar -xz -C "$dxc_dir"
        echo "$url" > "$dxc_dir/SOURCE.txt"
    fi
    # dxc finds libdxcompiler.so beside it in ../lib.
    cat > "$dxc_dir/dxc-run" <<WRAP
#!/bin/sh
LD_LIBRARY_PATH="$dxc_dir/lib\${LD_LIBRARY_PATH:+:\$LD_LIBRARY_PATH}" exec "$dxc_dir/bin/dxc" "\$@"
WRAP
    chmod +x "$dxc_dir/dxc-run"
    dxc=$dxc_dir/dxc-run
fi
"$dxc" --version > /dev/null 2>&1 || { echo "dxc does not run: $dxc" >&2; exit 2; }

# 3. Publish (ILC's object captured, not linked) and link the title.
mkdir -p "$work/tools"
cp "$work_root/tools/capture-link.sh" "$work/tools/capture-link.sh"
chmod +x "$work/tools/capture-link.sh"
capture=$work/build/mdk-capture
rm -rf "$capture"
proj=$src/src/Mdk.App
# ILC's compile and link steps skip themselves when their outputs are up to date,
# and then the capture sees nothing: clear the previous native outputs first.
rm -rf "$proj/obj/Release/net10.0/linux-x64/native" "$proj/bin/Release/net10.0/linux-x64/publish"
echo "--- dotnet publish (MDK, NativeAOT, linux-x64 managed code, MDK_PS5)"
MDK_CAPTURE_DIR=$capture dotnet publish "$src/src/Mdk.App/Mdk.App.csproj" -c Release -r linux-x64 \
    -p:MdkPs5=true \
    -p:DxcSpirv="$dxc" -p:Dxc= -p:SpirvCross=none -p:RequiredShaders=spirv \
    -p:StripSymbols=false -p:NativeDebugSymbols=true \
    -p:CppCompilerAndLinker="$work/tools/capture-link.sh" -nologo -v:minimal
[[ -f $capture/managed.o ]] || { echo "the publish captured no managed object ($capture)" >&2; exit 1; }

echo "--- link the title"
archives=()
for a in "$runtime"/*.a; do
    [[ ${a##*/} == libz.a ]] || archives+=("$a")   # RADV's archive has zlib already
done
bash "$work_root/tools/link-title.sh" --title-id PPSA99216 --name "MDK" \
    --out "$out_root/ps5-dist" --keep-elf "$out_root/symbols/mdk.elf" \
    "$capture/managed.o" "$runtime/libbootstrapper.o" "$sdl" "${archives[@]}"
echo "==> MDK: $out_root/ps5-dist/PPSA99216/ (install at /data/homebrew/PPSA99216/ beside the game's TRAVERSE, FALL3D, STREAM, MISC)"

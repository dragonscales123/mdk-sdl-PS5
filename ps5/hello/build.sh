#!/usr/bin/env bash
# MDK PS5 - build the hello title (step E2): C# compiled by NativeAOT, linked
# with the PS5 runtime from nativeaot/build-runtime.sh, as PPSA99216.
#
#   bash build.sh
#
# Run in WSL after nativeaot/build-runtime.sh. Builds in ~/mdk-ps5/hello (a
# copy of this folder), then writes ps5/ps5-dist/PPSA99216/
# and ps5/symbols/hello.elf.
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
work_root=$(cd -- "$here/.." && pwd)     # ps5
work=${MDK_PS5_WORK:-$HOME/mdk-ps5}
runtime=$work/runtime-ps5/lib
[[ -f $runtime/libRuntime.WorkstationGC.a ]] ||
    { echo "no PS5 runtime in $runtime: run nativeaot/build-runtime.sh first" >&2; exit 2; }

# The project, copied out of the repo (obj/ and bin/ are big and churn).
proj=$work/hello
mkdir -p "$proj" "$work/tools"
cp "$here/Hello.csproj" "$here/Program.cs" "$proj/"
cp "$work_root/tools/capture-link.sh" "$work/tools/capture-link.sh"
chmod +x "$work/tools/capture-link.sh"

capture=$work/build/hello-capture
rm -rf "$capture"
# ILC's compile and link steps skip themselves when their outputs are up to date,
# and then the capture sees nothing: clear the previous native outputs first.
rm -rf "$proj/obj/Release/net10.0/linux-x64/native" "$proj/bin/Release/net10.0/linux-x64/publish"
echo "--- dotnet publish (NativeAOT, linux-x64 managed code)"
MDK_CAPTURE_DIR=$capture dotnet publish "$proj/Hello.csproj" -c Release -r linux-x64 \
    -p:CppCompilerAndLinker="$work/tools/capture-link.sh" -nologo -v:minimal
[[ -f $capture/managed.o ]] || { echo "the publish captured no managed object ($capture)" >&2; exit 1; }
# The managed object holds the program (and no main: that is the bootstrapper's).
if llvm-nm-20 --defined-only "$capture/managed.o" 2>/dev/null | grep -q ' T main$'; then
    echo "the captured object defines main: it is a bootstrapper, not the managed code ($capture/inputs.txt)" >&2
    exit 1
fi
echo "ILC's link inputs (for reference):"
sed 's/^/  /' "$capture/inputs.txt"

echo "--- link the title"
# Not .NET's libz.a: RADV's archive (linked whole) already has zlib 1.3.1, and
# .NET's zlib-ng is built zlib-compatible, so the same names would be defined twice.
archives=()
for a in "$runtime"/*.a; do
    [[ ${a##*/} == libz.a ]] || archives+=("$a")
done
bash "$work_root/tools/link-title.sh" --title-id PPSA99216 --name "MDK PS5 (hello)" \
    --out "$work_root/ps5-dist" --keep-elf "$work_root/symbols/hello.elf" \
    "$capture/managed.o" "$runtime/libbootstrapper.o" "${archives[@]}"
echo "==> install ps5-dist/PPSA99216/ at /data/homebrew/PPSA99216/ and launch it; it writes /app0/hello.log"

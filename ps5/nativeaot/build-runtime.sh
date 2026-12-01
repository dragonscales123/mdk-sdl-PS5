#!/usr/bin/env bash
# MDK PS5 - build .NET NativeAOT's native runtime for the PS5 (step E2).
#
#   bash build-runtime.sh
#
# Run in WSL. It
#   1. fetches dotnet/runtime at the tag of the installed .NET runtime
#      (dotnet --list-runtimes, e.g. v10.0.15), only the native sources it
#      needs, into ~/mdk-ps5/dotnet-runtime;
#   2. applies patches/runtime-ps5.patch (GC memory from ps5_vrange_*, the
#      module handle from the image bounds, thread names, no AsmOffsets.cs);
#   3. configures this folder's CMakeLists.txt with the payload SDK's
#      prospero.cmake as FreeBSD, with native TLS (tls_init.c fills it) and
#      IEEE denormals (as PS5_Vulkan's compiler wrapper);
#   4. builds the runtime's static libraries and the bootstrapper, and puts
#      them in ~/mdk-ps5/runtime-ps5/.
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
first_dir() { local d; for d in "$@"; do [[ -n $d && -d $d ]] && { echo "$d"; return; }; done; echo "${1:-}"; }
sdk=${PS5_PAYLOAD_SDK:-$(first_dir "$HOME/bluedragon-ps5/PS5_VulkanTemplate/.deps/native/ps5-payload-sdk" \
    "$HOME/bluedragon-ps5/PS5_PayloadSDK/host")}
work=${MDK_PS5_WORK:-$HOME/mdk-ps5}
src=$work/dotnet-runtime
build=$work/build/runtime
out=$work/runtime-ps5

[[ -f $sdk/toolchain/prospero.cmake ]] || { echo "no payload SDK at $sdk (set PS5_PAYLOAD_SDK)" >&2; exit 2; }
[[ -f $sdk/target/include/ps5platform/shm.h ]] ||
    { echo "$sdk has no ps5platform/shm.h (needs the PS5_PayloadSDK fork's platform layer)" >&2; exit 2; }
for tool in git cmake ninja python3 dotnet; do
    command -v $tool > /dev/null || { echo "missing $tool (sudo apt install git cmake ninja-build python3)" >&2; exit 2; }
done

# The runtime's build looks for llvm-ar, llvm-nm, llvm-readelf... without a
# version suffix (eng/native/configuretools.cmake); Ubuntu's llvm-20 keeps
# those names in its own bin folder and only puts llvm-ar-20 and so on on PATH.
llvm_bin=$(llvm-config-20 --bindir 2>/dev/null || true)
[[ -n $llvm_bin && -x $llvm_bin/llvm-ar ]] || llvm_bin=/usr/lib/llvm-20/bin
[[ -x $llvm_bin/llvm-ar ]] || { echo "no LLVM 20 tools in $llvm_bin (sudo apt install llvm-20)" >&2; exit 2; }
export PATH="$llvm_bin:$PATH"

version=${DOTNET_RUNTIME_VERSION:-$(dotnet --list-runtimes | awk '$1 == "Microsoft.NETCore.App" { v = $2 } END { print v }')}
[[ -n $version ]] || { echo "no Microsoft.NETCore.App runtime found (dotnet --list-runtimes)" >&2; exit 2; }
echo "payload SDK:    $sdk"
echo ".NET runtime:   v$version"
echo "work folder:    $work"

# 1. The sources (sparse: about 60 MB of the native parts).
mkdir -p "$work"
if [[ ! -d $src/.git ]]; then
    git clone --depth 1 -b "v$version" --filter=blob:none --sparse https://github.com/dotnet/runtime "$src"
fi
have=$(git -C "$src" describe --tags --exact-match 2>/dev/null || true)
[[ $have == "v$version" ]] || { echo "$src is at '$have', not v$version: remove it to fetch again" >&2; exit 2; }
git -C "$src" sparse-checkout set --no-cone \
    /src/coreclr/nativeaot/ /src/coreclr/gc/ /src/coreclr/inc/ /src/coreclr/pal/inc/ /src/coreclr/minipal/ \
    /src/coreclr/runtime/ /src/coreclr/gcinfo/ /src/coreclr/debug/inc/ /src/coreclr/unwinder/ \
    /src/coreclr/utilcode/ /src/coreclr/scripts/ /src/coreclr/vm/amd64/ /src/coreclr/vm/gcinfodecoder.cpp \
    /src/coreclr/vm/yieldprocessornormalizedshared.cpp /src/coreclr/vm/ClrEtwAll.man \
    /src/coreclr/vm/ClrEtwAllMeta.lst '/src/coreclr/*.cmake' /src/coreclr/CMakeLists.txt \
    /src/native/ /eng/native/ /eng/Versions.props /global.json

# 2. The PS5 changes (applied once; an applied patch is left alone).
# A newer patch replaces the one applied before: the checkout goes back to
# the tag first (the patch's sha256 is recorded in the checkout's .git).
patch=$here/patches/runtime-ps5.patch
patch_sum=$(sha256sum "$patch" | cut -d' ' -f1)
applied=$src/.git/mdk-ps5-patch.sha256
if [[ -f $applied && $(cat "$applied") == "$patch_sum" ]]; then
    echo "runtime-ps5.patch: already applied"
else
    git -C "$src" checkout -- .
    git -C "$src" apply --whitespace=nowarn "$patch"
    echo "$patch_sum" > "$applied"
    echo "runtime-ps5.patch: applied (${patch_sum:0:12})"
fi

# 3. Configure. A build tree is tied to its toolchain and runtime version.
stamp="$sdk|$version|$(sha256sum "$patch" "$here/CMakeLists.txt" "$here/libs/CMakeLists.txt" "$here/ps5-tryrun.cmake" | sha256sum)"
if [[ -f $build/mdk-stamp.txt && $(cat "$build/mdk-stamp.txt") != "$stamp" ]]; then
    echo "toolchain, version or build files changed: starting $build afresh"
    rm -rf "$build"
fi
mkdir -p "$build"
flags="-fno-emulated-tls -fdenormal-fp-math=ieee"
if [[ ! -f $build/build.ninja ]]; then
    cmake -S "$here" -B "$build" -G Ninja \
        -C "$here/ps5-tryrun.cmake" \
        -DCMAKE_TOOLCHAIN_FILE="$sdk/toolchain/prospero.cmake" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_VERBOSE_MAKEFILE=OFF \
        -DDOTNET_RUNTIME_DIR="$src" -DDOTNET_RUNTIME_VERSION="$version" \
        -DCLR_CMAKE_HOST_ARCH=x64 -DCLR_CMAKE_TARGET_ARCH=x64 -DCLR_CMAKE_TARGET_OS=freebsd \
        -DCMAKE_C_FLAGS="$flags" -DCMAKE_CXX_FLAGS="$flags" -DCMAKE_ASM_FLAGS="$flags" \
        > "$build/configure.log" 2>&1 || { tail -40 "$build/configure.log"; echo "configure failed: $build/configure.log" >&2; exit 1; }
fi
echo "$stamp" > "$build/mdk-stamp.txt"

# 4. Build and collect.
targets=(Runtime.WorkstationGC bootstrapper stdc++compat aotminipal standalonegc-disabled Runtime.VxsortDisabled
    eventpipe-disabled System.Native-Static System.IO.Compression.Native-Static)
cmake --build "$build" --target "${targets[@]}" ${BUILD_JOBS:+-j "$BUILD_JOBS"}

rm -rf "$out"
mkdir -p "$out/lib"
for archive in $(find "$build" -name '*.a' -not -path '*/CMakeFiles/*'); do
    cp "$archive" "$out/lib/"
done
cp "$(find "$build/nativeaot/Bootstrap/base" -name 'main.cpp.o' -path '*bootstrapper.dir*' | head -1)" "$out/lib/libbootstrapper.o"
printf 'dotnet/runtime v%s\npatch sha256 %s\nsdk %s\n' "$version" "$(sha256sum "$patch" | cut -d' ' -f1)" "$sdk" > "$out/BUILD-INFO.txt"
echo "==> NativeAOT runtime for the PS5 in $out/lib:"
ls -1 "$out/lib"

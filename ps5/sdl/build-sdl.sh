#!/usr/bin/env bash
# MDK PS5 - build SDL3 for the PS5 (step E3): release 3.4.14 at rexglue-sdk-PS5's
# pinned commit, with rexglue's PS5 backends (patches/sdl-ps5.patch) and SDL's
# GPU API on Vulkan. Writes ~/mdk-ps5/sdl-ps5/lib/libSDL3.a.
#
#   bash build-sdl.sh
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
first_dir() { local d; for d in "$@"; do [[ -n $d && -d $d ]] && { echo "$d"; return; }; done; echo "${1:-}"; }
sdk=${PS5_PAYLOAD_SDK:-$(first_dir "$HOME/bluedragon-ps5/PS5_VulkanTemplate/.deps/native/ps5-payload-sdk" \
    "$HOME/bluedragon-ps5/PS5_PayloadSDK/host")}
work=${MDK_PS5_WORK:-$HOME/mdk-ps5}
src=$work/sdl3
build=$work/build/sdl
out=$work/sdl-ps5
commit=147a8ee32dbf9ac02f3794964490687b6bbda1bc   # SDL 3.4.14 (rexglue-sdk-PS5 thirdparty/sdl3)

[[ -f $sdk/toolchain/prospero.cmake ]] || { echo "no payload SDK at $sdk (set PS5_PAYLOAD_SDK)" >&2; exit 2; }
for tool in git cmake ninja; do
    command -v $tool > /dev/null || { echo "missing $tool" >&2; exit 2; }
done

if [[ ! -d $src/.git ]]; then
    git init -q "$src"
    git -C "$src" remote add origin https://github.com/libsdl-org/SDL
fi
if [[ $(git -C "$src" rev-parse HEAD 2>/dev/null) != "$commit" ]]; then
    git -C "$src" fetch -q --depth 1 origin "$commit"
    git -C "$src" checkout -q -f FETCH_HEAD
    rm -f "$src/.git/mdk-ps5-patch.sha256"
fi
# patches/: rexglue's sdl-ps5.patch (the PS5 backends) and ours on top
# (sdl-ps5-gpu.patch: SDL_GPU accepts the console's RADV). All applied
# afresh whenever any of them changes.
patches=("$here"/patches/sdl-ps5.patch "$here"/patches/sdl-ps5-gpu.patch)
patch_sum=$(cat "${patches[@]}" | sha256sum | cut -d' ' -f1)
if [[ $(cat "$src/.git/mdk-ps5-patch.sha256" 2>/dev/null) != "$patch_sum" ]]; then
    git -C "$src" checkout -q -- .
    git -C "$src" clean -qfd
    for patch in "${patches[@]}"; do
        git -C "$src" apply --whitespace=nowarn "$patch"
        echo "${patch##*/}: applied"
    done
    echo "$patch_sum" > "$src/.git/mdk-ps5-patch.sha256"
fi

stamp="$sdk|$patch_sum|$(sha256sum "$here/CMakeLists.txt" | cut -d' ' -f1)"
if [[ -f $build/mdk-stamp.txt && $(cat "$build/mdk-stamp.txt") != "$stamp" ]]; then
    rm -rf "$build"
fi
mkdir -p "$build"
if [[ ! -f $build/build.ninja ]]; then
    cmake -S "$here" -B "$build" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$sdk/toolchain/prospero.cmake" -DCMAKE_BUILD_TYPE=Release \
        -DSDL_SOURCE_DIR="$src" -DCMAKE_C_FLAGS="-fdenormal-fp-math=ieee" \
        > "$build/configure.log" 2>&1 || { tail -40 "$build/configure.log"; echo "configure failed: $build/configure.log" >&2; exit 1; }
    grep -E "^--   (GPU|Video|GPU drivers|Audio drivers|Joystick drivers)" "$build/configure.log" || true
fi
echo "$stamp" > "$build/mdk-stamp.txt"
cmake --build "$build" ${BUILD_JOBS:+-j "$BUILD_JOBS"}

rm -rf "$out"
mkdir -p "$out/lib"
cp "$build/sdl3/libSDL3.a" "$out/lib/"
echo "==> SDL3 for the PS5: $out/lib/libSDL3.a"

#!/usr/bin/env bash
# MDK PS5 - build the runtime probe as a title (PPSA99216) with the same link
# recipe as the re:Blue / Fable II titles (Fable-2-RecompPS5 ps5/link-title.sh),
# so what works here works for the real port.
#
#   bash build.sh [--copy-to DIR]
#
# Run in WSL. Uses the shared toolchain in ~/bluedragon-ps5 (or PS5_PAYLOAD_SDK
# and PS5_VULKAN_DIR). Writes build/PPSA99216/ next to this script and, with
# --copy-to (default: the ps5-dist folder of this ps5 folder), copies it there.
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
work_root=$(cd -- "$here/../.." && pwd)     # ps5
first_dir() { local d; for d in "$@"; do [[ -n $d && -d $d ]] && { echo "$d"; return; }; done; echo "${1:-}"; }
sdk=${PS5_PAYLOAD_SDK:-$(first_dir "$HOME/bluedragon-ps5/PS5_VulkanTemplate/.deps/native/ps5-payload-sdk" \
    "$HOME/bluedragon-ps5/PS5_PayloadSDK/host")}
vulkan=${PS5_VULKAN_DIR:-$(first_dir "$HOME/bluedragon-ps5/PS5_Vulkan")}
title_id=PPSA99216
copy_to=$work_root/ps5-dist
while (($#)); do
    case $1 in
        --copy-to) copy_to=$2; shift 2 ;;
        *) echo "usage: ${0##*/} [--copy-to DIR]" >&2; exit 2 ;;
    esac
done
echo "payload SDK: $sdk"
echo "PS5_Vulkan:  $vulkan"
archive=$vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a
tool=$vulkan/build/host/ps5-native-tool
native=$vulkan/tooling/native
for file in "$sdk/bin/prospero-lld" "$archive" "$tool" "$vulkan/tools/radv-link.sh" "$vulkan/runtime/libc.prx"; do
    [[ -e $file ]] || { echo "missing $file" >&2; exit 2; }
done

build=$here/build
rm -rf "$build"
mkdir -p "$build/obj" "$build/stubs"
export PS5_CLANG=${PS5_CLANG:-$(command -v clang-20 || command -v clang || true)}
cc() { PS5_PAYLOAD_SDK="$sdk" sh "$vulkan/tooling/prospero-clang18" "$@"; }

# The probe. -fno-emulated-tls comes after the wrapper's -femulated-tls, so it
# wins: the point is native ELF TLS, as .NET's compiler emits it.
cc -std=c11 -O1 -g -fno-emulated-tls -c "$here/probe.c" -o "$build/obj/probe.o"
cc -std=c11 -O2 -g -fno-emulated-tls -c "$here/tls_init.c" -o "$build/obj/tls_init.o"
# Threads the title starts go through tls_init.c's trampoline (TLS image copy).
objcopy=$(command -v "$sdk/bin/llvm-objcopy" llvm-objcopy-20 llvm-objcopy 2>/dev/null | head -1 || true)
[[ -n $objcopy ]] || { echo "no llvm-objcopy (apt install llvm-20)" >&2; exit 2; }
"$objcopy" --redefine-sym pthread_create=mdk_pthread_create "$build/obj/probe.o"
cc -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$native/app_crt.cpp" -o "$build/obj/app_crt.o"
stub() {
    cc -std=c11 -O2 -fPIC -c "$vulkan/$2" -o "$build/obj/${1}_stub.o"
    "$sdk/bin/prospero-lld" --shared -soname "${1}.prx" -o "$build/stubs/${1}.so" "$build/obj/${1}_stub.o"
}
stub libSceAgc vendor/ps5/sdk/stubs/agc_canary_link_stub.c
stub libSceAgcDriver vendor/ps5/sdk/stubs/agc_driver_canary_link_stub.c

# shellcheck source=/dev/null
source "$vulkan/tools/radv-link.sh"
radv_link_recipe "$vulkan" "$sdk" "$archive" || exit 2

# PS5_Vulkan's layout (tooling/native/ps5-pie.ld) puts .tdata/.tbss in the data
# segment but has no PT_TLS program header, so lld refuses native TLS ("has an
# STT_TLS symbol but doesn't have a PT_TLS segment"). ps5-native-tool builds the
# console's TLS segment from the TLS sections (sce_module_writer.cpp,
# write_executable), so a copy of the layout with a TLS header is all it takes.
ld_dir=$build/ld
mkdir -p "$ld_dir"
patched=() search=()
for ((i = 0; i < ${#radv_linker_script[@]}; i++)); do
    case ${radv_linker_script[i]} in
        -T) script=${radv_linker_script[++i]}; cp "$script" "$ld_dir/"; patched+=(-T "$ld_dir/${script##*/}") ;;
        -L) search+=("${radv_linker_script[++i]}") ;;
        *) patched+=("${radv_linker_script[i]}") ;;
    esac
done
for dir in "${search[@]}"; do
    [[ -f $dir/ps5-pie.ld && ! -e $ld_dir/ps5-pie.ld ]] || continue
    # .tdata/.tbss also move up to just after .dynamic: ps5-native-tool sizes
    # the data segment's file part from the ordinary sections only, so a
    # .tdata after .data fell in the zero-filled tail and every thread's TLS
    # started from zeros (probe 1).
    sed -e 's/^\( *\)dynamic PT_DYNAMIC FLAGS (0x6);/&\n\1tls PT_TLS FLAGS (0x4);/' \
        -e '/^ *\.tdata : /d' -e '/^ *\.tbss : /d' \
        -e 's/^\( *\)} : data : dynamic$/&\n\1.tdata : { KEEP(*(.tdata.mdk_anchor)) *(.tdata .tdata.*) } : data : tls\n\1.tbss : { *(.tbss .tbss.*) } : data : tls/' \
        "$dir/ps5-pie.ld" > "$ld_dir/ps5-pie.ld"
    # The console's loader never copies the TLS image in (probe 2): tls_init.c
    # does, from these addresses (ordinary symbols, relative to .dynamic).
    cat >> "$ld_dir/ps5-pie.ld" <<'LD'

/* MDK PS5: the TLS initialisation image as ordinary (non-TLS) addresses (tls_init.c). */
PROVIDE_HIDDEN(__mdk_tdata_image = ADDR(.dynamic) + (ADDR(.tdata) - ADDR(.dynamic)));
PROVIDE_HIDDEN(__mdk_tdata_image_end = ADDR(.dynamic) + (ADDR(.tdata) + SIZEOF(.tdata) - ADDR(.dynamic)));
LD
done
grep -q 'PT_TLS' "$ld_dir/ps5-pie.ld" && grep -q '\.tbss .* : data : tls' "$ld_dir/ps5-pie.ld" ||
    { echo "could not add a TLS segment to ps5-pie.ld (layout changed?)" >&2; exit 2; }
radv_linker_script=("${patched[@]}" -L "$ld_dir")
for dir in "${search[@]}"; do radv_linker_script+=(-L "$dir"); done

"$sdk/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr --error-limit=0 "${radv_link_flags[@]}" \
    --version-script "$native/app-symbols.map" --exclude-libs=ALL \
    -e _start -o "$build/probe.elf" \
    "$build/obj/app_crt.o" "$build/obj/probe.o" "$build/obj/tls_init.o" \
    "$build/stubs/libSceAgc.so" "$build/stubs/libSceAgcDriver.so" \
    "${radv_link_inputs[@]}" \
    --as-needed "$sdk"/target/lib/*.so

# What the probe's TLS turned into after linking (relaxations show here).
readelf=$(command -v "$sdk/bin/llvm-readelf" llvm-readelf-20 llvm-readelf readelf 2>/dev/null | head -1 || true)
echo "--- TLS in the linked ELF"
"${readelf:-false}" -lW "$build/probe.elf" | grep -E "TLS|Type" || true
"${readelf:-false}" -rW "$build/probe.elf" | grep -iE "TPOFF|DTPMOD|DTPOFF|tls_get_addr" | head -20 || true

null_imports=$(comm -23 \
    <("$sdk/bin/llvm-nm" -D --undefined-only "$build/probe.elf" | awk '$1 == "U" { sub(/@.*/, "", $2); print $2 }' | sort -u) \
    <(for library in "$sdk"/target/lib/*.so "$build/stubs/"*.so; do
        case ${library##*/} in libkernel_sys.so | libScePosixForWebKit.so) continue ;; esac
        "$sdk/bin/llvm-nm" -D --defined-only "$library" 2>/dev/null | awk '{ print $NF }'
    done | sort -u))
[[ -z $null_imports ]] || echo "WARNING: imports no module exports (null at run time): ${null_imports//$'\n'/ }" >&2

"$tool" link --in "$build/probe.elf" --out "$build/eboot.elf" \
    --stub-dir "$sdk/target/lib" --stub "$build/stubs/libSceAgc.so" \
    --stub "$build/stubs/libSceAgcDriver.so" --module-sdk 0x02000009 \
    --companion-sdk 0x08050001 --file-name eboot.elf

app=$build/$title_id
mkdir -p "$app/sce_sys" "$app/sce_module"
"$tool" self --sign --in "$build/eboot.elf" --out "$app/eboot.bin" --magic 0x1D3D154F
"$tool" self --inspect --file "$app/eboot.bin" > /dev/null
cp "$work_root/sce_sys/param.json" "$work_root/sce_sys/icon0.png" "$app/sce_sys/"
(cd "$vulkan/runtime" && sha256sum --check --strict --quiet libc.prx.sha256)
cp "$vulkan/runtime/libc.prx" "$app/sce_module/libc.prx"

if [[ -n $copy_to ]]; then
    mkdir -p "$copy_to"
    rm -rf "$copy_to/$title_id"
    cp -r "$app" "$copy_to/"
    mkdir -p "$work_root/symbols"
    cp "$build/probe.elf" "$work_root/symbols/runtime-probe.elf"
    echo "copied to $copy_to/$title_id"
fi
sha256sum "$app/eboot.bin"
echo "==> runtime probe built. Install the title folder at /data/homebrew/$title_id/ and launch it."

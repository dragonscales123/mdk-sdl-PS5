#!/usr/bin/env bash
# MDK PS5 - link a title from objects and archives, and package its folder.
#
#   link-title.sh --title-id PPSA99216 --name "MDK" --out DIR [--keep-elf PATH] INPUT...
#
# INPUT: object files (.o) and static archives (.a). The recipe is the one the
# re:Blue / Fable II titles use (Fable-2-RecompPS5 ps5/link-title.sh), with
# what the runtime probes showed a native-TLS title needs:
#   - a patched copy of PS5_Vulkan's ps5-pie.ld: a PT_TLS header, .tdata/.tbss
#     right after .dynamic, the TLS image and the image bounds as ordinary
#     symbols (__mdk_tdata_image*, __mdk_image_base/_end);
#   - tls_init.c, which copies the TLS image into every thread's block (the
#     console's loader leaves it zero), with every input's pthread_create
#     renamed to its trampoline (copies of the inputs, never the originals).
# Writes DIR/<title id>/ (eboot.bin, sce_sys/, sce_module/) and, with
# --keep-elf, the unstripped ELF for symbolizing.
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
work_root=$(cd -- "$here/.." && pwd)     # ps5
first_dir() { local d; for d in "$@"; do [[ -n $d && -d $d ]] && { echo "$d"; return; }; done; echo "${1:-}"; }
sdk=${PS5_PAYLOAD_SDK:-$(first_dir "$HOME/bluedragon-ps5/PS5_VulkanTemplate/.deps/native/ps5-payload-sdk" \
    "$HOME/bluedragon-ps5/PS5_PayloadSDK/host")}
vulkan=${PS5_VULKAN_DIR:-$(first_dir "$HOME/bluedragon-ps5/PS5_Vulkan")}

title_id= name= out= keep_elf=
inputs=()
while (($#)); do
    case $1 in
        --title-id) title_id=$2; shift 2 ;;
        --name) name=$2; shift 2 ;;
        --out) out=$2; shift 2 ;;
        --keep-elf) keep_elf=$2; shift 2 ;;
        -*) echo "link-title.sh: unknown option $1" >&2; exit 2 ;;
        *) inputs+=("$1"); shift ;;
    esac
done
[[ -n $title_id && -n $name && -n $out && ${#inputs[@]} -gt 0 ]] ||
    { echo "usage: link-title.sh --title-id ID --name NAME --out DIR [--keep-elf PATH] INPUT..." >&2; exit 2; }

archive=$vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a
tool=$vulkan/build/host/ps5-native-tool
native=$vulkan/tooling/native
for file in "$sdk/bin/prospero-lld" "$archive" "$tool" "$vulkan/tools/radv-link.sh" "$vulkan/runtime/libc.prx"; do
    [[ -e $file ]] || { echo "link-title.sh: missing $file" >&2; exit 2; }
done
objcopy=$(command -v "$sdk/bin/llvm-objcopy" llvm-objcopy-20 llvm-objcopy 2>/dev/null | head -1 || true)
nm=$(command -v "$sdk/bin/llvm-nm" llvm-nm-20 llvm-nm 2>/dev/null | head -1 || true)
[[ -n $objcopy && -n $nm ]] || { echo "link-title.sh: needs llvm-objcopy and llvm-nm (sudo apt install llvm-20)" >&2; exit 2; }

link=$(mktemp -d "${TMPDIR:-/tmp}/mdk-link.XXXXXX")
trap 'rm -rf -- "$link"' EXIT
mkdir -p "$link/obj" "$link/stubs" "$link/in" "$link/ld"
export PS5_CLANG=${PS5_CLANG:-$(command -v clang-20 || command -v clang || true)}
cc() { PS5_PAYLOAD_SDK="$sdk" sh "$vulkan/tooling/prospero-clang18" "$@"; }

cc -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$native/app_crt.cpp" -o "$link/obj/app_crt.o"
cc -std=c11 -O2 -g -fno-emulated-tls -c "$here/tls_init.c" -o "$link/obj/tls_init.o"
# libc functions .NET's System.Native calls that no console module exports.
cc -std=c11 -O2 -g -c "$here/ps5_libc_shim.c" -o "$link/obj/ps5_libc_shim.o"
# The title's start and end (splash screen, closing through the shell; boot.txt).
cc -std=c11 -O2 -g -c "$here/ps5_title.c" -o "$link/obj/ps5_title.o"
# .NET's cryptography without OpenSSL: SHA-256 and random bytes (the rest unsupported).
cc -std=c11 -O2 -g -c "$here/ps5_crypto.c" -o "$link/obj/ps5_crypto.o"
stub() {
    cc -std=c11 -O2 -fPIC -c "$vulkan/$2" -o "$link/obj/${1}_stub.o"
    "$sdk/bin/prospero-lld" --shared -soname "${1}.prx" -o "$link/stubs/${1}.so" "$link/obj/${1}_stub.o"
}
stub libSceAgc vendor/ps5/sdk/stubs/agc_canary_link_stub.c
stub libSceAgcDriver vendor/ps5/sdk/stubs/agc_driver_canary_link_stub.c

# Copies of the inputs, their pthread_create calls going through tls_init.c.
objects=() archives=()
i=0
for input in "${inputs[@]}"; do
    [[ -f $input ]] || { echo "link-title.sh: no such input $input" >&2; exit 2; }
    copy=$link/in/$((i++))-${input##*/}
    cp "$input" "$copy"
    "$objcopy" --redefine-sym pthread_create=mdk_pthread_create "$copy"
    case $copy in
        *.a) archives+=("$copy") ;;
        *) objects+=("$copy") ;;
    esac
done

# shellcheck source=/dev/null
source "$vulkan/tools/radv-link.sh"
radv_link_recipe "$vulkan" "$sdk" "$archive" || exit 2

# The layout: PS5_Vulkan's, patched (see the header).
patched=() search=()
for ((j = 0; j < ${#radv_linker_script[@]}; j++)); do
    case ${radv_linker_script[j]} in
        -T) script=${radv_linker_script[++j]}; cp "$script" "$link/ld/"; patched+=(-T "$link/ld/${script##*/}") ;;
        -L) search+=("${radv_linker_script[++j]}") ;;
        *) patched+=("${radv_linker_script[j]}") ;;
    esac
done
for dir in "${search[@]}"; do
    [[ -f $dir/ps5-pie.ld && ! -e $link/ld/ps5-pie.ld ]] || continue
    sed -e 's/^\( *\)dynamic PT_DYNAMIC FLAGS (0x6);/&\n\1tls PT_TLS FLAGS (0x4);/' \
        -e '/^ *\.tdata : /d' -e '/^ *\.tbss : /d' \
        -e 's/^\( *\)} : data : dynamic$/&\n\1.tdata : { KEEP(*(.tdata.mdk_anchor)) *(.tdata .tdata.*) } : data : tls\n\1.tbss : { *(.tbss .tbss.*) } : data : tls/' \
        "$dir/ps5-pie.ld" > "$link/ld/ps5-pie.ld"
    cat >> "$link/ld/ps5-pie.ld" <<'LD'

/* MDK PS5: the TLS initialisation image as ordinary (non-TLS) addresses (tls_init.c). */
PROVIDE_HIDDEN(__mdk_tdata_image = ADDR(.dynamic) + (ADDR(.tdata) - ADDR(.dynamic)));
PROVIDE_HIDDEN(__mdk_tdata_image_end = ADDR(.dynamic) + (ADDR(.tdata) + SIZEOF(.tdata) - ADDR(.dynamic)));
/* MDK PS5: the image's bounds, the .NET runtime's module handle (PalUnix.cpp). */
PROVIDE_HIDDEN(__mdk_image_base = ADDR(.text));
PROVIDE_HIDDEN(__mdk_image_end = ADDR(.bss) + SIZEOF(.bss));
LD
done
grep -q 'PT_TLS' "$link/ld/ps5-pie.ld" && grep -q '\.tbss .* : data : tls' "$link/ld/ps5-pie.ld" ||
    { echo "link-title.sh: could not patch ps5-pie.ld (PS5_Vulkan's layout changed?)" >&2; exit 2; }
radv_linker_script=("${patched[@]}" -L "$link/ld")
for dir in "${search[@]}"; do radv_linker_script+=(-L "$dir"); done

# Large-model sections merged into the ordinary ones (as Fable's link-title.sh), in case an input uses them.
sed -i -e 's/\*(\.text \.text\.\*)/*(.text .text.* .ltext .ltext.*)/' \
    -e 's/\*(\.rodata \.rodata\.\*)/*(.rodata .rodata.* .lrodata .lrodata.*)/' \
    -e 's/\*(\.data \.data\.\*)/*(.data .data.* .ldata .ldata.*)/' \
    -e 's/\*(\.bss \.bss\.\*)/*(.bss .bss.* .lbss .lbss.*)/' "$link/ld/ps5-pie.ld"

# The shim's names stay local: a title may not export symbols (and a console
# module that defines one later must not be overridden from the title).
{
    printf '{\n    local:\n'
    "$nm" --defined-only -g "$link/obj/ps5_libc_shim.o" "$link/obj/ps5_title.o" "$link/obj/ps5_crypto.o" | awk 'NF == 3 { printf "        %s;\n", $3 }'
    printf '};\n'
} > "$link/shim-local.map"

# A readable copy of the managed code. The PS5 maps code execute-only, and
# .NET's runtime decodes managed instructions (the SIGFPE handler, epilogue
# checks when it suspends threads): it reads this copy (Ps5CodeMirror.h in
# the runtime patch). Two links: the first with a zero-filled copy of the
# right size, the second with the first link's code. The sizes match, so
# nothing moves and the copy is exact (checked below).
managed_size=$(python3 - "${objects[@]}" <<'PY_SIZE'
import struct, sys
total = 0
for path in sys.argv[1:]:
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 2:
        continue
    shoff, = struct.unpack_from("<Q", data, 0x28)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 0x3A)
    sections = [struct.unpack_from("<IIQQQQIIQQ", data, shoff + i * shentsize) for i in range(shnum)]
    strtab = sections[shstrndx][4]
    for name, _type, _flags, _addr, _off, size, *_ in sections:
        end = data.index(b"\0", strtab + name)
        if data[strtab + name:end] == b"__managedcode":
            total += size
print(total)
PY_SIZE
)
mirror_object() { # $1: the copy's bytes (a file)
    cat > "$link/mirror.S" <<ASM
        .section .rodata.mdk_codemirror,"a",@progbits
        .p2align 6
        .globl __mdk_codemirror
        .hidden __mdk_codemirror
        .globl __mdk_codemirror_end
        .hidden __mdk_codemirror_end
__mdk_codemirror:
        .incbin "$1"
__mdk_codemirror_end:
ASM
    cc -c "$link/mirror.S" -o "$link/obj/mirror.o"
}
link_pass() { # $1: output ELF
    "$sdk/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr --error-limit=0 "${radv_link_flags[@]}" \
        --version-script "$native/app-symbols.map" --version-script "$link/shim-local.map" --exclude-libs=ALL \
        --wrap=exit --wrap=_exit --wrap=_Exit --wrap=fcntl --wrap=write --wrap=SystemNative_InitializeTerminalAndSignalHandling --wrap=SystemNative_Stat --wrap=SystemNative_LStat \
        -e _start -o "$1" \
        "$link/obj/app_crt.o" "$link/obj/tls_init.o" "$link/obj/ps5_libc_shim.o" "$link/obj/ps5_title.o" \
        "$link/obj/ps5_crypto.o" \
        "$link/obj/mirror.o" "${objects[@]}" \
        --start-group "${archives[@]}" --end-group \
        "$link/stubs/libSceAgc.so" "$link/stubs/libSceAgcDriver.so" \
        "${radv_link_inputs[@]}" \
        --as-needed "$sdk"/target/lib/*.so
}
code_of() { # $1: ELF, $2: output: its __managedcode bytes plus 64 zero bytes
    if ((managed_size > 0)); then
        "$objcopy" -O binary --only-section=__managedcode "$1" "$2"
    else
        : > "$2"
    fi
    head -c 64 /dev/zero >> "$2"
}

head -c $((managed_size + 64)) /dev/zero > "$link/mirror-zero.bin"
mirror_object "$link/mirror-zero.bin"
link_pass "$link/pass1.elf"
code_of "$link/pass1.elf" "$link/mirror.bin"
(($(stat -c %s "$link/mirror.bin") == managed_size + 64)) ||
    { echo "link-title.sh: the linked managed code is $(($(stat -c %s "$link/mirror.bin") - 64)) bytes, the objects' $managed_size" >&2; exit 1; }
mirror_object "$link/mirror.bin"
elf=$link/title.elf
link_pass "$elf"
code_of "$elf" "$link/check.bin"
cmp -s "$link/mirror.bin" "$link/check.bin" ||
    { echo "link-title.sh: the managed code moved between the two links: its copy would be wrong" >&2; exit 1; }
((managed_size == 0)) || echo "link-title.sh: readable copy of the managed code: $managed_size bytes"

null_imports=$(comm -23 \
    <("$nm" -D --undefined-only "$elf" | awk '$1 == "U" { sub(/@.*/, "", $2); print $2 }' | sort -u) \
    <(for library in "$sdk"/target/lib/*.so "$link/stubs/"*.so; do
        case ${library##*/} in libkernel_sys.so | libScePosixForWebKit.so) continue ;; esac
        "$nm" -D --defined-only "$library" 2>/dev/null | awk '{ print $NF }'
    done | sort -u))
if [[ -n $null_imports ]]; then
    echo "link-title.sh: WARNING: imports no module a title loads exports (a call jumps to 0): ${null_imports//$'\n'/ }" >&2
fi

"$tool" link --in "$elf" --out "$link/eboot.elf" \
    --stub-dir "$sdk/target/lib" --stub "$link/stubs/libSceAgc.so" \
    --stub "$link/stubs/libSceAgcDriver.so" --module-sdk 0x02000009 \
    --companion-sdk 0x08050001 --file-name eboot.elf

app=$out/$title_id
mkdir -p "$app/sce_sys" "$app/sce_module"
"$tool" self --sign --in "$link/eboot.elf" --out "$app/eboot.bin" --magic 0x1D3D154F
"$tool" self --inspect --file "$app/eboot.bin" > /dev/null
python3 - "$work_root/sce_sys/param.json" "$app/sce_sys/param.json" "$title_id" "$name" <<'PY'
import json, sys
template, out, title_id, name = sys.argv[1:]
param = json.load(open(template))
param["titleId"] = title_id
param["conceptId"] = title_id[4:]
param["contentId"] = f"UP9000-{title_id}_00-MDKPS500000000"
param["localizedParameters"]["en-US"]["titleName"] = name
json.dump(param, open(out, "w"), indent=2)
PY
cp "$work_root/sce_sys/icon0.png" "$app/sce_sys/icon0.png"
(cd "$vulkan/runtime" && sha256sum --check --strict --quiet libc.prx.sha256)
cp "$vulkan/runtime/libc.prx" "$app/sce_module/libc.prx"
if [[ -n $keep_elf ]]; then
    mkdir -p "$(dirname "$keep_elf")"
    cp "$elf" "$keep_elf"
fi
printf '==> %s: %s (eboot.bin %s bytes, sha256 %s)\n' "$title_id" "$app" "$(stat -c %s "$app/eboot.bin")" \
    "$(sha256sum "$app/eboot.bin" | cut -d' ' -f1)"

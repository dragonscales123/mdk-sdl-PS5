#!/usr/bin/env bash
# MDK PS5 - stands in for the native linker in NativeAOT's publish
# (CppCompilerAndLinker): records the objects and archives ILC would link and
# copies its compiled object, then writes an empty output so the publish
# finishes. The real link is tools/link-title.sh.
#
# Capture folder: MDK_CAPTURE_DIR (inputs.txt, args.txt, and the object).
set -euo pipefail
dir=${MDK_CAPTURE_DIR:?set MDK_CAPTURE_DIR}
# ILC probes the linker (command -v, --version); answer those quietly.
for arg in "$@"; do
    [[ $arg == --version || $arg == -Wl,--version || $arg == -v ]] && { echo "capture-link (lld compatible)"; exit 0; }
done
mkdir -p "$dir"
printf '%s\n' "$@" > "$dir/args.txt"
: > "$dir/inputs.txt"
output=
prev=
for arg in "$@"; do
    if [[ $prev == -o ]]; then
        output=$arg
    fi
    case $arg in
        *.o | *.a) printf '%s\n' "$arg" >> "$dir/inputs.txt" ;;
    esac
    prev=$arg
done
# The managed code's object: ILC writes it to the project's obj/<config>/
# <tfm>/<rid>/native/ folder. The package's own objects (libbootstrapper.o in
# its runtimes/<rid>/native/ folder) are not it.
while read -r input; do
    case $input in
        *libbootstrapper*.o | */.nuget/* | */packages/*) ;;
        obj/*/native/*.o | */obj/*/native/*.o) cp "$input" "$dir/managed.o" ;;
    esac
done < "$dir/inputs.txt"
[[ -f $dir/managed.o ]] || { echo "capture-link: no managed object among the inputs (see $dir/args.txt)" >&2; exit 1; }
[[ -n $output ]] && : > "$output"
exit 0

#!/bin/sh
# Run from the project root on Linux or WSL.
set -eu
export TMPDIR="$PWD/.local/tmp"
ulimit -c 0
mkdir -p "$TMPDIR" build/preview
python3 -B tools/guest.py host
for unit in src/*.c tests/first_load.c; do
    clang -std=gnu11 -Wall -Wextra -Werror -O2 -DMKDD_GUEST -Isrc -c "$unit" -o "build/preview/$(basename "$unit" .c).o"
done
clang++ -fuse-ld=lld -pthread -Wl,--gc-sections,--wrap=fn_8000A260,@tools/guest_hooks.txt build/preview/*.o build/host/guest.a -o build/preview/smoke
build/preview/smoke "$@"

#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Headless Mesa display and GX renderer. Use system EGL or a host-only
# Mesa prefix at .local/egl-host/usr, independent of the PS5 SDK.
set -eu
ulimit -c 0
out=build/tests/gl
export TMPDIR="$PWD/.local/tmp" EGL_PLATFORM=surfaceless MESA_SHADER_CACHE_DISABLE=true
mkdir -p "$out" "$TMPDIR"
rt=.local/dd/gcn-recomp/runtime
inc="-Isrc -Iplatform -Iguest -I$rt -I$rt/gx -I$rt/gx/glad/include -I$out"
prefix="$PWD/.local/egl-host/usr"
if [ -e "$prefix/include/EGL/egl.h" ]; then
    export LD_LIBRARY_PATH="$prefix/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    export __EGL_VENDOR_LIBRARY_FILENAMES="$prefix/share/glvnd/egl_vendor.d/50_mesa.json"
    export LIBRARY_PATH="$prefix/lib/x86_64-linux-gnu${LIBRARY_PATH:+:$LIBRARY_PATH}"
    export C_INCLUDE_PATH="$prefix/include${C_INCLUDE_PATH:+:$C_INCLUDE_PATH}"
fi
python3 -B tools/gl_patch.py "$out/gx_gl.cpp" "$out/shader_keys.h"
clang -std=gnu11 -O2 $inc -c "$rt/gx/glad/src/gl.c" -o "$out/gl.o"
clang -std=gnu11 -O2 $inc -c platform/gl_display.c -o "$out/display.o"
clang -std=gnu11 -O2 $inc tests/gl_display_test.c src/ui.c "$out/gl.o" "$out/display.o" -lEGL -o "$out/display"
"$out/display"
MESA_GL_VERSION_OVERRIDE=3.3 "$out/display"
clang++ -std=c++20 -O2 $inc -ffunction-sections -fdata-sections -Wl,--gc-sections \
    tests/gl_render_test.cpp guest/gl_render.cpp "$out/gx_gl.cpp" "$rt/gx/shadergen.cpp" \
    "$out/gl.o" "$out/display.o" -lEGL -o "$out/render"
"$out/render" 1440 "$out/cache-$$.bin"
"$out/render" 2160 "$out/cache-$$.bin"
python3 -B tools/embed_controller.py
python3 -B tests/gl_hd_fixture.py "$out/hd-data"
for name in texpack texpng; do
    clang -std=gnu11 -O2 $inc -c "src/$name.c" -o "$out/$name.o"
done
clang++ -std=c++20 -O2 $inc -Ibuild/art -pthread -ffunction-sections -fdata-sections -Wl,--gc-sections \
    tests/gl_hd_test.cpp guest/gl_hd.cpp guest/hd.cpp guest/hd_image.cpp guest/player_icons.cpp \
    guest/prompts.cpp "$out/texpack.o" "$out/texpng.o" "$out/gl.o" "$out/display.o" -lEGL -o "$out/hd"
"$out/hd" "$out/hd-data"

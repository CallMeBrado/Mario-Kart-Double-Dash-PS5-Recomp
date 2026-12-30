#!/bin/sh
# All test output stays in the local project.
set -eu
ulimit -c 0
out=build/tests
export TMPDIR="$PWD/.local/tmp"
mkdir -p "$out" "$TMPDIR"
rt=.local/dd/gcn-recomp/runtime
flags="-O2 -Isrc -Iplatform -I$rt -ffunction-sections -fdata-sections -Wl,--gc-sections -pthread"
cc="clang -std=gnu11 $flags"
cxx="clang++ -std=c++20 $flags"
$cc tests/ui_test.c src/ui.c -o "$out/ui"
"$out/ui" "$out/test-$$.ini"
$cc tests/picture_test.c -o "$out/picture"
"$out/picture"
$cc tests/team_select.c src/online.c -o "$out/team_select"
"$out/team_select"
$cc tests/team_art.c src/team_art.c -o "$out/team_art"
"$out/team_art" "$out/fixture-$$.iso"
$cc tests/arena_preview.c src/course_preview.c -o "$out/arena_preview"
"$out/arena_preview" "$out/arena-$$.iso"
$cc tests/online_view.c src/ui.c src/online_view.c src/course_preview.c src/team_art.c -o "$out/online_view"
"$out/online_view"
$cxx -Iguest tests/menu_layout_test.cpp -o "$out/menu_layout"
"$out/menu_layout"
$cc tests/nameplates.c src/ui.c src/nameplates.c -o "$out/nameplates"
"$out/nameplates"
python3 -B online/test_server.py
python3 -B online/test_trials.py
python3 -B tests/net_client.py
$cc tests/diagnostics_test.c -o "$out/diagnostics"
"$out/diagnostics"
$cc tests/reports_test.c src/reports.c -o "$out/reports"
"$out/reports"
$cc -DMKDD_REPORTS_LOOPBACK tests/reports_test.c src/reports.c -o "$out/loopback"
"$out/loopback"
$cc tests/jpeg_test.c -lm -o "$out/jpeg"
"$out/jpeg"
$cc -DMKDD_GUEST tests/notice_test.c -o "$out/notices"
"$out/notices"
for name in pads tev finish_clock; do
    $cxx tests/"$name"_test.cpp -o "$out/$name"
    "$out/$name"
done
$cxx -Iguest tests/interpolate_test.cpp guest/interpolate.cpp -o "$out/interpolate"
"$out/interpolate"
$cxx -Iguest tests/gl_visibility_test.cpp -o "$out/gl_visibility"
"$out/gl_visibility"
$cxx -Iguest tests/gl_shadow_batch_test.cpp -o "$out/gl_shadow_batch"
"$out/gl_shadow_batch"
$cxx -Iguest tests/gl_particles_test.cpp -o "$out/gl_particles"
"$out/gl_particles"
python3 -B -c 'from pathlib import Path; from tools.guest import card_device; card_device(Path("build/tests"))'
$cxx -Iguest tests/save_card_test.cpp guest/save_card.cpp "$out/memcard.cpp" -Wl,--wrap=fsync -o "$out/save_card"
"$out/save_card"
python3 -B tools/embed_controller.py
$cxx -Iguest -Ibuild/art tests/player_icons_test.cpp guest/player_icons.cpp guest/prompts.cpp -o "$out/player_icons"
"$out/player_icons"
$cc tests/texpack_test.c src/texpack.c src/texpng.c -o "$out/texpack"
"$out/texpack" "$out/texpack-$$.zip"
$cxx -Iguest tests/texnames_test.cpp guest/texnames.cpp -o "$out/texnames"
"$out/texnames"
$cxx -Iguest tests/hd_slice_test.cpp -o "$out/hd_slice"
"$out/hd_slice"
python3 -B tests/hd_fixture.py "$out/hd-data"
for name in texpack texpng; do
    clang -std=gnu11 -O2 -Isrc -c "src/$name.c" -o "$out/$name.o"
done
$cxx -Iguest -Ibuild/art tests/hd_test.cpp guest/hd.cpp guest/hd_image.cpp \
    guest/player_icons.cpp guest/prompts.cpp "$out/texpack.o" "$out/texpng.o" -o "$out/hd_test"
"$out/hd_test" "$out/hd-data"
if grep -qw avx2 /proc/cpuinfo; then
    $cxx -mavx2 tests/tev_test.cpp -o "$out/tev_avx2"
    "$out/tev_avx2"
    $cxx -mavx2 tests/raster_test.cpp -o "$out/raster_avx2"
    "$out/raster_avx2"
    "$out/raster_avx2" wide
    "$out/raster_avx2" 2160
    "$out/raster_avx2" wide 2160
fi
$cxx tests/raster_test.cpp -o "$out/raster"
"$out/raster"
"$out/raster" wide
"$out/raster" 2160
"$out/raster" wide 2160
$cxx tests/audio_test.cpp platform/gcn_sound.cpp "$rt/audio.cpp" -o "$out/audio"
"$out/audio"
$cc tests/scanout_test.c -o "$out/scanout"
"$out/scanout"
sdk=.local/toolchain/sdk/target/include
$cc -idirafter "$sdk" tests/platform_test.c -o "$out/platform"
"$out/platform"
$cxx -idirafter "$sdk" tests/direct_memory_test.cpp -o "$out/physical"
"$out/physical"

"""Install the pinned PS5 OpenGL SDK and build its two-worker runtime.

Requires Python 3.11+, Mako, PyYAML, tar, patch (included in Git for Windows)
and the same Zig and PS5 payload SDK as tools/ps5.py. Requires gh to download
the release unless the expected tarball is already in .local/opengl.
"""
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DEST = Path(".local/opengl")
VERSION = "1.0.2"
ARCHIVE = f"ps5-opengl-sdk-{VERSION}.tar.gz"
SHA256 = "30d8e51dd062739b629346102be5932728ba714bc50b1bdcdf08306c8843d9a4"
PYTHON = [sys.executable, "-B"]


def run(*cmd, **kwargs):
    subprocess.run(cmd, check=True, **kwargs)


def extract(stage):
    archive = DEST / ARCHIVE
    if not archive.exists():
        run("gh", "release", "download", "v" + VERSION, "--repo",
            "JMUtechnologies/ps5-opengl", "--pattern", ARCHIVE, "-D", DEST)
    with archive.open("rb") as f:
        if hashlib.file_digest(f, "sha256").hexdigest() != SHA256:
            raise SystemExit(f"Incorrect SHA-256 for {archive}")
    # Only the SDK, license notices, flags and three source inputs are needed.
    files = ["sdk", "LICENSE", "LICENSES", "THIRD_PARTY_NOTICES.md", "runtime-config.txt",
             "sources/ps5-opengl.tar", "sources/mesa-26.2.0.tar.xz", "sources/opengnm-psbc.tar"]
    run("tar", "-xf", archive, "-C", stage, "--strip-components=1",
        *(f"ps5-opengl-sdk-{VERSION}/{f}" for f in files))


def prepare(stage):
    source = stage / "ps5-opengl"
    patch = shutil.which("patch")
    if not patch and os.name == "nt" and shutil.which("git"):
        patch = Path(shutil.which("git")).parents[1] / "usr/bin/patch.exe"
    if not patch or not Path(patch).is_file():
        raise SystemExit("GNU patch is required to apply the two SDK patches.")
    run("tar", "-xf", stage / "sources/ps5-opengl.tar", "-C", stage)
    deps = source / "third_party"
    deps.mkdir(exist_ok=True)
    run("tar", "-xf", stage / "sources/opengnm-psbc.tar", "-C", deps)
    run("tar", "-xf", stage / "sources/mesa-26.2.0.tar.xz", "-C", deps,
        "mesa-26.2.0/src", "mesa-26.2.0/include")
    for name, directory in [("mesa", "mesa-26.2.0"), ("opengnm-psbc", "opengnm-psbc")]:
        with (source / f"toolchain/{name}-ps5.patch").open("rb") as p:
            run(patch, "-s", "-f", "-p1", stdin=p, cwd=deps / directory)

    # Generate just the headers used by the EGL, screen and backend objects.
    mesa = deps / "mesa-26.2.0/src"
    gen = source / "build/mesa-ps5-probe/src"
    (gen / "util/format").mkdir(parents=True, exist_ok=True)
    (gen / "compiler").mkdir(exist_ok=True)
    fmt = mesa / "util/format"
    with (gen / "util/format/u_format_gen.h").open("wb") as f:
        run(*PYTHON, fmt / "u_format_table.py", fmt / "u_format.yaml", "--enums", stdout=f)
    run(*PYTHON, mesa / "compiler/builtin_types_h.py", gen / "compiler/builtin_types.h")

    psbc = deps / "opengnm-psbc"
    nir = psbc / "src/compiler/nir"
    for stem in ("nir_builder_opcodes", "nir_opcodes"):
        with (nir / f"{stem}.h").open("wb") as f:
            run(*PYTHON, nir / f"{stem}_h.py", stdout=f)
    for stem in ("nir_intrinsics", "nir_intrinsics_indices"):
        run(*PYTHON, nir / f"{stem}_h.py", "--out", nir / f"{stem}.h")
    # Use the SDK's exact register input order and its extra export constants.
    makefile = (psbc / "Makefile").read_text(encoding="utf-8")
    inputs = makefile.split("AMD_REGISTER_FILES =", 1)[1].split("\n\n", 1)[0]
    regs = re.findall(r"src/amd/registers/[\w-]+\.json", inputs)
    rule = makefile.split("src/amd/common/amdgfxregs.h:", 1)[1].split("\n\n", 1)[0]
    with (psbc / "src/amd/common/amdgfxregs.h").open("wb") as f:
        run(*PYTHON, "src/amd/registers/makeregheader.py", "--sort", "address",
            "--guard", "AMDGPUregs", *regs, cwd=psbc, stdout=f)
        for line in re.findall(r'@echo "(#define [^"]+)"', rule):
            f.write(("\n" + line + "\n").encode("ascii"))


def sample_storage(driver, output):
    """Use the SDK's linear sampler layout for explicitly read-only images."""
    source = (driver / "ps5_screen.c").read_text(encoding="utf-8")
    anchor = "   if (!ps5_resource_layout(templ, &size, &stride)) {"
    if source.count(anchor) != 1:
        raise RuntimeError("Unexpected PS5 OpenGL resource allocator")
    # The stock Mesa state tracker requests a render target as well as a
    # sampler. That reserves tiled staging space even for immutable mipmaps.
    # Change the local template before both layout and resource creation.
    hook = """   extern int mkdd_sampled_image(unsigned, unsigned, unsigned);
   struct pipe_resource sampled;
   if (templ && templ->target == PIPE_TEXTURE_2D &&
       templ->format == PIPE_FORMAT_R8G8B8A8_UNORM &&
       templ->nr_samples <= 1 && templ->nr_storage_samples <= 1 &&
       templ->array_size == 1 && templ->depth0 == 1 &&
       (templ->bind & PIPE_BIND_SAMPLER_VIEW) &&
       (templ->bind & PIPE_BIND_RENDER_TARGET) &&
       !(templ->bind & (PIPE_BIND_DISPLAY_TARGET | PIPE_BIND_DEPTH_STENCIL)) &&
       mkdd_sampled_image(1u + templ->last_level, templ->width0, templ->height0)) {
      sampled = *templ;
      sampled.bind &= ~PIPE_BIND_RENDER_TARGET;
      templ = &sampled;
   }
"""
    output.write_text(source.replace(anchor, hook + anchor), encoding="utf-8")
    return output


def rebuild(config, stage):
    source = stage / "ps5-opengl"
    lib = stage / "sdk/lib"
    cfg = json.loads(config.read_text(encoding="utf-8-sig"))
    zig, sdk = (Path(cfg[k]).resolve() for k in ("zig", "sdk"))
    cc = [zig, "clang", "-resource-dir", zig.parent / "lib", "-target", "x86_64-sie-ps5",
          "-fvisibility-nodllstorageclass=default", "-isysroot", sdk, "-isystem",
          sdk / "target/include", "-fno-stack-protector", "-fno-plt", "-femulated-tls",
          "-fdenormal-fp-math=ieee", "-march=znver2", "-fPIC",
          f"-fmacro-prefix-map={stage.as_posix()}=opengl"]
    flags = (stage / "runtime-config.txt").read_text().replace(
        "/home/runner/work/ps5-opengl/ps5-opengl", source.as_posix())
    _, common, psbc, core, runtime = flags.splitlines()
    cc += [flag for flag in common.split() if flag not in ("-g", "-Werror")]
    cc += ["-DHAVE_PTHREAD=1", "-DHAVE_STRUCT_TIMESPEC=1", "-Wno-unused-parameter",
           "-Wno-unused-function", "-Wno-missing-field-initializers"]
    # Follow Sunshine's 1 GiB pool and the SDK's two-worker build. Profiling
    # counters in the release driver cannot be shared across multiple workers.
    defines = [flag for flag in runtime.split() if not flag.startswith("-DPS5_DRAW_PROFILE=")]
    defines += ["-DPS5_NATIVE_PREP_WORKERS=2", "-DPS5_ASYNC_NATIVE_PREP=1",
                "-UPS5_RENDER_ARENA_BYTES", "-DPS5_RENDER_ARENA_BYTES=0x40000000u"]
    (stage / "defines.txt").write_text(" ".join(defines))
    driver = source / "src/gallium/ps5"
    cache = stage / "shader-cache-build-id.h"
    run(*PYTHON, source / "tools/shader-cache-build-id.py", cache, stage / "defines.txt",
        stage / "runtime-config.txt", driver / "ps5_screen.c", driver / "ps5_shader_cache.h",
        *sorted(lib.glob("*.a")))
    files = {
        source / "src/egl/ps5_egl.c": [
            "-DPS5_ENABLE_COMPRESSED_FALLBACK_CANDIDATE=1", "-DPS5_ENABLE_CORE_CONTEXT_CANDIDATE=1",
            "-Wno-unreachable-code-generic-assoc", "-I", source / "third_party/mesa-26.2.0/src/mesa"],
        sample_storage(driver, stage / "ps5_screen.c"): [
            *psbc.split(), *core.split(), "-I", source / "build/mesa-ps5-probe/src/compiler",
            "-I", source / "src/platform", "-include", cache],
        source / "src/platform/ps5_agc_runtime_backend.c": [
            "-I", source / "third_party/opengnm-psbc/libpsbc", "-Dmain=ps5_agc_gate2_run_sync",
            "-DAGC_TRIANGLE_SUBMIT=1", "-DAGC_RUNTIME_PACKAGES=1"]
    }

    def compile_one(src):
        obj = stage / (src.stem + ".o")
        run(*cc, *files[src], *defines, "-c", src, "-o", obj)
        return obj

    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:
        objects = list(pool.map(compile_one, files))
    run(zig, "ar", "r", lib / "libps5_opengl_core33.a", *objects)


def main():
    os.chdir(ROOT)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, default=Path(".local/guest.json"))
    parser.add_argument("--stock", action="store_true", help="Use the original 256 MiB runtime")
    args = parser.parse_args()
    for var in ("TEMP", "TMP", "TMPDIR", "ZIG_LOCAL_CACHE_DIR", "ZIG_GLOBAL_CACHE_DIR"):
        path = ROOT / ".local" / var.lower()
        path.mkdir(parents=True, exist_ok=True)
        os.environ[var] = str(path)
    os.environ["PYTHONUTF8"] = "1"
    DEST.mkdir(exist_ok=True)
    # Start with unmodified sources and libraries, even after a failed build.
    with tempfile.TemporaryDirectory(dir=DEST) as work:
        stage = Path(work).absolute().relative_to(ROOT)
        extract(stage)
        if not args.stock:
            prepare(stage)
            rebuild(args.config, stage)
        for name in ("sdk", "LICENSES"):
            shutil.copytree(stage / name, DEST / name, dirs_exist_ok=True)
        for name in ("LICENSE", "THIRD_PARTY_NOTICES.md"):
            shutil.copy2(stage / name, DEST / name)
    print(f"Installed PS5 OpenGL {VERSION} at {DEST / 'sdk'}",
          "(stock)" if args.stock else "(2 workers, 1 GiB, shader cache)")


if __name__ == "__main__":
    main()

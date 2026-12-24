"""Build a native homebrew title with Pokopia's Zig + PS5_Vulkan toolchain."""
# SPDX-License-Identifier: GPL-3.0-or-later
# Based on CallMeBrado/Pokopia-PS5-Recomp, ps5/build/winbuild.py.
import argparse
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[1]
WORK = Path("build/ps5/native")
TITLE = Path("build/title/PPSA94042")


def check_image(path):
    """Keep large state on the title heap. A large Z-A data segment broke boot."""
    with path.open("rb") as elf:
        header = elf.read(64)
        if header[:6] != b"\x7fELF\x02\x01" or len(header) != 64:
            raise ValueError(f"Not a little-endian ELF64 image: {path}")
        off = struct.unpack_from("<Q", header, 32)[0]
        stride, count = struct.unpack_from("<HH", header, 54)
        if stride != 56 or count == 0:
            raise ValueError("Unexpected program header layout")
        elf.seek(off)
        zero_fill, loads = 0, 0
        for _ in range(count):
            kind, flags, offset, va, pa, file_size, mem_size, align = struct.unpack(
                "<II6Q", elf.read(stride))
            if kind == 1:
                if mem_size < file_size:
                    raise ValueError("Invalid loadable segment")
                zero_fill += mem_size - file_size
                loads += 1
        if not loads or zero_fill > 32 * 1024 * 1024:
            raise ValueError(f"Unsafe launch image: {loads} load segments, "
                             f"{zero_fill:,} zero-fill bytes (32 MiB limit)")
        print(f"{path.name}: {loads} load segments, {zero_fill:,} zero-fill bytes", flush=True)


def run(*args):
    subprocess.run([str(x) for x in args], check=True)


def build(config, guest, opengl=False):
    cfg = json.loads(config.read_text(encoding="utf-8-sig"))
    sdk, zig = (Path(cfg[k]).resolve() for k in ("sdk", "zig"))
    tc = sdk.parent
    native = Path(cfg.get("vk_native", tc / "vk/native"))
    tool = Path(cfg.get("native_tool", tc / "ps5-native-tool.exe"))
    recipe = json.loads(Path(cfg.get("link_recipe", tc / "link-recipe.json")).read_text())
    lib = sdk / "target/lib"
    WORK.mkdir(parents=True, exist_ok=True)
    cc = [zig, "clang", "-resource-dir", zig.parent / "lib",
          "-target", "x86_64-sie-ps5", "-fvisibility-nodllstorageclass=default",
          "-isysroot", sdk, "-isystem", sdk / "target/include/c++/v1",
          "-isystem", sdk / "target/include", "-fno-stack-protector", "-fno-plt",
          "-femulated-tls", "-fdenormal-fp-math=ieee", "-O2", "-march=znver2",
          "-fPIC", "-funwind-tables", "-ffunction-sections", "-fdata-sections"]
    flags = ["-std=gnu11", "-D__ORBIS__", "-D__PROSPERO__", "-D_BSD_SOURCE=1",
             "-D_XOPEN_SOURCE=700", "-Isrc", "-Iplatform",
             "-Wall", "-Wextra"]
    tls = []
    if guest:
        import secure_transport
        import trust_roots
        tls.append(secure_transport.build("ps5", config))
        flags += ["-DMKDD_GUEST", "-DMKDD_WSS", "-I" + str(trust_roots.prepare()),
                  *secure_transport.flags()]
    objects, extra_sources, driver, stubs, stub_args = [], [], [], [], []
    if opengl:
        gl = Path(".local/opengl/sdk")
        flags += ["-DMKDD_OPENGL", "-DEGL_NO_PLATFORM_SPECIFIC_TYPES",
                  "-I.local/dd/gcn-recomp/runtime/gx/glad/include", "-I"+str(gl/"include")]
        extra_sources = [Path("platform/gl_display.c"), Path("platform/gl_shims.c")]
        driver = ["-u", "ps5_agc_gate2_run", "-L", gl/"lib", gl/"lib/libPS5OpenGL.a"]
        stubs = [gl/"lib/libSceAgc.so", gl/"lib/libSceAgcDriver.so"]
        stub_args = [arg for stub in stubs for arg in ("--stub",stub)]
    for source in [native / "app_crt.cpp", native / "app_cpp_runtime.cpp",
                   Path("platform/ps5.c"), *extra_sources, *sorted(Path("src").glob("*.c"))]:
        obj = WORK / (source.stem + ".o")
        options = (["-std=c++20", "-fno-exceptions", "-fno-rtti"]
                   if source.suffix == ".cpp" else flags)
        run(*cc, *options, "-c", source, "-o", obj)
        objects.append(obj)

    # Reuse Pokopia's PS5 heap, libc and pthread shims. Direct VideoOut needs
    # neither a Vulkan driver nor AGC stubs. Pull SDK imports only when used.
    wraps = [flag for flag in recipe["flags"] if flag.startswith(("--wrap=", "--defsym="))]
    if opengl:
        wraps += ["--wrap=mkstemp", "--wrap=isatty", "--wrap=localeconv"]
    if guest:
        wraps.append("--wrap=fn_8000A260")  # GM4E01 camera frustum in guest/bridge.cpp
        wraps += Path("tools/guest_hooks.txt").read_text().split()
    linked = WORK / "mkdd.elf"
    converted = WORK / "eboot.elf"
    args = ["-m", "elf_x86_64", "-pie", "--eh-frame-hdr", "-z", "max-page-size=0x4000",
            "-mllvm", "-emulated-tls", "-T", cfg.get("vk_unwind_script", tc / "vk/ps5-pie-unwind.ld"),
            "-L", native, "-L", lib, *wraps, "--version-script", cfg.get("radv_local_map", tc / "radv-platform-local.map"),
            "--version-script", native / "app-symbols.map", "--exclude-libs=ALL",
            "-e", "_start", "-o", linked, *objects, "--start-group",
            *([guest] if guest else []), *tls, *driver, lib / "libc++.a", lib / "libc++abi.a", lib / "libunwind.a",
            cfg.get("builtins", tc / "libclang_rt.builtins-x86_64.a"), lib / "libps5platform.a",
            "--end-group", *stubs, "--as-needed", *sorted(lib.glob("*.so")), "--hash-style=gnu"]
    rsp = WORK / "link.rsp"
    rsp.write_text("\n".join('"' + str(x).replace("\\", "/") + '"' for x in args), encoding="utf-8")
    run(zig, "ld.lld", f"@{rsp}")
    check_image(linked)
    run(tool, "link", "--in", linked, "--out", converted, "--stub-dir", lib, *stub_args,
        "--module-sdk", "0x02000009", "--companion-sdk", "0x08050001", "--file-name", "eboot.elf")
    check_image(converted)
    signed = WORK / "eboot.bin"
    run(tool, "self", "--sign", "--in", converted, "--out", signed, "--magic", "0x1D3D154F")
    run(tool, "self", "--inspect", "--file", signed)
    for d in ("sce_sys", "sce_module"):
        (TITLE / d).mkdir(parents=True, exist_ok=True)
    shutil.copy2("platform/param.json", TITLE / "sce_sys/param.json")
    shutil.copy2(cfg.get("vk_libc_prx", tc / "vk/libc.prx"), TITLE / "sce_module/libc.prx")
    signed.replace(TITLE / "eboot.bin")
    print(TITLE.resolve(), "with guest" if guest else "diagnostics only")


def main():
    os.chdir(ROOT)
    for key in ("TEMP", "TMP", "TMPDIR", "ZIG_LOCAL_CACHE_DIR", "ZIG_GLOBAL_CACHE_DIR"):
        path = ROOT / ".local" / key.lower()
        path.mkdir(exist_ok=True, parents=True)
        os.environ[key] = str(path)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, default=Path(".local/guest.json"))
    parser.add_argument("--guest", type=Path, required=True, help="Recompiled game archive from guest.py ps5")
    parser.add_argument("--opengl", action="store_true")
    args = parser.parse_args()
    build(args.config, args.guest, args.opengl)


if __name__ == "__main__":
    main()

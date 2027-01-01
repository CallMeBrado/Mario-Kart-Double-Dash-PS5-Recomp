"""Prepare the supplied US disc and build its recompiled CPU + GameCube runtime."""
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
DD = Path(".local/dd")
GCN = DD / "gcn-recomp"
RT = GCN / "runtime"
GEN = Path("build/gen")
DD_REV = "3c56e8379e6eef2e5db7ad68908e6c24ced358de"
GCN_REV = "8f55f2fc91d0d68ef7e25e3264a9fa2eeafe43a8"
DOL_HASH = "e389e50357d4a5076ab3d38672204658f411123d"
TITLE = Path("build/title/PPSA94042")


def run(*args):
    subprocess.run(list(map(str, args)), check=True)


def fetch():
    if not DD.exists():
        run("git", "init", "-q", DD)
        run("git", "-C", DD, "remote", "add", "origin",
            "https://github.com/ethannicholas/mariokartdd-recomp.git")
        run("git", "-C", DD, "fetch", "--depth=1", "origin", DD_REV)
        run("git", "-C", DD, "checkout", "--detach", DD_REV)
    if not (GCN / "runtime").is_dir():
        run("git", "-C", DD, "submodule", "update", "--init", "--depth=1", "gcn-recomp")
    for folder, commit in [(DD, DD_REV), (GCN, GCN_REV)]:
        if subprocess.check_output(["git", "-C", folder, "rev-parse", "HEAD"]).decode().strip() != commit:
            raise SystemExit(f"Unexpected revision in {folder}, expected {commit}.")


def inspect_disc(path):
    size = path.stat().st_size
    with path.open("rb") as f:
        def read(off, n):
            if off < 0 or n > size - off:
                raise ValueError("Disc range outside image")
            f.seek(off)
            data = f.read(n)
            if len(data) != n:
                raise ValueError("Short disc read")
            return data

        hdr = read(0, 0x440)
        if hdr[:6] != b"GM4E01" or hdr[28:32] != bytes.fromhex("c2339f3d"):
            raise ValueError("Expected an uncompressed GM4E01 GameCube disc")
        dol, fst, length, capacity = struct.unpack_from(">4I", hdr, 0x420)
        if not 12 <= length <= capacity <= 0x100000:
            raise ValueError("Bad filesystem table length")
        table = read(fst, length)
        count = struct.unpack_from(">I", table, 8)[0]
        if table[0] != 1 or not 1 <= count <= length // 12:
            raise ValueError("Bad filesystem root")
        files = 0
        ends = [count]
        for i in range(1, count):
            while ends[-1] == i:
                ends.pop()
            name, off, n = struct.unpack_from(">3I", table, i * 12)
            pos = count * 12 + (name & 0xffffff)
            if pos >= length or table.find(b"\0", pos) < pos:
                raise ValueError(f"Bad file name at entry {i}")
            if name >> 24 == 1 and i < n <= ends[-1]:
                ends.append(n)
            elif name >> 24 == 0 and off + n <= size:
                files += 1
            else:
                raise ValueError(f"Invalid file or directory at entry {i}")
        dh = read(dol, 256)
        offsets = struct.unpack_from(">18I", dh)
        sizes = struct.unpack_from(">18I", dh, 0x90)
        length = max((o + n for o, n in zip(offsets, sizes) if n), default=0)
        if not 256 <= length <= 0x1800000:
            raise ValueError("Invalid DOL length")
        data = read(dol, length)
        if hashlib.sha1(data).hexdigest() != DOL_HASH:
            raise ValueError("This DOL differs from the supported North American revision")
        return data, files


def image_digest(path):
    with path.open("rb") as disc:
        return hashlib.file_digest(disc, "sha256").hexdigest()


def generated_sources():
    cmake = GEN / "sources.cmake"
    if not cmake.exists() or not (GEN / "recomp_funcs.h").is_file():
        return []
    units = [GEN / line.rsplit("/", 1)[-1] for line in cmake.read_text().splitlines()
             if line.endswith(".c")]
    if GEN / "recomp_table.c" not in units or not all(p.is_file() for p in units):
        return []
    return units


def prepare(path):
    data, files = inspect_disc(path)
    print(f"GM4E01: {files} files, {len(data)} bytes of verified DOL", flush=True)
    target = TITLE / "game/game.iso"
    target.parent.mkdir(parents=True, exist_ok=True)
    digest = image_digest(path)
    if not target.exists() or image_digest(target) != digest:
        tmp = target.with_suffix(".part")
        shutil.copyfile(path, tmp)
        if image_digest(tmp) != digest:
            raise SystemExit("Staged ISO checksum failed")
        tmp.replace(target)
    dol = Path("build/main.dol")
    stamp = Path("build/recomp.json")
    manifest = dict(disc="GM4E01", files=files, sha256=digest, dol_sha1=DOL_HASH,
                    dd=DD_REV, gcn=GCN_REV)
    if (not stamp.exists() or json.loads(stamp.read_text()) != manifest or
            not dol.exists() or dol.read_bytes() != data or not generated_sources()):
        dol.write_bytes(data)
        run(sys.executable, "-B", GCN / "recomp/recomp.py", dol,
            DD / "analysis/symbols.txt", GEN, DD / "recomp")
        stamp.write_text(json.dumps(manifest, indent=2) + "\n")


def card_device(out):
    # Keep EXI command handling in the pinned runtime. The constructor
    # and flush in guest/save_card.cpp provide profile-aware storage.
    source = (RT / "hw/memcard.cpp").read_text(encoding="utf-8")
    for start, end in [("MemCard::MemCard(", "static void put16("),
                       ("void MemCard::flush()", "void MemCard::select()")]:
        a = source.index(start)
        source = source[:a] + source[source.index(end, a):]
    source = source.replace('#include "../', '#include "').replace(
        '#include "memcard.h"', '#include "hw/memcard.h"')
    # GM4E01 writes a sector with an erase followed by 64 page commands.
    # Preserve every page and interrupt in RAM, but only publish a full
    # image at the end of the sector, before returning the last interrupt.
    entry = "bool MemCard::deselect() {"
    flush = "    if (dirty_) flush();"
    if source.count(entry) != 1 or source.count(flush) != 1:
        raise SystemExit("Unexpected memory card implementation in pinned runtime")
    source = source.replace(entry, entry + "\n    const bool pending = dirty_;")
    source = source.replace(flush, """    if (irq && dirty_) {
        const bool sector_page = pending && cmd_ == CMD_PAGE_PROGRAM &&
                                 prog_.size() == 128 && !(addr_ & 127u);
        if (cmd_ != CMD_SECTOR_ERASE && (!sector_page || (addr_ & 0x1fffu) == 0x1f80u))
            flush();
    }""")
    path = out / "memcard.cpp"
    if not path.exists() or path.read_bytes() != source.encode():
        path.write_bytes(source.encode())
    return path


def paced_runtime(out):
    # Give the game thread a way to shorten real-time sleeps while draining
    # confirmed network frames. Leave virtual time and event order alone.
    source = (RT / "cpu.cpp").read_text(encoding="utf-8")
    if "static int64_t g_pace_offset_ns;" not in source:
        raise SystemExit("Unexpected pacer in pinned runtime")
    source += """
void online_trim_sleep(unsigned us) {
    if (g_virtual_clock && g_time_scale == 1.0 && us > 0 && us <= 2000)
        g_pace_offset_ns += int64_t(us)*1000;
}
"""
    path = out / "cpu.cpp"
    if not path.exists() or path.read_bytes() != source.encode():
        path.write_bytes(source.encode())
    return path


def mod_disc(out):
    # DI commands and audio both use iso_read, including calls in di.cpp
    # itself. Keep the pinned worktree untouched, like the card adapter.
    source = (RT / "hw/di.cpp").read_text(encoding="utf-8")
    entry = "bool iso_read(uint64_t offset, void* dst, uint32_t len) {"
    if source.count(entry) != 1:
        raise SystemExit("Unexpected DVD reader in pinned runtime")
    source = '#include "mods.h"\n' + source.replace(entry, entry +
        "\n    if (offset >= MOD_BASE) return mods_read(offset,dst,len)!=0;")
    path = out / "di.cpp"
    if not path.exists() or path.read_bytes() != source.encode():
        path.write_bytes(source.encode())
    return path


def voice_mixer(out):
    # Scale decoded voices before any main or auxiliary bus receives them.
    # Keep sequencing, stream advancement and volume feedback untouched.
    source = (RT/"hw/jaudio.cpp").read_text(encoding="utf-8")
    line = "const bool alive = voice_samples(pb, v, samples);"
    if source.count(line)!=1:
        raise SystemExit("Unexpected voice mixer in pinned runtime")
    source = '#include "tuning_runtime.h"\n' + source.replace(line, line +
        "\n    tuning::mix(samples,FRAME,pb.u16(PB_SOURCE),pb.u32(PB_BASE),pb.u16(PB_LOOP)!=0);")
    path = out/"jaudio.cpp"
    if not path.exists() or path.read_bytes()!=source.encode():
        path.write_bytes(source.encode())
    return path


def compile_guest(target, jobs, config, opengl=False):
    import embed_controller
    controller = embed_controller.prepare()
    out = Path("build") / target
    out.mkdir(exist_ok=True, parents=True)
    flags = ["-O2", "-ffunction-sections", "-fdata-sections", "-fno-strict-aliasing",
             "-fwrapv", "-ffp-contract=off", "-Wno-parentheses-equality",
             "-Wno-unused-label", '-DGCN_DISC_ID="GM4E01"', "-DNDEBUG",
             "-I"+str(GEN), "-I"+str(RT), "-Isrc"]
    skip = {"main", "bench_main", "input_map", "input_defaults", "input_script",
            "ffb", "audio_stub", "audio_sdl", "png", "record", "render_gl", "gl_load",
            "shadergen", "telemetry", "vr_config", "host_profile", "render_stub"}
    if target == "ps5":
        cfg = json.loads(Path(config).read_text())
        zig, sdk = (Path(cfg[k]) for k in ("zig", "sdk"))
        cc = [str(zig), "clang", "-resource-dir", str(zig.parent/"lib"),
              "-target", "x86_64-sie-ps5", "-fvisibility-nodllstorageclass=default",
              "-isysroot", str(sdk), "-isystem", str(sdk/"target/include/c++/v1"),
              "-isystem", str(sdk/"target/include"), "-fno-stack-protector", "-fno-plt",
              "-femulated-tls", "-fdenormal-fp-math=ieee", "-march=znver2", "-fPIC",
              "-D__ORBIS__", "-D__PROSPERO__", "-D_BSD_SOURCE=1", "-D_XOPEN_SOURCE=700",
              "-D_setjmp=setjmp", "-D_longjmp=longjmp"]
        ar = [str(zig), "ar"]
        skip.add("platform")
    else:
        cc, ar = ["clang"], ["ar"]
    units = generated_sources()
    if not units:
        raise SystemExit("Run prepare first")
    texture = out / "gx" / "texture.cpp"
    run(sys.executable, "-B", "tools/texture_patch.py", texture)
    mixer = voice_mixer(out)
    disc = mod_disc(out)
    overrides = {RT / "hw/jaudio.cpp":mixer, RT / "gx/texture.cpp": texture, RT / "hw/memcard.cpp": card_device(out),
                 RT / "cpu.cpp": paced_runtime(out), RT / "hw/di.cpp":disc}
    units += [overrides.get(p,p) for p in sorted(RT.rglob("*.cpp")) if p.stem not in skip]
    units += sorted(p for p in Path("guest").glob("*.cpp") if not p.name.startswith("gl_"))
    graphics = []
    if opengl:
        generated = out / "opengl"
        generated.mkdir(exist_ok=True)
        run(sys.executable, "-B", "tools/gl_patch.py", generated/"gx_gl.cpp", generated/"shader_keys.h")
        graphics = [Path("guest/gl_render.cpp"), Path("guest/gl_hd.cpp"), generated/"gx_gl.cpp",
                    RT/"gx/shadergen.cpp", RT/"gx/glad/src/gl.c"]
        units += graphics
    if target == "ps5":
        units += sorted(Path("platform").glob("gcn_*.cpp"))
    else:
        units.append(Path("platform/gcn_sound.cpp"))
    headers = [*RT.rglob("*.h"), *GEN.glob("*.h")]
    private = [*Path("guest").glob("*.h"), Path("src/tuning.h"), Path("src/app.h"), Path("src/sound.h"), Path("src/guest.h"),
               Path("src/texpack.h"), Path("src/netplay.h"), Path("src/team.h"), Path("src/online_unlocks.h"), Path("src/mods.h"),
               *Path("src/third_party").glob("*.h")]
    if opengl:
        private += [generated/"shader_keys.h", Path("platform/gl_display.h"), Path("src/picture.h")]
    common_time = max(p.stat().st_mtime_ns for p in headers)
    private_time = max(p.stat().st_mtime_ns for p in private)

    def compile_one(p):
        cmd = cc + flags + (["-std=c++20", "-fno-exceptions", "-fno-rtti"] if p.suffix == ".cpp"
                            else ["-std=gnu11"])
        if opengl and (p in graphics or p.name == "bridge.cpp"):
            cmd += ["-DMKDD_OPENGL", "-Iguest", "-Iplatform", "-I"+str(RT/"gx"),
                    "-I"+str(RT/"gx/glad/include"), "-I"+str(generated)]
        if p == texture:
            cmd += ["-Iguest"]
        if p in (mixer,disc):
            cmd += ["-Iguest","-I"+str(RT/"hw")]
        if p.name == "raster.cpp":
            if target == "ps5" or (Path("/proc/cpuinfo").exists() and
                                    "avx2" in Path("/proc/cpuinfo").read_text().split()):
                cmd += ["-mavx2"]
        if p.name == "player_icons.cpp":
            cmd += ["-I"+str(controller.parent)]
        obj = out / (p.stem + ".o")
        key = obj.with_suffix(".args")
        signature = repr(cmd)
        changed = max(p.stat().st_mtime_ns, common_time, private_time if p in (texture,mixer,disc) or p in graphics or
                      p.parts[0] in ("guest", "platform") else 0)
        if p.name == "player_icons.cpp":
            changed = max(changed, controller.stat().st_mtime_ns)
        if obj.exists() and obj.stat().st_mtime_ns >= changed and key.exists() and key.read_text() == signature:
            return obj
        temp = obj.with_suffix(".part")
        r = subprocess.run(cmd + ["-c", str(p), "-o", str(temp)], capture_output=True)
        if r.returncode:
            print(f"{p}:\n{r.stderr.decode(errors='replace')[:2400]}", flush=True)
            return None
        temp.replace(obj)
        key.write_text(signature)
        return obj

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        objects = list(pool.map(compile_one, units))
    if None in objects:
        raise SystemExit(f"Failed to compile {objects.count(None)} of {len(objects)} units")
    archive = out / "guest.a"
    tmp = out / "guest.tmp.a"
    tmp.unlink(missing_ok=True)
    run(*ar, "rcs", tmp, *objects)
    tmp.replace(archive)
    print(f"{archive}: {len(objects)} units, {archive.stat().st_size:,} bytes")


def main():
    os.chdir(ROOT)
    Path(".local").mkdir(exist_ok=True)
    for key in ("TEMP", "TMP", "TMPDIR", "ZIG_LOCAL_CACHE_DIR", "ZIG_GLOBAL_CACHE_DIR"):
        os.environ[key] = str(ROOT / ".local" / key.lower())
        Path(os.environ[key]).mkdir(exist_ok=True)
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("target", choices=["prepare", "host", "ps5"])
    ap.add_argument("--iso", type=Path)
    ap.add_argument("--config", default=".local/guest.json")
    ap.add_argument("--opengl", action="store_true")
    ap.add_argument("-j", type=int, default=min(12, os.cpu_count() or 4))
    a = ap.parse_args()
    if a.target == "prepare":
        paths = [a.iso] if a.iso else list(ROOT.glob("*.iso"))
        if len(paths) != 1:
            ap.error("Supply exactly one disc with --iso")
        fetch()
        prepare(paths[0])
    else:
        compile_guest(a.target, a.j, a.config, a.opengl)


if __name__ == "__main__":
    main()

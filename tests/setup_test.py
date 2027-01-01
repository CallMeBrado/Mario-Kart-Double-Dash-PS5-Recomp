"""Build the POSIX setup service and exercise private, loopback-only transfers.

Run from the repository root in WSL with python3 -B tests/setup_test.py.
"""
import ctypes as c
import hashlib
from http.client import HTTPConnection
from io import BytesIO
import os
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import time
from zipfile import ZipFile, ZIP_DEFLATED
import zlib


class Status(c.Structure):
    _fields_ = [
        ("host", c.c_char * 64), ("key", c.c_char * 8), ("port", c.c_uint),
        ("received", c.c_uint64), ("total", c.c_uint64), ("message", c.c_char * 128),
        ("complete", c.c_int), ("failed", c.c_int), ("pack_only", c.c_int)
    ]


def png_pack(color):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", 2, 2, 8, 6, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress((b"\0" + bytes(color) * 2) * 2)) + chunk(b"IEND", b""))
    out = BytesIO()
    with ZipFile(out, "w", ZIP_DEFLATED) as pack:
        pack.writestr("GM4/test/tex1_2x2_0123456789abcdef_14.png", png)
    return out.getvalue()


def digest(path):
    with path.open("rb") as f:
        h = hashlib.sha256()
        for block in iter(lambda: f.read(1024 * 1024), b""):
            h.update(block)
        return h.digest()


def mod_pack(*members):
    out = BytesIO()
    with ZipFile(out, "w", ZIP_DEFLATED) as z:
        for name, data in members:
            z.writestr(name, data)
    return out.getvalue()


def test(directory, iso):
    env = dict(os.environ, TMPDIR=str(directory))
    so = directory / "server.so"
    subprocess.run(["clang", "-O2", "-Wall", "-Wextra", "-Werror", "-std=gnu11",
                    "-Isrc", "-fPIC", "-shared", "-pthread", "-DMKDD_GUEST", "-Wl,--wrap=fsync",
                    "tests/setup_boot.c", *sorted(Path("src").glob("*.c")),
                    "-o", so], check=True, env=env)
    server = c.CDLL(str(so))
    server.setup_start.argtypes = server.setup_start_pack.argtypes = [c.c_char_p]
    server.setup_valid_disc.argtypes = [c.c_char_p]
    server.setup_poll.argtypes = [c.POINTER(Status)]
    server.setup_poll.restype = server.setup_stop.restype = None
    server.app_init.argtypes = [c.c_char_p,c.c_char_p,c.c_uint]
    server.app_init.restype = server.app_shutdown.restype = None
    server.open_pack_menu.restype = server.close_pack_menu.restype = None
    server.test_launch_handoff.restype = server.test_launch_failure.restype = None

    def poll():
        data = Status()
        server.setup_poll(c.byref(data))
        return data

    def start(pack_only=False):
        launch = server.setup_start_pack if pack_only else server.setup_start
        assert launch(bytes(directory)), poll().message
        state = poll()
        assert not state.failed and not state.complete
        assert state.pack_only == pack_only
        assert state.host == b"127.0.0.1" and state.key.isdigit() and len(state.key) == 6
        return (state.host.decode(), state.port), state.key.decode()

    def request(method, target, body=None, size=None, name=None):
        conn = HTTPConnection(*address, timeout=60, blocksize=256 * 1024)
        headers = {} if size is None else {"Content-Length": str(size)}
        if name:
            headers["X-Mod-Name"] = name
        try:
            conn.request(method, target, body, headers)
            resp = conn.getresponse()
            return resp.status, resp.read()
        finally:
            conn.close()

    image = directory / "game.iso"
    part = directory / "game.iso.part"
    textures = directory / "textures.zip"
    temp = directory / "textures.zip.part"
    try:
        assert not server.setup_valid_disc(bytes(image))
        assert server.setup_valid_disc(bytes(iso))
        # Sparse fixtures avoid copying the race data to test header and table errors.
        with iso.open("rb") as source:
            header = bytearray(source.read(0x440))
            dol, fst, length = struct.unpack_from(">3I", header, 0x420)
            source.seek(dol)
            code = source.read(3572640)
            source.seek(fst)
            table = source.read(length)
        with image.open("wb") as f:
            f.write(header)
            f.seek(dol)
            f.write(code)
            f.seek(fst)
            f.write(table)
        assert not server.setup_valid_disc(bytes(image)), "truncated disc"
        with image.open("r+b") as f:
            f.truncate(iso.stat().st_size)
            f.seek(dol + 300)
            f.write(bytes([code[300] ^ 1]))
        assert not server.setup_valid_disc(bytes(image)), "DOL mismatch"
        with image.open("r+b") as f:
            f.seek(dol + 300)
            f.write(code[300:301])
            f.seek(fst + 12 + 4)
            f.write(b"\xff\xff\xff\x00")
        assert not server.setup_valid_disc(bytes(image)), "invalid file extent"
        image.write_bytes(b"old incomplete file")
        address, key = start()
        assert b'<body data-pack-only="0">' in request("GET", "/")[1]
        assert b"<!doctype html>" in request("GET", "/?key=" + key)[1]
        assert request("GET", "/game.iso")[0] == 404
        assert request("POST", "/check?key=bad")[0] == 403
        assert request("POST", "/check?key=" + key)[0] == 200
        assert request("PUT", "/iso?key=bad", b"wrong PIN")[0] == 403
        assert request("PUT", "/pack?key=bad", b"wrong PIN")[0] == 403
        # The answer to a refused upload must survive the bytes still arriving.
        body = bytes(8 << 20)
        for _ in range(3):
            assert request("PUT", "/iso?key=bad", body)[0] == 403
            assert request("PUT", "/iso?key=" + key, body, 1459978241)[0] == 413
        assert request("GET", "/textures.zip")[0] == 404
        dest = "/pack?key=" + key
        assert request("PUT", dest, b"", 1459978241)[0] == 413
        assert request("PUT", dest, b"not a ZIP")[0] == 422
        assert not textures.exists() and not temp.exists()
        red = png_pack((255, 0, 0, 255))
        assert request("PUT", dest, red)[0] == 200
        assert textures.read_bytes() == red and not temp.exists()
        assert not poll().complete and image.read_bytes() == b"old incomplete file"
        target = "/iso?key=" + key
        assert request("PUT", target, b"not an ISO")[0] == 422
        assert request("PUT", target, b"", 1459978241)[0] == 413
        with socket.create_connection(address, timeout=8) as client:
            client.sendall(f"PUT {target} HTTP/1.1\r\nContent-Length: 500\r\n".encode())
            client.sendall(b"Expect: 100-continue\r\n\r\n")
            assert b"100 Continue" in client.recv(200)
            client.sendall(b"incomplete")
            client.shutdown(socket.SHUT_WR)
            assert b"400 Bad Request" in client.recv(512)
        assert not part.exists() and image.read_bytes() == b"old incomplete file"
        # Stopping while an upload is stalled must not block the render thread.
        with socket.create_connection(address, timeout=8) as client:
            client.sendall(f"PUT {target} HTTP/1.1\r\nContent-Length: 500\r\n\r\nx".encode())
            for _ in range(100):
                if poll().received:
                    break
                time.sleep(.01)
            assert poll().received == 1
            before = time.monotonic()
            server.setup_stop()
            assert time.monotonic() - before < 2
            assert not part.exists() and image.read_bytes() == b"old incomplete file"
        print("Disc validation, PIN, size cap, interruption and cancellation passed", flush=True)
        # Closing the game during an upload can leave a partial file.
        part.write_bytes(b"cut off")
        temp.write_bytes(b"cut off")
        server.app_init(bytes(directory/"empty"),bytes(directory),60)
        state = poll()
        address, key = (state.host.decode(), state.port), state.key.decode()
        assert server.boot_tick() == 0
        assert not part.exists() and not temp.exists()
        assert image.read_bytes() == b"old incomplete file" and textures.read_bytes() == red
        synced = c.c_uint.in_dll(server, "test_syncs").value
        with iso.open("rb") as body:
            code, msg = request("PUT", "/iso?key=" + key, body, iso.stat().st_size)
            assert code == 200, (code, msg)
        for _ in range(100):
            if poll().complete:
                break
            time.sleep(.01)
        result = poll()
        assert result.complete and result.received == result.total == iso.stat().st_size
        assert c.c_uint.in_dll(server, "test_syncs").value == synced + 1
        assert server.choose_resolution() == 1
        assert server.boot_tick() == 1 and server.boot_tick() == 1
        saved = (directory/"port-settings.ini").read_text()
        assert "render_height = 1440" in saved and "resolution_chosen = 1" in saved
        server.app_shutdown()
        assert digest(image) == digest(iso) and not part.exists()
        temp.write_bytes(b"cut off")
        server.app_init(bytes(directory/"empty"),bytes(directory),60)
        assert not temp.exists() and textures.read_bytes() == red
        server.test_launch_handoff()
        assert server.boot_tick() == 2
        marker, capture = directory / "capture.once", directory / "capture.bgra"
        assert not capture.exists()
        for _ in range(2):
            marker.touch()
            assert server.boot_tick() == 2 and not marker.exists()
            assert capture.stat().st_size == 1920 * 1080 * 4
            assert capture.read_bytes()[:4] == bytes.fromhex("efcdabff")
            assert not (directory / "capture.bgra.tmp").exists()
        capture.unlink()
        assert server.boot_tick() == 2 and not capture.exists()
        print("On-demand local capture and replacement passed")
        server.app_shutdown()
        # A repeat launch must recognize this file without opening a listener.
        assert server.setup_start(bytes(directory))
        assert poll().complete and not poll().port
        print(f"Validated {result.total:,} bytes, SHA-256 match, next launch skipped setup")
        # Cancelling from a live pack session keeps the installed ZIP intact.
        address, key = start(pack_only=True)
        with socket.create_connection(address, timeout=8) as client:
            client.sendall(f"PUT /pack?key={key} HTTP/1.1\r\nContent-Length: 500\r\n\r\nPK".encode())
            for _ in range(100):
                if poll().received:
                    break
                time.sleep(.01)
            assert poll().received == 2
            before = time.monotonic()
            server.setup_stop()
            assert time.monotonic() - before < 2
        assert textures.read_bytes() == red and not temp.exists()
        # From settings, only a validated pack can replace the installed one.
        server.app_init(bytes(directory/"empty"),bytes(directory),60)
        assert server.boot_tick() == 3
        server.open_pack_menu()
        state = poll()
        assert state.pack_only and not state.failed and not state.complete and state.port
        address, key = (state.host.decode(), state.port), state.key.decode()
        assert b'<body data-pack-only="1">' in request("GET", "/")[1]
        assert request("PUT", "/iso?key=" + key, b"no disc changes")[0] == 404
        dest = "/pack?key=" + key
        assert request("PUT", dest, red[:-3])[0] == 422
        assert textures.read_bytes() == red and not temp.exists() and not poll().complete
        with socket.create_connection(address, timeout=8) as client:
            client.sendall(f"PUT {dest} HTTP/1.1\r\nContent-Length: 500\r\n\r\nPK".encode())
            client.shutdown(socket.SHUT_WR)
            assert b"400 Bad Request" in client.recv(512)
        assert textures.read_bytes() == red and not temp.exists()
        green = png_pack((0, 255, 0, 255))
        assert request("PUT", dest, green)[0] == 200
        for _ in range(100):
            if poll().complete:
                break
            time.sleep(.01)
        assert poll().complete and poll().pack_only and not temp.exists()
        assert textures.read_bytes() == green and digest(image) == digest(iso)
        server.close_pack_menu()
        assert server.boot_tick() == 3
        assert "hd_textures = 1" in (directory/"port-settings.ini").read_text()
        server.open_mod_menu()
        state = poll()
        assert state.pack_only == 2 and not state.failed
        address, key = (state.host.decode(), state.port), state.key.decode()
        assert b'<body data-pack-only="2">' in request("GET", "/")[1]
        dest = "/mod?key=" + key
        assert request("PUT", "/iso?key=" + key, b"x")[0] == 404
        assert request("PUT", "/pack?key=" + key, b"x")[0] == 404
        assert request("PUT", "/mod?key=bad", b"x")[0] == 403
        # Use an existing course archive with an extra cache line. No game
        # data, patched disc or generated fixture is distributed with tests.
        original, size = struct.unpack_from(">2I",table,12*79+4)
        with iso.open("rb") as source:
            source.seek(original)
            course = bytearray(source.read(size)) + bytes(32)
        assert course[:4] == b"RARC"
        struct.pack_into(">I",course,4,len(course))
        good = ("Example/files/Course/Luigi.arc",course)
        body = mod_pack(("Example/",b""),good,("README.txt",b"Local only"))
        broken = bytearray(body)
        broken[len(body)//2] ^= 0x80
        installed = directory/"mod-1.data"
        for invalid in (body[:-4],broken,green,mod_pack(("main.dol",b"x")),
                        mod_pack(("Course/Luigi.arc",b"RARC")),
                        mod_pack(("../Course/Luigi.arc",course)),
                        mod_pack(("/Course/Luigi.arc",course)),
                        mod_pack(good,("course/luigi.arc",course))):
            assert request("PUT",dest,invalid)[0] == 422
            assert not installed.exists() and not list(directory.glob("mod*.part"))
        assert request("PUT",dest,body,name="Local Circuit")[0] == 200
        server.close_mod_menu()
        assert installed.read_bytes()[8:21] == b"Local Circuit"
        assert textures.read_bytes()==green and digest(image)==digest(iso)
        server.app_shutdown()
        # Pressing Triangle before the first mod read switches to stock.
        # Validate the original offsets/lengths, denied virtual reads, and
        # reactivation only after leaving the online session.
        data = bytes(directory)
        assert server.mods_mount(data,bytes(image),0)==1
        fst_buf = c.create_string_buffer(table)
        server.mods_sync(fst_buf)
        at, length = struct.unpack_from(">2I",fst_buf,12*79+4)
        assert at >= 0x58000000 and length==len(course)
        server.mods_read.argtypes=[c.c_uint64,c.c_void_p,c.c_uint32]
        out = c.create_string_buffer(64)
        assert not server.mods_online_safe() and server.mods_enter_online(data)==1
        assert not server.mods_online_safe()
        server.mods_sync(fst_buf)
        assert server.mods_online_safe() and fst_buf.raw[:-1]==table
        assert not server.mods_read(at,out,64) and not server.mods_used()
        server.mods_leave_online()
        server.mods_sync(fst_buf)
        assert server.mods_read(at+32,out,64) and out.raw==course[32:96]
        assert server.mods_read(at+length-47,out,64) and out.raw==course[-47:]+bytes(17)
        assert not server.mods_read(at+length-1,out,64)
        assert server.mods_change(data,0,0) and not installed.exists()
        assert server.mods_read(at,out,64) and out.raw==course[:64]
        assert server.mods_mount(data,bytes(image),0)==0
        assert server.mods_change(data,0,0) and installed.exists()
        assert server.mods_mount(data,bytes(image),1)==0
        server.mods_close()
        server.app_init(bytes(directory/"empty"),data,60)
        assert server.boot_tick()==4 and server.mods_read(at,out,64)
        server.test_dirty_online()
        assert (directory/"mods-stock.once").exists()
        server.app_shutdown()
        assert server.mods_mount(data,bytes(image),0)==0 and server.mods_online_safe()
        assert not server.mods_read(at,out,64)
        assert server.mods_mount(data,bytes(image),0)==1
        # Slot priority, fallback and a full library. Use a tiny, distinct
        # label for the other slots so no extra disc copy is required.
        second = directory/"second.zip"
        msg = c.create_string_buffer(128)
        def install(payload):
            second.write_bytes(payload)
            return server.mods_install(data,bytes(image),bytes(second),b"Extra",None,msg)
        course[-8:] = b"priority"
        assert install(mod_pack(("Luigi.arc",course)))
        assert server.mods_mount(data,bytes(image),0)==1
        assert server.mods_read(at+length-8,out,8) and out.raw[:8]==b"priority"
        assert server.mods_change(data,1,0)
        assert server.mods_mount(data,bytes(image),0)==1
        assert server.mods_read(at+length-8,out,8) and out.raw[:8]==bytes(8)
        label = mod_pack(("CourseName/English/Luigi_name.bti",bytes(28)+struct.pack(">I",32)+bytes(64)))
        for _ in range(6):
            assert install(label)
        assert not install(label) and b"No free" in msg.value
        assert server.mods_mount(data,bytes(image),0)==2
        for i in range(1,8):
            assert server.mods_change(data,i,1)
        assert server.mods_change(data,0,1) and not installed.exists()
        server.mods_close()
        print("Mod importer, ZIP rejection, stock online switch, dirty restart and local recovery passed")
        print("Optional pack upload, pack-only mode, interrupted and verified replacement passed")
        server.app_init(bytes(directory/"empty"),bytes(directory),60)
        server.test_launch_failure()
        server.app_shutdown()
        print("Splash handoff to setup, first game frame and save error passed")
    finally:
        server.setup_stop()


if __name__ == "__main__":
    root = Path(".local/server").resolve()
    root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=root) as data:
        test(Path(data), next(Path(".").glob("*.iso")))

"""Build the POSIX setup service and exercise private, loopback-only transfers.

Run from the repository root in WSL with python3 -B tests/setup_test.py.
"""
import ctypes as c
import hashlib
from http.client import HTTPConnection
import os
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import time


class Status(c.Structure):
    _fields_ = [
        ("host", c.c_char * 64), ("key", c.c_char * 8), ("port", c.c_uint),
        ("received", c.c_uint64), ("total", c.c_uint64), ("message", c.c_char * 128),
        ("complete", c.c_int), ("failed", c.c_int)
    ]


def digest(path):
    with path.open("rb") as f:
        h = hashlib.sha256()
        for block in iter(lambda: f.read(1024 * 1024), b""):
            h.update(block)
        return h.digest()


def test(directory, iso):
    env = dict(os.environ, TMPDIR=str(directory))
    so = directory / "server.so"
    subprocess.run(["clang", "-O2", "-Wall", "-Wextra", "-Werror", "-std=gnu11",
                    "-Isrc", "-fPIC", "-shared", "-pthread", "-DMKDD_GUEST",
                    "tests/setup_boot.c", *sorted(Path("src").glob("*.c")),
                    "-o", so], check=True, env=env)
    server = c.CDLL(str(so))
    server.setup_start.argtypes = [c.c_char_p]
    server.setup_valid_disc.argtypes = [c.c_char_p]
    server.setup_poll.argtypes = [c.POINTER(Status)]
    server.setup_poll.restype = server.setup_stop.restype = None
    server.app_init.argtypes = [c.c_char_p,c.c_char_p,c.c_uint]
    server.app_init.restype = server.app_shutdown.restype = None

    def poll():
        data = Status()
        server.setup_poll(c.byref(data))
        return data

    def start():
        assert server.setup_start(bytes(directory)), poll().message
        state = poll()
        assert not state.failed and not state.complete
        assert state.host == b"127.0.0.1" and state.key.isdigit() and len(state.key) == 6
        return (state.host.decode(), state.port), state.key.decode()

    def request(method, target, body=None, size=None):
        conn = HTTPConnection(*address, timeout=60, blocksize=256 * 1024)
        headers = {} if size is None else {"Content-Length": str(size)}
        try:
            conn.request(method, target, body, headers)
            resp = conn.getresponse()
            return resp.status, resp.read()
        finally:
            conn.close()

    image = directory / "game.iso"
    part = directory / "game.iso.part"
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
        assert request("GET", "/")[0] == 200
        assert b"<!doctype html>" in request("GET", "/?key=" + key)[1]
        assert request("GET", "/game.iso")[0] == 404
        assert request("POST", "/check?key=bad")[0] == 403
        assert request("POST", "/check?key=" + key)[0] == 200
        assert request("PUT", "/iso?key=bad", b"wrong PIN")[0] == 403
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
        server.app_init(bytes(directory/"empty"),bytes(directory),60)
        state = poll()
        address, key = (state.host.decode(), state.port), state.key.decode()
        assert server.boot_tick() == 0
        with iso.open("rb") as body:
            code, msg = request("PUT", "/iso?key=" + key, body, iso.stat().st_size)
            assert code == 200, (code, msg)
        for _ in range(100):
            if poll().complete:
                break
            time.sleep(.01)
        result = poll()
        assert result.complete and result.received == result.total == iso.stat().st_size
        assert server.boot_tick() == 1 and server.boot_tick() == 1
        server.app_shutdown()
        assert digest(image) == digest(iso) and not part.exists()
        server.app_init(bytes(directory/"empty"),bytes(directory),60)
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
    finally:
        server.setup_stop()


if __name__ == "__main__":
    root = Path(".local/server").resolve()
    root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=root) as data:
        test(Path(data), next(Path(".").glob("*.iso")))

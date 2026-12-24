# SPDX-License-Identifier: GPL-3.0-or-later
"""Run in WSL with online/requirements.txt installed. No console or public DNS."""
import asyncio
from contextlib import closing
import os
from pathlib import Path
import sqlite3
import ssl
import subprocess
import sys
import tempfile

project = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(project / "online"), str(project)]
from gateway import gateway
from server import Relay
from tools import secure_transport, trust_roots

IP = "127.0.0.1"


def build(root):
    env = dict(os.environ, TMPDIR=str(root))

    def openssl(*args):
        subprocess.run(["openssl", *args], cwd=root, env=env, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)

    key = ["-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes"]
    for ca in ("trusted", "other"):
        openssl("req", "-x509", *key, "-days", "1", "-subj", f"/CN=Test {ca} CA",
                "-keyout", f"{ca}.key", "-out", f"{ca}.pem",
                "-addext", "basicConstraints=critical,CA:TRUE",
                "-addext", "keyUsage=critical,keyCertSign,cRLSign")
    openssl("req", "-new", *key, "-subj", "/CN=Test race service",
            "-keyout", "server.key", "-out", "server.csr")
    for serial, (name, ca, host) in enumerate([
            ("valid", "trusted", "kart.test"),
            ("wrong-name", "trusted", "elsewhere.test"),
            ("wrong-ca", "other", "kart.test")], 1):
        (root / "server.ext").write_text(
            "basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\n"
            f"extendedKeyUsage=serverAuth\nsubjectAltName=DNS:{host}\n")
        openssl("x509", "-req", "-in", "server.csr", "-CA", f"{ca}.pem",
                "-CAkey", f"{ca}.key", "-days", "1", "-set_serial", str(serial),
                "-extfile", "server.ext", "-out", f"{name}.pem")

    trust_roots.header(root, (root / "trusted.pem").read_bytes())
    library = secure_transport.build("host")
    subprocess.run(["clang", "-std=gnu11", "-O2", "-pthread", "-Isrc", f"-I{root}",
                    "-DMKDD_WSS", "-DMKDD_LOOPBACK_TEST", *secure_transport.flags(),
                    "src/net_client.c", "src/secure_ws.c", "tests/secure_relay.c",
                    str(library), "-o", root / "client"], env=env, check=True)


async def pipe(reader, writer):
    try:
        while chunk := await reader.read(4096):
            writer.write(chunk)
            await writer.drain()
    except OSError:
        pass
    finally:
        writer.close()


async def proxy(reader, writer, upstream):
    # Forward the real HTTP Upgrade and subsequent frame stream unchanged.
    peer, send = await asyncio.open_connection(IP, upstream)
    await asyncio.gather(pipe(reader, send), pipe(peer, writer))
    await asyncio.gather(send.wait_closed(), writer.wait_closed(), return_exceptions=True)


async def exercise(root, upstream, certificate):
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(root / f"{certificate}.pem", root / "server.key")
    names, requests = [], []
    context.sni_callback = lambda _, name, ctx: names.append(name)

    def accept(reader, writer):
        requests.append(asyncio.create_task(proxy(reader, writer, upstream)))

    valid = certificate == "valid"
    racers = range(1, 9) if valid else [0]
    async with await asyncio.start_server(accept, IP, 0, ssl=context,
                                          ssl_handshake_timeout=5, ssl_shutdown_timeout=1) as server:
        port = server.sockets[0].getsockname()[1]
        clients = []
        try:
            for racer in racers:
                clients.append(await asyncio.create_subprocess_exec(
                    root / "client", str(port), str(racer), cwd=root))
            codes = await asyncio.wait_for(asyncio.gather(*(p.wait() for p in clients)), 20)
            if any(codes):
                raise RuntimeError(f"{certificate} exit codes {codes}")
        finally:
            for client in clients:
                if client.returncode is None:
                    client.kill()
                    await client.wait()
    await asyncio.wait_for(asyncio.gather(*requests), 5)
    assert names == ["kart.test"] * len(racers), names
    assert len(requests) == (8 if valid else 0), certificate


async def test(root):
    with closing(sqlite3.connect(":memory:")) as db:
        relay = Relay(db)
        async with gateway(relay, IP, 0) as service:
            upstream = service.sockets[0].getsockname()[1]
            for cert in ("wrong-name", "wrong-ca", "valid"):
                await exercise(root, upstream, cert)
                print(f"{cert} passed")
        assert not relay.clients and not relay.rooms and not relay.keys
        xp = [row[0] for row in db.execute("SELECT xp FROM profiles ORDER BY xp")]
        assert xp == [25]*7 + [50], xp
    print("Eight secure clients matched, voted, exchanged 32 ticks and received XP.")


if __name__ == "__main__":
    os.chdir(project)
    out = project / "build/tests"
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        build(Path(tmp))
        asyncio.run(test(Path(tmp)))

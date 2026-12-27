# SPDX-License-Identifier: GPL-3.0-or-later
"""Narrow adapter for the signed-in Player Logs handler."""
import json
import socket
from http import HTTPStatus
from urllib.parse import urlsplit


def kart_action(handler):
    if not handler.authed():
        return handler.send(HTTPStatus.UNAUTHORIZED, {"error":"Sign in to review races."})
    # A cross-site form cannot set this header. Do not enable CORS here.
    h = handler.headers
    origin = h.get("Origin")
    if (h.get("X-Kart-Review") != "1" or h.get("Sec-Fetch-Site","same-origin") != "same-origin"
            or h.get_content_type() != "application/json"
            or (origin and urlsplit(origin).netloc.lower() != h.get("Host","").lower())):
        return handler.send(HTTPStatus.FORBIDDEN, {"error":"Use the Player Logs page."})
    try:
        data = json.loads(handler.body(2048) or b"{}")
        if not isinstance(data,dict) or data.get("action") not in ("activity","list","review","preview","ban","lift"):
            raise ValueError
        packet = json.dumps(data,separators=(",",":")).encode()+b"\n"
        if len(packet)>4096:
            raise ValueError
    except (ValueError,RecursionError):
        return handler.send(HTTPStatus.BAD_REQUEST, {"error":"Invalid review request."})
    try:
        with socket.socket(socket.AF_UNIX) as peer:
            peer.settimeout(4)
            peer.connect("/control/races.sock")
            peer.sendall(packet)
            with peer.makefile("rb") as stream:
                line = stream.readline(8*1024*1024)
                if not line.endswith(b"\n"):
                    raise ValueError
                result = json.loads(line)
        if "error" in result:
            return handler.send(HTTPStatus.BAD_REQUEST,result)
        return handler.send(HTTPStatus.OK,result)
    except (OSError,ValueError):
        return handler.send(HTTPStatus.SERVICE_UNAVAILABLE,{"error":"Race review is unavailable. Try again."})

# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare a staged copy of the existing Player Logs application before deployment."""
import argparse
from pathlib import Path
import shutil

here = Path(__file__).resolve().parent


def replace(path, before, after):
    text = path.read_text(encoding="utf-8")
    if after in text:
        return
    if text.count(before) != 1:
        raise ValueError(f"Review integration point in {path.name} before updating")
    path.write_text(text.replace(before,after),encoding="utf-8")


def prepare(root):
    app = root/"app"
    static = app/"static"
    replace(app/"server.py", "    def do_POST(self):\n        url = urlparse(self.path)",
            '''    def do_POST(self):
        url = urlparse(self.path)
        if url.path == "/api/kart/review":
            from kart_review import kart_action
            return kart_action(self)''')
    replace(app/"server.py", '        if path == "/api/projects":',
            '''        if path == "/kart/review":
            if not self.authed():
                return self.send(HTTPStatus.UNAUTHORIZED, {"error": "sign in"})
            return self.send(HTTPStatus.OK, (STATIC / "kart.html").read_bytes(), "text/html; charset=utf-8")
        if path == "/api/projects":''')
    replace(static/"index.html",'<div class="page-head">',
            '''<div class="page-head">
    <a id="kart-review" class="btn" style="order:2;text-decoration:none;display:none" href="/kart/review">Race review &amp; bans</a>''')
    replace(static/"index.html",'  $("page-title").textContent = project;',
            '''  $("page-title").textContent = project;
  $("kart-review").style.display = project === "mkdd-ps5" ? "inline-flex" : "none";''')
    replace(root/"compose.yaml","      - ./data:/data","      - ./data:/data\n      - kart_control:/control:ro")
    compose = root/"compose.yaml"
    text = compose.read_text(encoding="utf-8")
    if "name: mkdd-race-control" not in text:
        if "\nvolumes:" in text:
            raise ValueError("Existing named volumes need merging")
        compose.write_text(text+"\nvolumes:\n  kart_control:\n    external: true\n    name: mkdd-race-control\n",
                           encoding="utf-8")
    shutil.copyfile(here/"kart_review.py",app/"kart_review.py")
    shutil.copyfile(here/"kart.html",static/"kart.html")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("staging",type=Path)
    prepare(parser.parse_args().staging)

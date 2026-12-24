"""Embed the offline ISO upload page in the PS5 executable."""
from pathlib import Path
import json


def main():
    source = Path(__file__).resolve().parents[1] / "src/setup/page.html"
    html = source.read_text(encoding="utf-8")
    body = "".join(json.dumps(line, ensure_ascii=False) + "\n"
                   for line in html.splitlines(keepends=True))
    header = ('/* Generated from page.html by tools/embed_setup.py. */\n'
              '#pragma once\nstatic const char setup_page[] =\n' + body + ';\n')
    output = source.with_suffix(".h")
    if not output.exists() or output.read_bytes() != header.encode("utf-8"):
        output.write_text(header, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()

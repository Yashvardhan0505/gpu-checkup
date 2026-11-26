#!/usr/bin/env python3
"""Print the CSS lines that embed card.svg and fan.svg in the HTML report.

The report is one self-contained file, so the drawings travel inside its CSS as
data URIs. After editing an SVG here, run this script and paste its output over
the two --art-* lines in src/report_assets.h.
"""
import pathlib
import re

here = pathlib.Path(__file__).resolve().parent


def data_uri(name):
    svg = (here / name).read_text(encoding="utf-8")
    svg = re.sub(r">\s+<", "><", svg.strip())  # drop whitespace between tags
    svg = svg.replace("\n", " ")
    if '"' in svg or "%" in svg:
        raise SystemExit(f"{name}: use single quotes and no % characters")
    for raw, enc in (("#", "%23"), ("<", "%3C"), (">", "%3E")):
        svg = svg.replace(raw, enc)
    return f'url("data:image/svg+xml,{svg}")'


print(f"  --art-card: {data_uri('card.svg')};")
print(f"  --art-fan: {data_uri('fan.svg')};")

#!/usr/bin/env python3
"""Draws GamesmanUni pictures for every Breakthrough board in breakthrough.c.

Reads the board list (kBoards and kBreakthroughSizeChoices) from
GamesmanOne's breakthrough.c, so the pictures always match the solver, and
writes into a GamesmanUni checkout:

  src/models/images/thumbnail/breakthrough-<name>.svg  variant-list thumbnail
      (board in its starting position; <name> is the variant name, e.g.
      3x7_p2, the same id UWAPI uses)
  src/models/images/svg/breakthrough/<cols>x<rows>.svg  empty board drawn
      under the pieces while playing (shared by boards of the same size)

Existing files are left alone unless --overwrite is given.

Usage (from GamesmanOne):
  python3 src/games/breakthrough/bt_thumbs.py ../GamesmanUni
"""
import argparse
import re
import sys
from pathlib import Path

LIGHT, DARK = "#E9E6DE", "#7A8291"
DARK_GRADIENT = ("#98A0AD", "#7A8291")
O_COLOR, X_COLOR = "#FDB515", "#3B6CB8"  # o (moves first, bottom), x (top)

PAWN_SYMBOL = """        <symbol id="tpawn" viewBox="39 39 22 22">
            <circle cx="50" cy="44" r="3.2" />
            <path d="M52.4,46.6
                     C52.4,47.8 54.4,47.4 54.4,48.6
                     C54.4,49.68 51.2,49.32 51.2,50.4
                     C51.2,54.36 57.0,53.04 57.0,57.0
                     C57.0,58.44 59.6,57.96 59.6,59.4
                     L59.6,60.6
                     L40.4,60.6
                     L40.4,59.4
                     C40.4,57.96 43.0,58.44 43.0,57.0
                     C43.0,53.04 48.8,54.36 48.8,50.4
                     C48.8,49.32 45.6,49.68 45.6,48.6
                     C45.6,47.4 47.6,47.8 47.6,46.6 Z" />
            <rect x="39.5" y="60.3" width="21" height="2.2" rx="1.1" ry="1.1" />
        </symbol>"""


def read_boards(c_file):
    """Returns [(name, cols, rows, pawn_rows)] in variant-id order."""
    text = Path(c_file).read_text()
    table = re.search(r"kBoards\[\] = \{(.*?)\n\};", text, re.S).group(1)
    table = re.sub(r"//[^\n]*", "", table)  # drop comments
    dims = [tuple(map(int, m)) for m in
            re.findall(r"\{\s*(\d+),\s*(\d+),\s*(\d+),\s*(?:true|false)\s*\}", table)]
    names_block = re.search(r"kBreakthroughSizeChoices\[\] = \{(.*?)\};", text, re.S).group(1)
    names = re.findall(r'"([^"]+)"', names_block)
    if len(dims) != len(names):
        sys.exit(f"breakthrough.c: {len(dims)} boards but {len(names)} names")
    return [(n, c, r, p) for n, (c, r, p) in zip(names, dims)]


def fmt(v):
    return f"{v:.2f}".rstrip("0").rstrip(".")


def thumbnail(cols, rows, pawn_rows):
    """Starting position in a 100 x 100 box, matching breakthrough-3x5.svg."""
    s = min(94 / rows, 94 / cols)  # fill the frame (3 units of margin)
    x0, y0 = (100 - cols * s) / 2, (100 - rows * s) / 2
    out = ['<?xml version="1.0" encoding="utf-8"?>',
           '<svg version="1.1" xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100">',
           "    <defs>", PAWN_SYMBOL, "    </defs>", "", "    <g>",
           f'        <rect x="{fmt(x0)}" y="{fmt(y0)}" width="{fmt(cols * s)}" '
           f'height="{fmt(rows * s)}" fill="{LIGHT}" />']
    for r in range(rows):  # r = 0 is the top row
        for c in range(cols):
            if (r + c) % 2 == 0:
                out.append(f'        <rect x="{fmt(x0 + c * s)}" y="{fmt(y0 + r * s)}" '
                           f'width="{fmt(s)}" height="{fmt(s)}" fill="{DARK}" />')
    out += ["    </g>", ""]
    for color, rows_with_pawns in ((O_COLOR, range(rows - pawn_rows, rows)),
                                   (X_COLOR, range(pawn_rows))):
        for r in rows_with_pawns:
            for c in range(cols):
                out.append(f'    <use href="#tpawn" x="{fmt(x0 + c * s)}" y="{fmt(y0 + r * s)}" '
                           f'width="{fmt(s)}" height="{fmt(s)}" fill="{color}" />')
        out.append("")
    out.append("</svg>")
    return "\n".join(out) + "\n"


def background(cols, rows):
    """Empty board, 10 units per square, matching svg/breakthrough/3x5.svg."""
    w, h = cols * 10, rows * 10
    out = ['<?xml version="1.0" encoding="utf-8"?>',
           '<svg version="1.1" id="BackgroundSVG" xmlns="http://www.w3.org/2000/svg"',
           f'    viewBox="0 0 {w} {h}">',
           "    <defs>",
           '        <linearGradient id="darkSq" x1="0" y1="0" x2="1" y2="1">',
           f'            <stop offset="0" stop-color="{DARK_GRADIENT[0]}" />',
           f'            <stop offset="1" stop-color="{DARK_GRADIENT[1]}" />',
           "        </linearGradient>",
           "    </defs>",
           f'    <rect x="0" y="0" width="{w}" height="{h}" fill="{LIGHT}" />',
           '    <g fill="url(#darkSq)">']
    for r in range(rows):
        for c in range(cols):
            if (r + c) % 2 == 0:
                out.append(f'        <rect x="{c * 10}" y="{r * 10}" width="10" height="10" />')
    out += ["    </g>", "</svg>"]
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("uni", help="path to the GamesmanUni checkout")
    ap.add_argument("--c-file", default="src/games/breakthrough/breakthrough.c")
    ap.add_argument("--overwrite", action="store_true",
                    help="replace pictures that already exist")
    args = ap.parse_args()

    uni = Path(args.uni)
    thumbs = uni / "src/models/images/thumbnail"
    backs = uni / "src/models/images/svg/breakthrough"
    if not thumbs.is_dir() or not backs.is_dir():
        sys.exit(f"{uni} does not look like a GamesmanUni checkout")

    written = skipped = 0
    for name, cols, rows, pawn_rows in read_boards(args.c_file):
        for path, svg in ((thumbs / f"breakthrough-{name}.svg", thumbnail(cols, rows, pawn_rows)),
                          (backs / f"{cols}x{rows}.svg", background(cols, rows))):
            if path.exists() and not args.overwrite:
                skipped += 1
                continue
            path.write_text(svg)
            written += 1
            print("wrote", path.relative_to(uni))
    print(f"{written} written, {skipped} already there (use --overwrite to replace)")


if __name__ == "__main__":
    main()

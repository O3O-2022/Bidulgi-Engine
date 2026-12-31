#!/usr/bin/env python3
"""Editor icon set drawn with PhotoCraft's headless CLI: the source of truth for Assets/Icons.

    python tools/make_icons.py                 # every icon, every size
    python tools/make_icons.py tool-move file  # just these
    python tools/make_icons.py --sheet out.png # also a contact sheet (all icons at 64, 32, 24 and 16 px)

Style ("two-tone solid"): one solid shape in the colour of its kind plus a second part at half strength of the same
colour; no outlines, no gradients, no gloss. Every icon is drawn on a 16-unit grid with its edges on whole units, and
each size is its own drawing (not a scaled picture), so edges stay sharp at 16 px; `i.big` (32 px and up) may add detail.
The 64 px files are Assets/Icons/<name>.png, the small ones Assets/Icons/{16,24,32}/<name>.png; the editor packs them
all into one atlas at start-up and draws the size that fits (UIContext::Icon).
PhotoCraft: set PHOTOCRAFT_CLI, or it is looked for in "C:/Program Files/PhotoCraft/photocraft-cli.exe".
"""
import json
import math
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "Assets" / "Icons"
CLI = os.environ.get("PHOTOCRAFT_CLI", r"C:\Program Files\PhotoCraft\photocraft-cli.exe")
FONT = "Arial-BoldMT"
SIZES = (16, 24, 32, 64)

# one colour per kind of thing
FG, INK = "#e4e8ee", "#161b22"  # neutral (tools, tabs) and the dark of cut-out details
MESH, CAMERA, LIGHT, PHYS, AUDIO = "#aab3c0", "#5aa9e6", "#e6c057", "#72c04e", "#b58cf0"
FX, UI, ANIM, GAME, NET = "#f59e32", "#2bb3a3", "#ef8a62", "#ec7fa9", "#7f9cf5"
LAND, SKY, FOLDER, PREFAB, SCENE = "#a9b84a", "#62b8e0", "#e6c057", "#4aa8cf", "#f59e32"
CPP, CS, PY, LUA, GRAPH, RED = "#4b8ee6", "#a172e0", "#e3c03a", "#6f8cf0", "#2bb3a3", "#ef6b62"
X, Y, Z = "#e0564e", "#72c04e", "#4aa0d8"

# 3 x 5 letters for the sizes where a font turns to mush
PIXEL = {"C": "111100100100111", "+": "000010111010000", "#": "101111101111101", "H": "101101111101101", "P": "111101111100100",
         "Y": "101101010010010", "L": "100100100100111", "U": "101101101101111", "A": "010101111101101", "J": "001001001101111",
         "S": "111100111001111"}


def half(c, a=0.5):
    """The second tone: the same colour at half strength, so it sits on any surface."""
    return [int(c[1:3], 16) / 255, int(c[3:5], 16) / 255, int(c[5:7], 16) / 255, a]


class Icon:
    def __init__(self, size):
        self.ops = []
        self.size = size
        self.k = size / 16  # units -> pixels
        self.big = size >= 32

    def shape(self, **p):
        self.ops.append(("shape.create", p))
        return self

    def _path(self, pts, closed):
        return {"subpaths": [{"closed": closed, "knots": [[x * self.k, y * self.k] for x, y in pts]}]}

    def rect(self, x, y, w, h, fill, r=0):
        k = self.k
        return self.shape(kind="roundedRect" if r else "rect", rect=[x * k, y * k, w * k, h * k], radii=r * k, fill=fill)

    def ellipse(self, cx, cy, r, fill, ry=None):
        k, ry = self.k, ry or r
        return self.shape(kind="ellipse", rect=[(cx - r) * k, (cy - ry) * k, 2 * r * k, 2 * ry * k], fill=fill)

    def poly(self, pts, fill):
        return self.shape(kind="path", path=self._path(pts, True), fill=fill)

    def lines(self, pts, color, width=2, closed=False, cap="butt", join="miter"):
        return self.shape(kind="path", path=self._path(pts, closed), fill=None,
                          stroke={"width": width * self.k, "color": color, "cap": cap, "join": join, "align": "center"})

    def arc(self, cx, cy, r, a0, a1, color, width=2, ry=None):
        n, ry = 32, ry or r
        a = [math.radians(a0 + (a1 - a0) * i / n) for i in range(n + 1)]
        return self.lines([(cx + r * math.cos(t), cy - ry * math.sin(t)) for t in a], color, width, join="round")

    def curve(self, f, a, b, color, width=2):
        return self.lines([f(a + (b - a) * i / 32) for i in range(33)], color, width, cap="round", join="round")

    def pie(self, cx, cy, r, a0, a1, color):
        a = [math.radians(a0 + (a1 - a0) * i / 32) for i in range(33)]
        return self.poly([(cx, cy)] + [(cx + r * math.cos(t), cy - r * math.sin(t)) for t in a], color)

    def star(self, cx, cy, r, color, inner=0.36, n=4):
        pts = []
        for i in range(2 * n):
            q, a = (r if i % 2 == 0 else r * inner), math.pi * i / n - math.pi / 2
            pts.append((cx + q * math.cos(a), cy + q * math.sin(a)))
        return self.poly(pts, color)

    def text(self, cx, y, s, color):
        """Letters centred on cx with their top at y, 5 units high: pixels when small, the font when there is room."""
        if self.big:
            size = 6.6 * self.k
            self.ops.append(("type.create", {"x": cx * self.k, "y": (y + 4.9) * self.k, "text": s, "align": "center", "font": FONT, "size": size, "color": color}))
            return self
        x = cx - (len(s) * 4 - 1) / 2
        x = math.floor(x)
        for ch in s:
            bits = PIXEL[ch.upper()]
            for row in range(5):
                run = 0
                for col in range(4):
                    if col < 3 and bits[row * 3 + col] == "1":
                        run += 1
                    elif run:
                        self.rect(x + col - run, y + row, run, 1, color)
                        run = 0
            x += 4
        return self

    # --- shared pieces ----------------------------------------------------------------------------------------
    def cube(self, cx, cy, s, c):
        """A box seen from a corner: lit top, solid left, half-strength right."""
        w = s * 0.875
        self.poly([(cx, cy - s), (cx + w, cy - s / 2), (cx, cy), (cx - w, cy - s / 2)], half(c, 0.78))
        self.poly([(cx - w, cy - s / 2), (cx, cy), (cx, cy + s), (cx - w, cy + s / 2)], c)
        return self.poly([(cx, cy), (cx + w, cy - s / 2), (cx + w, cy + s / 2), (cx, cy + s)], half(c, 0.45))

    def doc(self, c):
        """The sheet behind a file's sign: half strength, with the folded corner solid."""
        self.poly([(2, 1), (10, 1), (14, 5), (14, 15), (2, 15)], half(c, 0.38))
        return self.poly([(10, 1), (14, 5), (10, 5)], c)

    def code(self, c, s, ink="#ffffff"):
        """A source file: a solid block of the language's colour with its letters."""
        self.poly([(2, 1), (10, 1), (14, 5), (14, 7), (2, 7)], half(c, 0.45)).poly([(10, 1), (14, 5), (10, 5)], c)
        self.rect(1, 7, 14, 8, c, r=1)
        return self.text(8, 8.5 if self.big else 9, s, ink)

    def screen(self, c):
        self.rect(1, 2, 14, 12, half(c, 0.38), r=1)
        return self.rect(1, 2, 14, 3, c)

    def mountains(self, x, y, w, h, c):
        self.poly([(x + w * 0.4, y + h), (x + w * 0.7, y + h * 0.3), (x + w, y + h)], half(c))
        return self.poly([(x, y + h), (x + w * 0.35, y), (x + w * 0.7, y + h)], c)

    def ball(self, cx, cy, r, c):
        """A round body: half strength, the lit side a solid disc shifted to the top left (the rest is its shade)."""
        self.ellipse(cx, cy, r, half(c))
        a = [math.radians(v) for v in range(0, 360, 6)]
        q, o = r * 0.78, r * 0.22 * math.sqrt(0.5)
        return self.poly([(cx - o + q * math.cos(t), cy - o - q * math.sin(t)) for t in a], c)

    def layers(self, cx, cy, w, c):
        """A scene: sheets lying on each other."""
        for dy, col in ((w * 0.6, half(c, 0.45)), (w * 0.3, half(c, 0.45)), (0, c)):
            self.poly([(cx, cy - w * 0.5 + dy), (cx + w, cy + dy), (cx, cy + w * 0.5 + dy), (cx - w, cy + dy)], col)
        return self

    def person(self, cx, y, c, body=None):
        self.ellipse(cx, y + 2.5, 2.5, c)
        return self.poly([(cx - 4, y + 13), (cx - 4, y + 8), (cx - 2, y + 6), (cx + 2, y + 6), (cx + 4, y + 8), (cx + 4, y + 13)], body or half(c))

    def film(self, c):
        self.rect(1, 3, 14, 10, half(c, 0.38))
        for x in (2, 5, 8, 11):
            self.rect(x + 0.5, 1, 2, 2, c).rect(x + 0.5, 13, 2, 2, c)
        return self

    def nodes(self, c):
        self.lines([(5, 4), (8, 4), (8, 12), (11, 12)], half(c), 2).lines([(5, 4), (11, 4)], half(c), 2)
        return self.rect(1, 2, 5, 5, c, r=1).rect(10, 1, 5, 5, c, r=1).rect(10, 10, 5, 5, c, r=1)

    def speaker(self, c, x=1):
        return self.poly([(x, 5), (x + 3, 5), (x + 7, 2), (x + 7, 14), (x + 3, 11), (x, 11)], c)

    def wave(self, x0, x1, y, amp, c, width=2, periods=1.5):
        return self.curve(lambda t: (x0 + (x1 - x0) * t, y + amp * math.sin(t * periods * 2 * math.pi)), 0, 1, c, width)

    def key(self, x, y, r, c):
        return self.poly([(x, y - r), (x + r, y), (x, y + r), (x - r, y)], c)


ICONS = {}


def icon(*names):
    def deco(fn):
        for n in names:
            ICONS[n] = fn
        return fn
    return deco


# ---------------------------------------------------------------- tools and window tabs: neutral, the caller tints ---
@icon("tool-select")
def _(i):
    i.poly([(2, 0), (2, 13), (6, 10), (13, 10)], FG).poly([(6, 10), (9.5, 9.5), (13, 15), (9, 16)], half(FG, 0.65))


@icon("tool-move")
def _(i):
    i.rect(7, 3, 2, 10, half(FG, 0.7)).rect(3, 7, 10, 2, half(FG, 0.7))
    for p in ([(8, 0), (11, 4), (5, 4)], [(8, 16), (5, 12), (11, 12)], [(0, 8), (4, 5), (4, 11)], [(16, 8), (12, 11), (12, 5)]):
        i.poly(p, FG)


@icon("tool-rotate")
def _(i):
    i.arc(7, 8, 5.5, 0, 270, half(FG, 0.65), 3).poly([(8, 8), (16, 8), (12, 13)], FG).rect(5.5, 6.5, 3, 3, FG)


@icon("tool-scale")
def _(i):
    i.rect(1, 1, 14, 14, half(FG, 0.35)).rect(1, 8, 7, 7, FG)
    i.poly([(14, 2), (14, 8), (8, 2)], FG)


@icon("tool-view")
def _(i):
    eye = [(16 * t / 16, 8 - 6 * math.sin(math.pi * t / 16)) for t in range(17)] + [(16 - 16 * t / 16, 8 + 6 * math.sin(math.pi * t / 16)) for t in range(17)]
    i.poly(eye, half(FG)).ellipse(8, 8, 4, FG).ellipse(8, 8, 1.5, INK)


@icon("tool-measure")
def _(i):
    i.rect(0, 4, 16, 8, half(FG))
    for x in range(1, 16, 3):
        i.rect(x, 4, 1, 6 if x in (1, 7, 13) else 4, FG)


@icon("tool-blockout")
def _(i):
    i.poly([(1, 15), (1, 11), (6, 11), (6, 7), (11, 7), (11, 3), (15, 3), (15, 15)], half(FG))
    i.rect(1, 10, 5, 2, FG).rect(6, 6, 5, 2, FG).rect(11, 2, 4, 2, FG)


@icon("tool-snap")
def _(i):
    i.arc(8, 8, 5, 180, 360, FG, 4).rect(1, 5, 4, 3, FG).rect(11, 5, 4, 3, FG)
    i.rect(1, 1, 4, 4, half(FG)).rect(11, 1, 4, 4, half(FG))


@icon("tab-hierarchy")
def _(i):
    i.rect(1, 1, 6, 4, FG).rect(9, 6, 6, 4, FG).rect(9, 12, 6, 4, FG)
    i.rect(3, 5, 2, 10, half(FG)).rect(5, 7, 4, 2, half(FG)).rect(5, 13, 4, 2, half(FG))


@icon("tab-scene")
def _(i):
    i.cube(8, 8, 5, FG)
    for x, y, w, h in ((1, 1, 4, 2), (1, 1, 2, 4), (11, 1, 4, 2), (13, 1, 2, 4), (1, 13, 4, 2), (1, 11, 2, 4), (11, 13, 4, 2), (13, 11, 2, 4)):
        i.rect(x, y, w, h, half(FG, 0.6) if (w, h) == (4, 2) else half(FG, 0.6))


@icon("tab-game")
def _(i):
    i.rect(1, 2, 14, 12, half(FG), r=1).poly([(6, 4), (12, 8), (6, 12)], FG)


@icon("tab-inspector")
def _(i):
    for y, x in ((2, 9), (7, 3), (12, 7)):
        i.rect(1, y, 14, 2, half(FG)).rect(x, y - 1, 3, 4, FG)


@icon("tab-project")
def _(i):
    i.rect(1, 2, 6, 3, FG).rect(1, 4, 14, 10, half(FG)).rect(1, 6, 14, 8, FG)


@icon("tab-console")
def _(i):
    i.rect(1, 2, 14, 12, half(FG, 0.38), r=1).lines([(4, 5), (7, 8), (4, 11)], FG, 2).rect(8, 10, 5, 2, FG)


@icon("tab-buildlog")
def _(i):
    i.poly([(0.5, 12.5), (8, 5), (11, 8), (3.5, 15.5)], half(FG, 0.6)).poly([(5, 4), (9, 0), (16, 7), (12, 11)], FG)


@icon("tab-profiler")
def _(i):
    i.rect(1, 9, 3, 6, half(FG)).rect(5, 5, 3, 10, FG).rect(9, 7, 3, 8, half(FG)).rect(13, 1, 2, 14, FG)


@icon("tab-history")
def _(i):
    i.ellipse(8, 8, 7, half(FG)).rect(7, 3, 2, 6, FG).rect(7, 7, 5, 2, FG)


def gear(i, cx, cy, r, c, hole):
    for k in range(4):
        a = math.pi * k / 4
        dx, dy = math.cos(a) * r, math.sin(a) * r
        i.lines([(cx - dx, cy - dy), (cx + dx, cy + dy)], c, r * 0.42)
    i.ellipse(cx, cy, r * 0.74, c)
    return i.ellipse(cx, cy, r * 0.32, hole)


@icon("tab-settings")
def _(i):
    gear(i, 8, 8, 7.5, FG, INK)


@icon("tab-runtime")
def _(i):
    i.rect(1, 2, 14, 12, half(FG, 0.38), r=1).lines([(1, 9), (4, 9), (6, 4), (9, 12), (11, 8), (15, 8)], FG, 1.6)


@icon("tab-sequencer")
def _(i):
    for y, x, w in ((2, 1, 8), (7, 5, 10), (12, 3, 6)):
        i.rect(1, y, 14, 3, half(FG, 0.3)).rect(x, y, w, 3, FG)


@icon("tab-problems")
def _(i):
    i.poly([(8, 0), (16, 15), (0, 15)], half(FG, 0.6)).rect(7, 5, 2, 5, FG).rect(7, 11, 2, 2, FG)


@icon("tab-graph")
def _(i):
    i.nodes(FG)


@icon("tab-text")
def _(i):
    i.rect(1, 1, 14, 14, half(FG, 0.3), r=1)
    for y, w in ((4, 10), (7, 8), (10, 10)):
        i.rect(3, y, w, 2, FG)


@icon("tab-ai")
def _(i):
    i.star(6.5, 9, 6.8, FG, 0.42).star(13, 3, 3, half(FG, 0.65), 0.42)


@icon("tab-vfx")
def _(i):
    i.star(8, 8, 8, FG, 0.36)
    for x in (3, 13):
        for y in (3, 13):
            i.ellipse(x, y, 1.5, half(FG, 0.6))


@icon("tab-guide")
def _(i):
    i.poly([(1, 2), (8, 4), (8, 14), (1, 12)], FG).poly([(15, 2), (8, 4), (8, 14), (15, 12)], half(FG))


@icon("tab-packages")
def _(i):
    i.rect(1, 5, 14, 10, half(FG)).rect(1, 2, 14, 4, FG).rect(6, 8, 4, 2, FG)


@icon("tab-skeleton")
def _(i):
    i.lines([(4, 12), (12, 4)], half(FG, 0.65), 3.5)
    for x, y in ((3, 10.5), (5.5, 13), (10.5, 3), (13, 5.5)):
        i.ellipse(x, y, 2.5, FG)


@icon("tab-timeline")
def _(i):
    i.rect(1, 5, 6, 3, half(FG)).rect(4, 9, 11, 3, half(FG)).rect(1, 13, 8, 2, half(FG))
    i.rect(9, 3, 2, 13, FG).poly([(6, 0), (14, 0), (10, 5)], FG)


# ---------------------------------------------------------------- components: scene and drawing ---
@icon("comp-transform")
def _(i):
    i.rect(4, 3, 2, 9, Y).poly([(5, 0), (8, 4), (2, 4)], Y)
    i.rect(4, 10, 9, 2, X).poly([(16, 11), (12, 14), (12, 8)], X)
    i.lines([(5, 11), (2, 14)], Z, 2).poly([(0, 16), (0, 11), (5, 16)], Z)


@icon("comp-mesh")
def _(i):
    i.cube(8, 8, 7, MESH)


@icon("comp-blockout")
def _(i):
    i.poly([(1, 15), (1, 11), (6, 11), (6, 7), (11, 7), (11, 3), (15, 3), (15, 15)], half(MESH))
    i.rect(1, 10, 5, 2, MESH).rect(6, 6, 5, 2, MESH).rect(11, 2, 4, 2, MESH)


@icon("comp-light")
def _(i):
    i.ellipse(8, 6, 5, LIGHT).poly([(4, 8), (12, 8), (10, 11), (6, 11)], LIGHT)
    i.rect(6, 12, 4, 1, half(LIGHT)).rect(6, 14, 4, 1, half(LIGHT))


@icon("comp-sun")
def _(i):
    for a in range(8):
        dx, dy = math.cos(a * math.pi / 4), math.sin(a * math.pi / 4)
        i.lines([(8 + 5 * dx, 8 + 5 * dy), (8 + 7.6 * dx, 8 + 7.6 * dy)], half(LIGHT, 0.6), 2)
    i.ellipse(8, 8, 4, LIGHT)


@icon("comp-spot")
def _(i):
    i.poly([(5, 6), (11, 6), (15, 15), (1, 15)], half(LIGHT, 0.4)).poly([(6, 1), (10, 1), (12, 7), (4, 7)], LIGHT)


@icon("comp-camera")
def _(i):
    i.rect(0, 3, 11, 10, CAMERA, r=1).poly([(12, 7), (16, 4), (16, 12), (12, 9)], half(CAMERA, 0.6)).ellipse(5.5, 8, 2.5, INK)


@icon("comp-bookmark")
def _(i):
    i.rect(3, 1, 10, 5, CAMERA).poly([(3, 6), (13, 6), (13, 15), (8, 11), (3, 15)], half(CAMERA, 0.6))


@icon("comp-camera-shake")
def _(i):
    i.rect(3, 4, 10, 8, CAMERA, r=1).ellipse(8, 8, 2.5, INK)
    i.arc(8, 8, 7, 140, 220, half(CAMERA, 0.65), 2).arc(8, 8, 7, -40, 40, half(CAMERA, 0.65), 2)


@icon("comp-reflection-probe")
def _(i):
    i.ball(8, 6.5, 5.5, LIGHT).rect(2, 13, 12, 2, half(LIGHT, 0.6))


@icon("comp-light-probe")
def _(i):
    i.rect(3, 3, 10, 10, half(LIGHT, 0.35))
    for x in (3, 13):
        for y in (3, 13):
            i.ellipse(x, y, 2, LIGHT)
    i.ellipse(8, 8, 2, LIGHT)


@icon("comp-sky")
def _(i):
    i.ellipse(11, 5, 3, LIGHT)
    i.ellipse(5, 10, 3.5, SKY).ellipse(9, 8.5, 4, SKY).ellipse(12.5, 10.5, 3, SKY).rect(5, 10, 8, 3.5, SKY)


@icon("comp-color-grading")
def _(i):
    i.ellipse(8, 5.5, 4.5, half(RED, 0.85)).ellipse(5.5, 10.5, 4.5, half(PHYS, 0.75)).ellipse(10.5, 10.5, 4.5, half(CAMERA, 0.75))


@icon("comp-post-process")
def _(i):
    i.rect(1, 2, 14, 12, half(FX, 0.38), r=1).star(8, 8, 5.5, FX, 0.34)


@icon("comp-particles")
def _(i):
    i.star(6.5, 9, 6.8, FX, 0.42).star(13, 3, 3, half(FX, 0.65), 0.42).ellipse(13, 13, 2, half(FX))


@icon("comp-water")
def _(i):
    i.wave(1, 15, 4, 1.4, SKY).wave(1, 15, 8.5, 1.4, half(SKY, 0.65)).wave(1, 15, 13, 1.4, half(SKY, 0.4))


@icon("comp-terrain")
def _(i):
    i.mountains(0, 2, 16, 12, LAND).ellipse(13, 3.5, 2, half(LAND))


@icon("comp-spline")
def _(i):
    i.curve(lambda t: (3 + 10 * t, 12.5 - 9 * (3 * t * t - 2 * t * t * t)), 0, 1, half(LAND, 0.65), 3)
    i.rect(0, 10, 6, 5, LAND).rect(10, 1, 6, 5, LAND)


@icon("comp-spline-follower")
def _(i):
    i.curve(lambda t: (2 + 12 * t, 14 - 12 * (3 * t * t - 2 * t * t * t)), 0, 1, half(LAND), 3)
    i.ellipse(8, 8, 5, LAND).poly([(6, 5), (11, 8), (6, 11)], INK)


@icon("comp-spline-mesh")
def _(i):
    i.poly([(5, 1), (11, 1), (15, 15), (1, 15)], half(LAND)).poly([(5, 1), (6, 1), (4, 15), (1, 15)], LAND).poly([(10, 1), (11, 1), (15, 15), (12, 15)], LAND)
    i.rect(7, 2, 2, 3, LAND).rect(7, 7, 2, 3, LAND).rect(7, 12, 2, 3, LAND)


@icon("comp-spline-scatter")
def _(i):
    i.rect(1, 13, 14, 2, half(LAND, 0.6))
    i.poly([(5, 1), (9, 10), (1, 10)], LAND).rect(4, 10, 2, 3, LAND).poly([(12, 5), (15, 11), (9, 11)], half(LAND, 0.75)).rect(11, 11, 2, 2, half(LAND, 0.75))


@icon("comp-world")
def _(i):
    i.ellipse(8, 8, 7, half(SKY)).ellipse(8, 8, 3, SKY, ry=7).rect(1, 7, 14, 2, SKY)


@icon("comp-sprite")
def _(i):
    i.rect(1, 1, 14, 14, half(CAMERA, 0.38), r=1).mountains(2, 6, 12, 7, CAMERA).ellipse(11.5, 4.5, 1.5, CAMERA)


@icon("comp-sprite-anim")
def _(i):
    i.rect(5, 1, 10, 10, half(CAMERA, 0.38)).rect(3, 3, 10, 10, half(CAMERA)).rect(1, 5, 10, 10, CAMERA).poly([(4, 7), (9, 10), (4, 13)], INK)


@icon("comp-tilemap")
def _(i):
    for y in range(3):
        for x in range(3):
            i.rect(1 + 5 * x, 1 + 5 * y, 4, 4, CAMERA if (x + y) % 2 == 0 else half(CAMERA, 0.45))


@icon("comp-decal")
def _(i):
    i.poly([(1, 11), (8, 7), (15, 11), (8, 15)], half(FX)).poly([(4, 11), (8, 9), (12, 11), (8, 13)], FX).rect(7, 1, 2, 5, FX).poly([(5, 5), (11, 5), (8, 8)], FX)


@icon("comp-nav-agent")
def _(i):
    i.lines([(2, 14), (7, 14), (7, 9), (11, 9)], half(GAME, 0.6), 2).ellipse(2.5, 14, 1.5, GAME)
    i.poly([(8, 5), (15, 5), (11.5, 12)], GAME).ellipse(11.5, 4.5, 3.5, GAME).ellipse(11.5, 4.5, 1.5, INK)


@icon("comp-nav-mesh")
def _(i):
    i.poly([(1, 13), (5, 3), (9, 8)], GAME).poly([(1, 13), (9, 8), (10, 14)], half(GAME)).poly([(5, 3), (15, 4), (9, 8)], half(GAME, 0.65)).poly([(15, 4), (10, 14), (9, 8)], half(GAME, 0.35))


@icon("comp-nav-obstacle")
def _(i):
    i.ellipse(8, 13, 7, half(GAME), ry=2).poly([(7, 1), (9, 1), (13, 13), (3, 13)], GAME).rect(5, 8, 6, 2, INK)


@icon("comp-behavior-tree")
def _(i):
    i.lines([(8, 5), (8, 8), (3, 8), (3, 11)], half(GAME, 0.6), 2).lines([(8, 8), (13, 8), (13, 11)], half(GAME, 0.6), 2)
    i.rect(5, 1, 6, 4, GAME, r=1).rect(1, 11, 5, 4, GAME, r=1).rect(10, 11, 5, 4, GAME, r=1)


@icon("comp-ai-perception")
def _(i):
    i.poly([(4, 8), (15, 1), (15, 15)], half(GAME)).ellipse(5, 8, 4, GAME).ellipse(6, 8, 1.5, INK)


@icon("comp-audio-zone")
def _(i):
    i.rect(1, 1, 14, 14, half(AUDIO, 0.38), r=2).poly([(3, 6), (5, 6), (8, 3), (8, 13), (5, 10), (3, 10)], AUDIO).arc(8, 8, 4, -50, 50, AUDIO, 2)


# ---------------------------------------------------------------- components: physics ---
@icon("comp-rigidbody")
def _(i):
    i.arc(8, 4, 2.5, 0, 360, half(PHYS, 0.65), 2).poly([(4, 6), (12, 6), (15, 15), (1, 15)], PHYS)


@icon("comp-rigidbody-2d")
def _(i):
    i.poly([(6, 1), (13, 4), (10, 11), (3, 8)], PHYS).rect(1, 13, 14, 2, half(PHYS, 0.6))


@icon("comp-collider")
def _(i):
    i.rect(1, 1, 14, 14, half(PHYS, 0.35))
    for x in (1, 11):
        for y in (1, 13):
            i.rect(x, y, 4, 2, PHYS)
    for x in (1, 13):
        for y in (1, 11):
            i.rect(x, y, 2, 4, PHYS)
    i.rect(6, 6, 4, 4, PHYS)


@icon("comp-collider-2d")
def _(i):
    i.ellipse(8, 8, 7, half(PHYS, 0.4))
    for a in (0, 90, 180, 270):
        i.arc(8, 8, 6, a + 20, a + 70, PHYS, 2)
    i.ellipse(8, 8, 2, PHYS)


@icon("comp-physics-material")
def _(i):
    i.ball(11, 5, 4, PHYS).rect(1, 13, 14, 2, half(PHYS, 0.6)).lines([(1, 5), (5, 12), (8, 9)], half(PHYS, 0.6), 2, join="round")


@icon("comp-ragdoll")
def _(i):
    i.ellipse(8, 3, 3, PHYS).rect(6, 6, 4, 5, PHYS)
    i.lines([(7, 7), (2, 5)], half(PHYS, 0.65), 2.5).lines([(9, 7), (14, 9)], half(PHYS, 0.65), 2.5)
    i.lines([(7, 10), (3, 15.5)], half(PHYS, 0.65), 2.5).lines([(9, 10), (13.5, 15)], half(PHYS, 0.65), 2.5)


@icon("comp-spring")
def _(i):
    i.rect(2, 1, 12, 2, half(PHYS)).rect(2, 13, 12, 2, half(PHYS))
    for y in (3, 6, 9):
        i.poly([(3, y), (13, y + 2), (13, y + 4), (3, y + 2)], PHYS)


# ---------------------------------------------------------------- components: animation, sound ---
@icon("comp-morph")  # a face: blend shapes
def _(i):
    i.ellipse(8, 8, 7, ANIM).ellipse(5.5, 6, 1.25, INK).ellipse(10.5, 6, 1.25, INK).pie(8, 9, 4, 180, 360, INK)


@icon("comp-animator")
def _(i):
    i.ellipse(10.5, 2.5, 2.5, ANIM).lines([(9.5, 5), (7, 10.5)], ANIM, 4)
    i.lines([(7, 10), (11, 12), (10, 16)], ANIM, 2.5).lines([(7, 10), (5, 13), (0.5, 13)], half(ANIM, 0.65), 2.5)
    i.lines([(9, 6), (14, 8.5)], half(ANIM, 0.65), 2.5).lines([(9, 6), (5, 5), (2.5, 8.5)], half(ANIM, 0.65), 2.5)


@icon("comp-ik")
def _(i):
    i.lines([(3, 3), (13, 6), (7, 13)], half(ANIM), 3).ellipse(3, 3, 3, ANIM).ellipse(13, 6, 3, ANIM).ellipse(7, 13, 3, ANIM)


@icon("comp-sequence")
def _(i):
    i.rect(1, 6, 14, 9, half(ANIM)).poly([(1, 3), (14, 0), (15, 3), (1, 6)], ANIM).poly([(6, 8), (11, 10.5), (6, 13)], ANIM)


@icon("comp-rotator")
def _(i):
    i.arc(8, 8, 5.5, 0, 180, ANIM, 3).poly([(9, 8), (16, 8), (13, 12.5)], ANIM)
    i.arc(8, 8, 5.5, 180, 360, half(ANIM, 0.6), 3).poly([(0, 8), (7, 8), (3, 3.5)], half(ANIM, 0.6))


@icon("comp-audio")
def _(i):
    i.speaker(AUDIO).arc(8, 8, 3, -50, 50, half(AUDIO, 0.65), 2).arc(8, 8, 6, -50, 50, half(AUDIO, 0.65), 2)


@icon("comp-audio-listener")
def _(i):
    i.arc(8, 8, 5.5, 0, 180, half(AUDIO, 0.6), 3).rect(0, 8, 5, 7, AUDIO, r=1).rect(11, 8, 5, 7, AUDIO, r=1)


# ---------------------------------------------------------------- components: game, network, UI, scripts ---
@icon("comp-game-mode")
def _(i):
    i.rect(0, 3, 16, 10, half(GAME), r=4).rect(2, 7, 6, 2, GAME).rect(4, 5, 2, 6, GAME).rect(10, 8, 2, 2, GAME).rect(12, 5, 2, 2, GAME)


@icon("comp-health")
def _(i):
    i.ellipse(4.7, 5.5, 3.7, RED).ellipse(11.3, 5.5, 3.7, half(RED, 0.6)).poly([(1.6, 7.5), (8, 5), (8, 15)], RED).poly([(14.4, 7.5), (8, 5), (8, 15)], half(RED, 0.6))


@icon("comp-player-move")
def _(i):
    i.person(4.5, 1, GAME, half(GAME, 0.65)).poly([(16, 8), (10, 13), (10, 3)], GAME)


@icon("comp-player-start")
def _(i):
    i.rect(2, 1, 2, 14, GAME).poly([(4, 1), (15, 1), (12, 5), (15, 9), (4, 9)], half(GAME, 0.65)).rect(0, 13, 8, 2, GAME)


@icon("comp-quest")
def _(i):
    i.rect(2, 2, 12, 13, half(GAME), r=1).rect(5, 1, 6, 3, GAME)
    i.lines([(4, 9), (7, 12), (12, 6)], GAME, 2)


@icon("comp-network")
def _(i):
    i.lines([(8, 4), (3, 12)], half(NET), 2).lines([(8, 4), (13, 12)], half(NET), 2).lines([(3, 12), (13, 12)], half(NET), 2)
    i.ellipse(8, 3.5, 3, NET).ellipse(3, 12, 2.5, NET).ellipse(13, 12, 2.5, NET)


@icon("comp-network-transform")
def _(i):
    i.rect(0, 3, 10, 3, NET).poly([(16, 4.5), (10, 9), (10, 0)], NET).rect(6, 10, 10, 3, half(NET, 0.6)).poly([(0, 11.5), (6, 7), (6, 16)], half(NET, 0.6))


@icon("comp-ui-canvas")
def _(i):
    i.screen(UI).rect(3, 7, 4, 5, UI).rect(9, 7, 4, 2, UI)


@icon("comp-ui-element")
def _(i):
    i.rect(1, 1, 14, 8, half(UI), r=1).rect(3, 4, 5, 2, UI).poly([(8, 5), (8, 15), (10.5, 12.5), (15, 12.5)], UI)


@icon("comp-ui-look")
def _(i):
    i.rect(1, 3, 14, 10, half(UI, 0.38), r=3).rect(1, 3, 14, 3, UI, r=1).ellipse(11.5, 10, 2, UI).ellipse(6, 10, 2, half(UI, 0.75))


@icon("comp-ui-motion")
def _(i):
    i.rect(7, 3, 8, 10, UI, r=2).rect(1, 5, 4, 1.5, half(UI)).rect(2, 8, 3, 1.5, half(UI)).rect(1, 11, 4, 1.5, half(UI))


@icon("comp-ui-fit")
def _(i):
    i.rect(1, 1, 14, 14, half(UI, 0.38), r=2).rect(4, 4, 8, 8, UI, r=1)


@icon("comp-ui-range")
def _(i):
    i.rect(1, 7, 14, 2, half(UI)).rect(3, 4, 3, 8, UI, r=1).rect(10, 4, 3, 8, UI, r=1)


@icon("comp-ui-press")
def _(i):
    i.rect(2, 6, 12, 7, UI, r=2).rect(5, 2, 6, 3, half(UI))


@icon("comp-ui-list")
def _(i):
    i.rect(2, 2, 12, 3, UI, r=1).rect(2, 7, 12, 3, half(UI)).rect(2, 12, 12, 2, half(UI))


@icon("comp-ui-hint")
def _(i):
    i.rect(1, 2, 14, 9, half(UI, 0.38), r=2).rect(4, 5, 8, 2, UI).poly([(6, 11), (10, 11), (8, 14)], half(UI, 0.38))


@icon("comp-ui-screen")
def _(i):
    i.rect(1, 1, 14, 10, half(UI, 0.38), r=1).rect(3, 3, 10, 6, UI).rect(7, 11, 2, 2, UI).rect(4, 13, 8, 2, UI)


@icon("comp-subtitle")
def _(i):
    i.rect(1, 2, 14, 12, half(UI, 0.38), r=1).rect(3, 7, 10, 2, UI).rect(4, 10, 8, 2, UI)


@icon("comp-graph")
def _(i):
    i.nodes(GRAPH)


@icon("comp-lua")
def _(i):
    i.ellipse(7, 9, 6, LUA).ellipse(13, 3, 2, half(LUA, 0.65)).ellipse(9, 7, 2, INK)


def braces(i, c):
    i.rect(0, 1, 16, 14, half(c, 0.35), r=2)
    i.lines([(6, 4.5), (3, 8), (6, 11.5)], c, 2).lines([(10, 4.5), (13, 8), (10, 11.5)], c, 2)
    return i


@icon("comp-script")
def _(i):
    braces(i, CS)


@icon("comp-component")
def _(i):
    i.rect(1, 1, 14, 14, half(MESH, 0.4), r=2).rect(5, 5, 6, 6, MESH, r=1)


# ---------------------------------------------------------------- hierarchy ---
@icon("obj-scene")
def _(i):
    i.layers(8, 5.5, 7.5, SCENE)


@icon("obj-prefab")
def _(i):
    i.cube(8, 8, 7, PREFAB)


@icon("obj-object")
def _(i):
    i.ellipse(8, 8, 6.5, half(MESH, 0.5)).ellipse(8, 8, 3, MESH)


@icon("obj-group")
def _(i):  # nothing on it, but objects under it
    i.rect(5, 5, 10, 10, half(MESH, 0.4), r=1).rect(1, 1, 9, 9, MESH, r=1)


# ---------------------------------------------------------------- folders and files ---
@icon("folder")
def _(i):
    i.poly([(1, 2), (6, 2), (8, 4), (15, 4), (15, 7), (1, 7)], half(FOLDER, 0.6)).rect(1, 6, 14, 8, FOLDER)


@icon("folder-open")
def _(i):
    i.poly([(1, 2), (6, 2), (8, 4), (14, 4), (14, 14), (1, 14)], half(FOLDER)).poly([(4, 7), (16, 7), (13, 14), (1, 14)], FOLDER)


@icon("file")
def _(i):
    i.doc(MESH).rect(4, 7, 8, 1, MESH).rect(4, 9, 8, 1, MESH).rect(4, 11, 5, 1, MESH)


@icon("file-text")
def _(i):
    i.doc(FG).rect(4, 6, 5, 2, FG).rect(4, 9, 8, 1, FG).rect(4, 11, 8, 1, FG)


@icon("file-scene")
def _(i):
    i.doc(SCENE).layers(8, 7, 5, SCENE)


@icon("file-prefab")
def _(i):
    i.doc(PREFAB).cube(8, 10, 4, PREFAB)


@icon("file-model")
def _(i):
    i.doc(MESH).cube(8, 10, 4, MESH)


@icon("file-material")
def _(i):
    i.ball(8, 8, 7, FX)


@icon("file-matinst")
def _(i):
    i.ellipse(10.5, 10.5, 4.5, half(FX)).ball(6, 6, 5, FX)


@icon("file-texture")
def _(i):
    i.rect(1, 2, 14, 12, half(SKY, 0.38), r=1).mountains(2, 6, 12, 7, SKY).ellipse(11.5, 5, 1.5, SKY)


@icon("file-audio")
def _(i):
    i.doc(AUDIO).rect(7, 6, 1.5, 7, AUDIO).rect(7, 6, 4, 2, AUDIO).ellipse(6.5, 12, 2, AUDIO, ry=1.6)


@icon("file-font")
def _(i):
    i.doc(FG).rect(4, 7, 8, 2, FG).rect(7, 7, 2, 7, FG)


@icon("file-lut")
def _(i):
    i.doc(MESH)
    for k, c in enumerate((RED, PHYS, CAMERA)):
        i.rect(4 + 3 * k, 7, 2, 6, c)


@icon("file-shader")
def _(i):
    i.doc(UI).star(8, 9.5, 4.5, UI, 0.36)


@icon("file-json")
def _(i):
    i.doc(PY).lines([(6.5, 7), (4.5, 10), (6.5, 13)], PY, 1.5).lines([(9.5, 7), (11.5, 10), (9.5, 13)], PY, 1.5)


@icon("file-cs")
def _(i):
    i.code(CS, "C#")


@icon("file-h")
def _(i):
    i.code("#3b6fc0", "H")


@icon("file-cpp")
def _(i):
    i.code(CPP, "C++" if i.big else "C+")


@icon("file-lua")
def _(i):
    i.code("#4f69d9", "LUA")


@icon("file-py")
def _(i):
    i.code(PY, "PY", INK)


@icon("file-graph")
def _(i):
    i.doc(GRAPH).lines([(5, 8), (11, 12)], half(GRAPH, 0.7), 1.5).rect(3, 6, 4, 4, GRAPH).rect(9, 10, 4, 4, GRAPH)


@icon("file-animgraph")
def _(i):
    i.doc(ANIM).lines([(5, 8), (11, 12)], half(ANIM, 0.7), 1.5).ellipse(5, 8, 2, ANIM).ellipse(11, 12, 2, ANIM)


@icon("file-anim")
def _(i):
    i.doc(ANIM).rect(3, 9, 10, 1, half(ANIM, 0.7)).key(5, 9.5, 2.5, ANIM).key(11, 9.5, 2.5, ANIM)


@icon("file-montage")
def _(i):
    i.doc(ANIM).rect(4, 7, 5, 2, ANIM).rect(7, 9, 5, 2, half(ANIM, 0.75)).rect(4, 11, 4, 2, ANIM)


@icon("file-sequence")
def _(i):
    i.film(ANIM).poly([(6, 5), (11, 8), (6, 11)], ANIM)


@icon("file-vfx")
def _(i):
    i.doc(FX).star(7, 10, 4.5, FX, 0.32).ellipse(11, 7, 1, FX)


@icon("file-table")
def _(i):
    i.rect(1, 2, 14, 12, half(PHYS, 0.38)).rect(1, 2, 14, 3, PHYS)
    i.rect(5, 5, 1, 9, PHYS).rect(10, 5, 1, 9, PHYS).rect(1, 9, 14, 1, PHYS)


@icon("file-ui")
def _(i):
    i.screen(UI).rect(3, 7, 10, 2, UI).rect(3, 10, 6, 2, UI)


@icon("file-terrain")
def _(i):
    i.doc(LAND).mountains(3, 7, 10, 6, LAND)


# ---------------------------------------------------------------- build --------------------------------------
def out_path(name, size):
    return OUT / f"{name}.png" if size == 64 else OUT / str(size) / f"{name}.png"


def render(name, size):
    i = Icon(size)
    ICONS[name](i)
    args = [CLI, "run", "--new", json.dumps({"width": size, "height": size, "background": "transparent", "name": name})]
    for cmd, params in i.ops:
        params = {k: v for k, v in params.items() if not (k == "stroke" and v is None) and not (k == "radii" and not v)}
        args += ["--cmd", cmd, "--params", json.dumps(params)]
    out = out_path(name, size)
    args += ["--out", str(out)]
    r = subprocess.run(args, capture_output=True, text=True, encoding="utf-8", errors="replace")
    problems = [l for l in (r.stdout + r.stderr).splitlines() if ("error" in l.lower() or "not installed" in l) and not l.startswith('{"command"')]
    if r.returncode != 0 or not out.exists() or problems:
        raise SystemExit(f"{name} {size}: PhotoCraft failed ({r.returncode})\n" + "\n".join(problems or (r.stdout + r.stderr).splitlines()[-5:]))


def render_brand():
    """The engine's logo for the menu bar: the pigeon's head from branding/bidulgi-logo.png on a light tile (it is dark; needs Pillow)."""
    from PIL import Image, ImageDraw
    n = 260
    tile = Image.new("RGBA", (n, n), (240, 242, 245, 255))
    tile.alpha_composite(Image.open(OUT.parent.parent / "branding" / "bidulgi-logo.png").convert("RGBA").crop((128, 30, 128 + n, 30 + n)))
    mask = Image.new("L", (n * 4, n * 4), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, n * 4 - 1, n * 4 - 1), n * 4 * 0.22, fill=255)
    tile.putalpha(mask.resize((n, n), Image.LANCZOS))
    for size in SIZES:
        tile.resize((size, size), Image.LANCZOS).save(out_path("brand", size))


def contact_sheet(names, path):
    """All icons on the panel colour at 64, 32, 24 and 16 px, with names (a preview; needs Pillow)."""
    from PIL import Image, ImageDraw
    cols, cw, ch = 10, 124, 96
    sheet = Image.new("RGBA", (cols * cw, (len(names) + cols - 1) // cols * ch), (28, 34, 43, 255))
    d = ImageDraw.Draw(sheet)
    for k, n in enumerate(names):
        x, y = (k % cols) * cw + 8, (k // cols) * ch + 6
        for size, dx, dy in ((64, 0, 0), (32, 70, 0), (24, 70, 38), (16, 98, 42)):
            sheet.alpha_composite(Image.open(out_path(n, size)).convert("RGBA"), (x + dx, y + dy))
        d.text((x, y + 70), n, fill=(170, 179, 192, 255))
    sheet.save(path)


def main():
    argv = sys.argv[1:]
    sheet = None
    if "--sheet" in argv:
        k = argv.index("--sheet")
        sheet = argv[k + 1]
        del argv[k:k + 2]
    names = argv or list(ICONS)
    for n in names:
        if n not in ICONS:
            raise SystemExit(f"no icon {n} (have: {', '.join(ICONS)})")
    for size in SIZES:
        out_path("x", size).parent.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(6) as pool:
        for f in [pool.submit(render, n, s) for n in names for s in SIZES]:
            f.result()
    if not argv:
        render_brand()
    print(f"{len(names)} icons at {', '.join(map(str, SIZES))} px")
    if sheet:
        contact_sheet(list(ICONS), sheet)
        print("sheet", sheet)


if __name__ == "__main__":
    main()

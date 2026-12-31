#!/usr/bin/env python3
"""Draws the pictures of the "pixelhop" template by code (no downloads, no copied art) with the standard library only:
   python tools/gen_pixelhop.py
Writes Templates/pixelhop/Assets/Sprites/*.png, Scenes/Main.scene and Templates/thumbnails/pixelhop.png. Deterministic: the same files every run."""
import math, os, struct, sys, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_ui_parts import parts as PARTS

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
OUT = os.path.join(ROOT, "Templates", "pixelhop", "Assets", "Sprites")
THUMB = os.path.join(ROOT, "Templates", "thumbnails", "pixelhop.png")

def write_png(path, w, h, px):
    raw = b"".join(b"\x00" + bytes(c for p in px[y * w:(y + 1) * w] for c in p) for y in range(h))
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))

class Img:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.px = [(0, 0, 0, 0)] * (w * h)
    def set(self, x, y, c):
        x, y = int(x), int(y)
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[y * self.w + x] = c
    def get(self, x, y):
        return self.px[y * self.w + x]
    def ellipse(self, cx, cy, rx, ry, c):
        for y in range(int(cy - ry - 1), int(cy + ry + 2)):
            for x in range(int(cx - rx - 1), int(cx + rx + 2)):
                if ((x + 0.5 - cx) / rx) ** 2 + ((y + 0.5 - cy) / ry) ** 2 <= 1.0:
                    self.set(x, y, c)
    def paste(self, other, ox, oy):
        for y in range(other.h):
            for x in range(other.w):
                c = other.px[y * other.w + x]
                if c[3]:
                    self.set(ox + x, oy + y, c)

def hash2(x, y, seed=0):
    h = (x * 374761393 + y * 668265263 + seed * 2246822519) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return (h ^ (h >> 16)) & 0xFFFF

BODY, DARK, LIGHT, NECK, BEAK, EYE, FOOT = (122, 142, 176, 255), (78, 94, 128, 255), (196, 206, 222, 255), (88, 176, 150, 255), (244, 172, 60, 255), (24, 24, 36, 255), (232, 120, 132, 255)

def pigeon(bob=0, legs=(0, 0), wing_up=False):
    im = Img(16, 16)
    im.ellipse(7.5, 9 + bob, 5.2, 3.6, BODY)                 # body
    im.ellipse(7.5, 10.4 + bob, 3.6, 1.8, LIGHT)             # belly
    for x, y in ((1, 8), (2, 8), (1, 9), (2, 9), (3, 10), (1, 10)):
        im.set(x, y + bob, DARK)                             # tail
    im.ellipse(11.3, 5.2 + bob, 2.5, 2.4, BODY)              # head
    for x, y in ((9, 7), (10, 7), (9, 8)):
        im.set(x, y + bob, NECK)                             # the shiny neck
    im.set(13, 5 + bob, BEAK); im.set(14, 6 + bob, BEAK); im.set(13, 6 + bob, BEAK)
    im.set(12, 4 + bob, EYE)
    if wing_up:
        im.ellipse(6, 6.2 + bob, 2.2, 3.2, DARK)
    else:
        im.ellipse(6, 9 + bob, 3.2, 1.8, DARK)
    for k, base in enumerate((6, 9)):                        # legs: a pixel column each, apart or together when running
        dx, up = legs[k] if isinstance(legs[k], tuple) else (legs[k], 0)
        for y in range(13 + bob if not wing_up else 12, 15 - up):
            im.set(base + dx, y, FOOT)
    return im

def hero_sheet():
    frames = [pigeon(0), pigeon(1),                           # 0-1 idle
              pigeon(0, (-1, 1)), pigeon(1, (0, 0)), pigeon(0, (1, -1)), pigeon(1, (0, 0)),  # 2-5 run
              pigeon(-1, ((0, 1), (0, 1)), wing_up=True),     # 6 jump
              pigeon(0, ((0, 1), (0, 1)), wing_up=True)]      # 7 fall
    sheet = Img(16 * len(frames), 16)
    for i, f in enumerate(frames):
        sheet.paste(f, 16 * i, 0)
    return sheet

def tile(kind):
    im = Img(16, 16)
    for y in range(16):
        for x in range(16):
            n = hash2(x, y, 7 if kind == "grass" else 3) % 100
            if kind == "grass":
                if y < 4:
                    c = (92, 176, 76, 255) if n < 70 else (122, 204, 96, 255)
                    if y == 0: c = (140, 220, 110, 255)
                elif y == 4:
                    c = (60, 130, 60, 255) if n < 50 else (118, 84, 56, 255)
                else:
                    c = (118, 84, 56, 255) if n < 78 else (96, 66, 44, 255)
            else:
                c = (118, 84, 56, 255) if n < 72 else ((96, 66, 44, 255) if n < 92 else (146, 110, 76, 255))
            im.set(x, y, c)
    return im

def coin_sheet():
    sheet = Img(64, 16)
    for i, rx in enumerate((6.5, 4.5, 1.6, 4.5)):
        im = Img(16, 16)
        im.ellipse(7.5, 7.5, rx + 1, 7, (190, 120, 20, 255))
        im.ellipse(7.5, 7.5, rx, 6, (252, 208, 52, 255))
        if rx > 3:
            for y in range(4, 11):
                im.set(7, y, (255, 240, 150, 255))
        sheet.paste(im, 16 * i, 0)
    return sheet

def cloud():
    im = Img(32, 16)
    for cx, cy, r in ((9, 10, 5), (16, 8, 6), (23, 10, 5), (16, 11, 6)):
        im.ellipse(cx, cy, r, r * 0.8, (246, 250, 255, 255))
    for x in range(32):
        for y in range(16):
            c = im.get(x, y)
            if c[3] and y > 12:
                im.set(x, y, (214, 228, 244, 255))
    return im

def scaled(img, k):
    out = Img(img.w * k, img.h * k)
    for y in range(out.h):
        for x in range(out.w):
            out.px[y * out.w + x] = img.px[(y // k) * img.w + x // k]
    return out


# ---- the scene: a tile level (Ground), the hero, coins, clouds, the HUD ----
LEVEL = {  # (x0, x1, y): tiles of a run, grass on top (the row below is dirt for the ground)
    "ground": [(0, 13), (17, 29), (32, 47)],
    "float": [(21, 23, 3), (36, 38, 3), (40, 41, 5)],
    "block": [(43, 44, 1)],  # a two-high step: (x0, x1, y of its top tile)
}
COINS = [(3, 2.0), (6, 2.0), (9, 3.2), (15.5, 4.2), (22, 5.2), (25, 2.0), (28, 2.0), (30.5, 4.2), (37, 5.2), (41, 7.0)]

def level_tiles():
    tiles = {}
    for x0, x1 in LEVEL["ground"]:
        for x in range(x0, x1 + 1):
            tiles[(x, 0)] = "#"
            tiles[(x, -1)] = "="
    for x0, x1, y in LEVEL["float"]:
        for x in range(x0, x1 + 1):
            tiles[(x, y)] = "#"
    for x0, x1, y in LEVEL["block"]:
        for x in range(x0, x1 + 1):
            tiles[(x, y)] = "#"
            tiles[(x, y - 1)] = "="
    return tiles

def chunks_json(tiles):
    import json
    chunks = {}
    for (x, y), ch in tiles.items():
        cx, cy = x // 16, y // 16
        rows = chunks.setdefault((cx, cy), [["."] * 16 for _ in range(16)])
        rows[15 - (y - cy * 16)][x - cx * 16] = ch
    return [{"x": cx, "y": cy, "rows": ["".join(r) for r in rows]} for (cy, cx), rows in sorted(((k[1], k[0]), v) for k, v in chunks.items())]

def make_scene(path):
    import json
    def j(o):
        return json.dumps(o, ensure_ascii=False, separators=(",", ":"))
    lines = [j({"v": 1, "defaults": "1.0", "scene": "Level 1", "mode": "3d"})]
    lines.append(j({"id": "sun", "name": "Sun", "rot": [-40, -25, 0], "Light": {"type": "Directional", "intensity": 3}}))
    lines.append(j({"id": "sky", "name": "Sky", "Sky": {"zenith": [0.2, 0.52, 0.95, 1], "horizon": [0.2, 0.52, 0.95, 1], "ground": [0.2, 0.52, 0.95, 1], "sunSize": 0}}))  # an orthographic camera sees one sky colour: make it blue
    lines.append(j({"id": "world", "name": "World Settings", "WorldSettings": {}}))
    lines.append(j({"id": "camera", "name": "Main Camera", "pos": [10.7, 5, 10], "Camera": {"orthographic": True, "orthographicSize": 6}, "AudioListener": {}}))
    palette = [{"symbol": "#", "image": "Sprites/tiles_px.png", "columns": 2, "frame": 0}, {"symbol": "=", "image": "Sprites/tiles_px.png", "columns": 2, "frame": 1}]
    lines.append(j({"id": "ground", "name": "Ground", "Tilemap": {"palette": palette, "chunks": chunks_json(level_tiles()), "layer": 0, "order": 0}}))
    for i, (x, y, s) in enumerate(((2, 9.5, 2), (11, 10.5, 1.5), (22, 9, 2), (34, 10.2, 1.5), (45, 9.2, 2))):
        lines.append(j({"id": "cloud%d" % (i + 1), "name": "cloud%d" % (i + 1), "pos": [x, y, -1], "scale": [s, s, 1], "Sprite": {"image": "Sprites/cloud_px.png", "pixelsPerUnit": 16, "layer": -1}}))
    clips = [{"name": "Idle", "first": 0, "last": 1, "fps": 2}, {"name": "Run", "first": 2, "last": 5, "fps": 12},
             {"name": "Jump", "first": 6, "last": 6, "fps": 1}, {"name": "Fall", "first": 7, "last": 7, "fps": 1}]
    lines.append(j({"id": "hero", "name": "Hero", "pos": [1, 1, 0], "Sprite": {"image": "Sprites/hero_px.png", "pixelsPerUnit": 16, "columns": 8, "pivot": [0.5, 0], "order": 10},
                    "SpriteAnimator": {"clips": clips, "clip": "Idle"}, "LuaBehaviour": {"script": "Hero.lua"}}))
    for i, (x, y) in enumerate(COINS):
        lines.append(j({"id": "coin%d" % (i + 1), "name": "coin%d" % (i + 1), "pos": [x, y, 0], "Sprite": {"image": "Sprites/coin_px.png", "pixelsPerUnit": 16, "columns": 4, "order": 5},
                        "SpriteAnimator": {"clips": [{"name": "Spin", "first": 0, "last": 3, "fps": 8}], "clip": "Spin"}}))
    lines.append(j({"id": "hud", "name": "HUD", "UICanvas": {"matchHeight": 0.5, "backOpens": "PauseMenu"}, "UILook": {"style": "pixel"}}))
    lines.append(j({"id": "ui_safe", "name": "safeArea", "parent": "hud", "UIElement": {"kind": "Spacer", "anchor": "Stretch", "position": [0, 0], "size": [0, 0]}, "UIFit": {"safeArea": True}}))
    lines.append(j({"id": "ui_score", "name": "score", "parent": "ui_safe", "UIElement": {"kind": "Panel", "anchor": "TopLeft", "position": [40, 32], "size": [300, 84], "text": "점수 0", "fontSize": 46}, "UIMotion": {"bump": 0.2, "appear": "FromTop", "duration": 0.3}}))
    lines.append(j({"id": "ui_best", "name": "best", "parent": "ui_safe", "UIElement": {"kind": "Panel", "anchor": "TopRight", "position": [-40, 32], "size": [300, 84], "text": "최고 0", "fontSize": 46}, "UIMotion": {"bump": 0.2, "appear": "FromTop", "duration": 0.3}}))
    lines.append(j({"id": "ui_left", "name": "btnLeft", "parent": "ui_safe", "UIElement": {"kind": "Button", "anchor": "BottomLeft", "position": [40, -40], "size": [150, 110], "text": "◀", "fontSize": 56}}))
    lines.append(j({"id": "ui_right", "name": "btnRight", "parent": "ui_safe", "UIElement": {"kind": "Button", "anchor": "BottomLeft", "position": [210, -40], "size": [150, 110], "text": "▶", "fontSize": 56}}))
    lines.append(j({"id": "ui_jump", "name": "btnJump", "parent": "ui_safe", "UIElement": {"kind": "Button", "anchor": "BottomRight", "position": [-40, -40], "size": [220, 110], "text": "점프", "fontSize": 48}}))
    lines.append(j({"id": "ui_pause", "name": "btnPause", "parent": "ui_safe", "UIElement": {"kind": "Button", "anchor": "Top", "position": [0, 32], "size": [110, 84], "text": "II", "fontSize": 44, "onClick": "show:PauseMenu"}}))
    # the pause and settings screens are the finished parts (tools/gen_ui_parts.py) in the pixel style
    for part in ("PauseMenu", "SettingsScreen"):
        for item in PARTS[part]:
            o = json.loads(json.dumps(item))
            o["id"] = part + "_" + o["id"]
            if o["parent"]:
                o["parent"] = part + "_" + o["parent"]
            else:
                o["UILook"] = {"style": "pixel"}
                del o["parent"]
            if o["name"] == "pauseQuit":
                o["UIElement"].update(text="끝내기", onClick="quit")
            lines.append(j(o))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")

def main():
    hero, tiles, coins = hero_sheet(), Img(32, 16), coin_sheet()
    tiles.paste(tile("grass"), 0, 0); tiles.paste(tile("dirt"), 16, 0)
    write_png(os.path.join(OUT, "hero_px.png"), hero.w, hero.h, hero.px)
    write_png(os.path.join(OUT, "tiles_px.png"), tiles.w, tiles.h, tiles.px)
    write_png(os.path.join(OUT, "coin_px.png"), coins.w, coins.h, coins.px)
    cl = cloud()
    write_png(os.path.join(OUT, "cloud_px.png"), cl.w, cl.h, cl.px)
    # the template's picture: sky, a few tiles, a pigeon and coins (384 x 216 = 24 x 13.5 tiles of 16 px)
    th = Img(384, 216)
    for y in range(216):
        t = y / 215
        for x in range(384):
            th.px[y * 384 + x] = (int(118 + 70 * t), int(190 + 40 * t), 252, 255)
    th.paste(scaled(cl, 3), 40, 28); th.paste(scaled(cl, 2), 250, 50); th.paste(scaled(cl, 3), 300, 18)
    ground_y = 216 - 2 * 48
    for i in range(8):
        for row in range(2):
            th.paste(scaled(tile("grass" if row == 0 else "dirt"), 3), i * 48, ground_y + row * 48)
    th.paste(scaled(tile("grass"), 3), 5 * 48, ground_y - 48)
    th.paste(scaled(tile("grass"), 3), 6 * 48, ground_y - 48)
    th.paste(scaled(pigeon(0, (-1, 1)), 6), 60, ground_y - 90)
    for k, x in enumerate((190, 240, 290)):
        c = Img(16, 16)
        c.paste(coins, -16 * (k % 4), 0)
        th.paste(scaled(c, 3), x, ground_y - 100 - (k % 2) * 22)
    write_png(THUMB, th.w, th.h, th.px)
    make_scene(os.path.join(ROOT, "Templates", "pixelhop", "Scenes", "Main.scene"))
    print("wrote", OUT, THUMB)

if __name__ == "__main__":
    main()

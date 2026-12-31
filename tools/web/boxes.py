"""Do two pictures show the same shapes? The morph check draws two light quads on a flat sky: this finds the box of each quad (the pixels that
differ from the corner colour, left and right half of the picture) in both pictures, scaled to a 1280-wide picture, and compares the boxes.
Usage: python tools/web/boxes.py a.png b.png [--tolerance 6] [--parts 2]   (the picture is cut into that many vertical strips, one quad or character each)   (pixels at 1280 wide)"""
import sys
from PIL import Image
import numpy as np

PARTS = int(sys.argv[sys.argv.index("--parts") + 1]) if "--parts" in sys.argv else 2

def boxes(path):
    im = Image.open(path).convert("RGB")
    scale = 1280.0 / im.width
    im = im.resize((1280, int(round(im.height * scale))), Image.LANCZOS)
    a = np.asarray(im, dtype=np.float32)
    bg = a[2, 2]
    mask = np.abs(a - bg).sum(axis=2) > 18
    out = []
    for lo, hi in [(1280 * i // PARTS, 1280 * (i + 1) // PARTS) for i in range(PARTS)]:
        ys, xs = np.nonzero(mask[:, lo:hi])
        out.append((int(xs.min()) + lo, int(ys.min()), int(xs.max()) + lo, int(ys.max())) if len(xs) else None)
    return out

a, b = sys.argv[1], sys.argv[2]

tol = float(sys.argv[sys.argv.index("--tolerance") + 1]) if "--tolerance" in sys.argv else 6.0
ba, bb = boxes(a), boxes(b)
print("boxes A", ba, "B", bb)
ok = all(x is not None and y is not None and max(abs(p - q) for p, q in zip(x, y)) <= tol for x, y in zip(ba, bb))
print("same shapes" if ok else f"FAIL: the quads differ by more than {tol} px")
sys.exit(0 if ok else 1)

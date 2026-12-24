"""Mean difference of two screenshots (desktop vs browser), both scaled to one size: python tools/web/compare.py a.png b.png [--max 5]
Prints the mean absolute RGB difference in percent of full scale and the mean colour of a floor patch (lower middle of the picture)."""
import sys
from PIL import Image
import numpy as np

def load(p, size):
    return np.asarray(Image.open(p).convert('RGB').resize(size, Image.LANCZOS), dtype=np.float32) / 255.0

a, b = sys.argv[1], sys.argv[2]
limit = float(sys.argv[sys.argv.index('--max') + 1]) if '--max' in sys.argv else None
size = (640, 360)
ia, ib = load(a, size), load(b, size)
diff = float(np.abs(ia - ib).mean() * 100)
floor = (slice(280, 340), slice(280, 360))
print(f'mean difference {diff:.2f} %')
print('floor patch A', np.round(ia[floor].reshape(-1, 3).mean(0) * 255).astype(int), 'B', np.round(ib[floor].reshape(-1, 3).mean(0) * 255).astype(int))
if limit is not None and diff > limit:
    print(f'FAIL: above {limit} %'); sys.exit(1)

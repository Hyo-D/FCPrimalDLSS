"""python generated.py <shown.bin> <px per frame> [times]: pictures in the order they were shown. Real ones lie one step
apart, the generated ones between them must divide it evenly (times = 2: halves). The step in x must be a multiple of 2 * times."""
import sys, numpy as np
g = np.fromfile(sys.argv[1], np.uint8).reshape(-1, 320, 480, 4)[..., :3].astype(np.float32) / 255; sx = int(sys.argv[2]); sy = sx // 2
n = int(sys.argv[3]) if len(sys.argv) > 3 else 2
def moved(a, b, x, y):  # error if b is a moved by x, y
    return np.sqrt(((a[40 + y:280 + y, 40 + x:440 + x] - b[40:280, 40:440]) ** 2).mean())
hy, hx = np.mgrid[-2:sy + 3, -2:sx + 3]; rows = []
for a, b in zip(g, g[1:]):
    e = np.array([moved(a[::1], b, x, y) for x, y in zip(hx.ravel(), hy.ravel()) if abs(x - 2 * y) < 4]); at = [(x, y) for x, y in zip(hx.ravel(), hy.ravel()) if abs(x - 2 * y) < 4]
    i = e.argmin(); rows.append((*at[i], e[i]))
print("steps between shown pictures (x,y):", *[f"{x},{y}" for x, y, _ in rows[:14]])
even = sum((x, y) == (sx // n, sy // n) for x, y, _ in rows)
print(f"{n}x: {even} of {len(rows)} steps are exactly 1/{n} of a frame; error there: median {np.median([e for *_, e in rows]):.4f}, worst {max(e for *_, e in rows):.4f}")
whole = [moved(a, c, sx, sy) for a, c in zip(g, g[n:])]
print(f"every {n}th picture, moved by a whole frame:", *[f"{np.median(whole[i::n]):.4f}" for i in range(n)], f"; no movement at all would be {np.median([moved(a, b, 0, 0) for a, b in zip(g, g[1:])]):.4f}")

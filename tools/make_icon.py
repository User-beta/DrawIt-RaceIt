"""Draws the DrawIt-RaceIt icon (res/app.ico) from code: a rounded tile with a hand-drawn
circuit loop, a start line and a car dot. Uses only the Python standard library.

    py -3 tools/make_icon.py
"""
import math
import os
import struct
import zlib

SIZE = 256
BG_TOP = (0x0B, 0x10, 0x20)
BG_BOTTOM = (0x1A, 0x25, 0x40)
ROAD = (0x26, 0x31, 0x4E)
LINE = (0xB6, 0xF2, 0x3A)
CAR = (0xFF, 0x5D, 0x73)
WHITE = (0xEE, 0xF2, 0xFA)


def curve_points(n=160):
    pts = []
    for i in range(n):
        a = i / n * 2 * math.pi
        r = 1.0 + 0.16 * math.sin(2 * a + 0.9) + 0.09 * math.sin(3 * a + 2.2) + 0.05 * math.sin(5 * a + 0.4)
        pts.append((math.cos(a) * r * 1.12, math.sin(a) * r * 0.9))
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    cx, cy = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2
    s = 1.0 / max(max(xs) - min(xs), max(ys) - min(ys))
    # Map into the tile with a margin.
    return [(128 + (x - cx) * s * 172, 132 + (y - cy) * s * 172) for x, y in pts]


def seg_dist(px, py, ax, ay, bx, by):
    dx, dy = bx - ax, by - ay
    l2 = dx * dx + dy * dy
    t = 0.0 if l2 == 0 else max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / l2))
    qx, qy = ax + dx * t, ay + dy * t
    return math.hypot(px - qx, py - qy)


def round_rect_sd(px, py, x0, y0, x1, y1, r):
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    hx, hy = (x1 - x0) / 2, (y1 - y0) / 2
    qx, qy = abs(px - cx) - hx + r, abs(py - cy) - hy + r
    return math.hypot(max(qx, 0), max(qy, 0)) + min(max(qx, qy), 0) - r


def blend(dst, src, a):
    return tuple(d + (s - d) * a for d, s in zip(dst, src))


def render():
    pts = curve_points()
    segs = [(pts[i], pts[(i + 1) % len(pts)]) for i in range(len(pts))]
    start = pts[0]
    car = pts[len(pts) * 3 // 8]
    img = []
    for y in range(SIZE):
        row = []
        for x in range(SIZE):
            px, py = x + 0.5, y + 0.5
            tile = round_rect_sd(px, py, 8, 8, 248, 248, 52)
            a_tile = max(0.0, min(1.0, 0.5 - tile))
            if a_tile <= 0:
                row.append((0, 0, 0, 0))
                continue
            col = blend(BG_TOP, BG_BOTTOM, y / SIZE)
            d = min(seg_dist(px, py, a[0], a[1], b[0], b[1]) for a, b in segs)
            col = blend(col, ROAD, max(0.0, min(1.0, 0.5 - (d - 17))))
            col = blend(col, LINE, max(0.0, min(1.0, 0.5 - (d - 5.5))))
            # Start line: chequered across the road at the first point.
            dsx, dsy = px - start[0], py - start[1]
            if abs(dsy) < 17 and abs(dsx) < 5:
                cell = (int((dsy + 17) // 5.7) + int((dsx + 5) // 5)) % 2
                col = WHITE if cell == 0 else BG_TOP
            dc = math.hypot(px - car[0], py - car[1])
            col = blend(col, (255, 255, 255), max(0.0, min(1.0, 0.5 - (dc - 15))))
            col = blend(col, CAR, max(0.0, min(1.0, 0.5 - (dc - 12))))
            row.append((col[0], col[1], col[2], a_tile * 255))
        img.append(row)
    return img


def downsample(img, size):
    """Area-average resample (alpha-weighted) to any smaller size."""
    f = SIZE / size
    out = []
    for y in range(size):
        y0, y1 = y * f, (y + 1) * f
        row = []
        for x in range(size):
            x0, x1 = x * f, (x + 1) * f
            acc = [0.0, 0.0, 0.0, 0.0]
            wtot = 0.0
            for yy in range(int(y0), int(math.ceil(y1))):
                wy = min(y1, yy + 1) - max(y0, yy)
                for xx in range(int(x0), int(math.ceil(x1))):
                    w = wy * (min(x1, xx + 1) - max(x0, xx))
                    r, g, b, a = img[yy][xx]
                    pa = a / 255.0 * w
                    acc[0] += r * pa
                    acc[1] += g * pa
                    acc[2] += b * pa
                    acc[3] += a * w
                    wtot += w
            alpha = acc[3] / wtot
            asum = alpha / 255.0 * wtot
            row.append((acc[0] / asum, acc[1] / asum, acc[2] / asum, alpha) if asum > 0 else (0, 0, 0, 0))
        out.append(row)
    return out


def png_bytes(img):
    h, w = len(img), len(img[0])
    raw = bytearray()
    for row in img:
        raw.append(0)
        for r, g, b, a in row:
            raw += bytes((int(round(min(255, max(0, r)))), int(round(min(255, max(0, g)))),
                          int(round(min(255, max(0, b)))), int(round(min(255, max(0, a))))))

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    img = render()
    sizes = [256, 128, 64, 48, 32, 24, 16]
    images = [(s, png_bytes(img if s == SIZE else downsample(img, s))) for s in sizes]
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries = b""
    data = b""
    for s, png in images:
        entries += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(png), offset + len(data))
        data += png
    path = os.path.join(root, "res", "app.ico")
    with open(path, "wb") as f:
        f.write(header + entries + data)
    with open(os.path.join(root, "res", "icon-256.png"), "wb") as f:
        f.write(images[0][1])
    print("wrote", path)


if __name__ == "__main__":
    main()

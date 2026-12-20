"""Turns the cached real-world detail (see fetch_detail.py) into data/tracks/world/detail/<id>.json:
elevation (a height grid and the height of every track point), the circuit's own features (pit
lanes and pit buildings, kerbs, run-off areas, barriers, tagged widths, start line and timing
points, bridges and tunnels over or under the track) and the surroundings (buildings with
heights, grandstands, car parks, roads and paths, railways, water, woods and trees, land use).
Everything is in the same local metre frame as the track file. The format is described in
docs/CIRCUIT-DETAIL-FORMAT.md. A preview per circuit is drawn to out/circuits/detail/<id>.png.

    py -3 -I tools/circuits/build_detail.py [id ...]

Map data (c) OpenStreetMap contributors, available under the Open Database Licence (ODbL).
Elevation: Copernicus DEM (c) DLR e.V. 2010-2014 and (c) Airbus Defence and Space GmbH 2014-2018
provided under COPERNICUS by the European Union and ESA; all rights reserved.
"""
import base64
import json
import math
import os
import re
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build_tracks as bt  # noqa: E402  (our own geometry helpers and PNG writer)

ROOT = os.path.dirname(os.path.dirname(HERE))
CACHE = os.path.join(HERE, "cache", "detail")
TRACKS = os.path.join(ROOT, "data", "tracks", "world")
OUT_DIR = os.path.join(ROOT, "data", "tracks", "world", "detail")
PREVIEW = os.path.join(ROOT, "out", "circuits", "detail")

MARGIN = 1500.0          # surroundings kept around the track (metres)
SIDE_SAMPLES = (-18.0, -9.0, 0.0, 9.0, 18.0)   # across the track, for the lowest surface height
OPEN_ALONG = 41          # samples (5 m apart) of the opening along the track
MAX_GRADE = 0.18         # steepest grade kept along the track (Nordschleife: 17%)
GRID_STEP = 30.0         # height grid spacing (metres)
EPS_LINE = 0.8           # Douglas-Peucker tolerance for roads, rivers, outlines (metres)
EPS_BUILDING = 0.5       # ... for buildings, kerbs and barriers
BUDGET = 350 * 1024      # aim per file; minor far-away features are dropped above it
BUDGET_BIG = 520 * 1024  # for the very long circuits (Nordschleife, Le Mans)

OSM_CREDIT = "Map data © OpenStreetMap contributors, ODbL"
# The Copernicus DEM licence asks for "produced using Copernicus WorldDEM-30 (or -90) ..." when the
# data have been adapted or modified, as here (resampled, filtered, made relative).
DEM_CREDIT = {
    "Copernicus DEM GLO-30": "Elevation produced using Copernicus WorldDEM-30 © DLR e.V. 2010-2014 and © Airbus "
                             "Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and "
                             "ESA; all rights reserved",
    "Copernicus DEM GLO-90": "Elevation produced using Copernicus WorldDEM-90 © DLR e.V. 2010-2014 and © Airbus "
                             "Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and "
                             "ESA; all rights reserved",
}

GRANDSTAND_NAME = re.compile(r"grandstand|tribune|tribüne|tribuna|tribün|bleacher|stand\b|grada|arquibancada", re.I)
START_NODE = re.compile(r"start|finish|ziel|arriv|meta\b|traguardo", re.I)
SECTOR_NODE = re.compile(r"sector|sektor|secteur|settore|timing|split", re.I)


# ---------------------------------------------------------------------------------------------
# Small geometry helpers

def unproject(x, y, lat0, lon0):
    return (lat0 + math.degrees(y / bt.R_EARTH),
            lon0 + math.degrees(x / (bt.R_EARTH * math.cos(math.radians(lat0)))))


def area_abs(pts):
    return abs(bt.signed_area(pts)) if len(pts) >= 3 else 0.0


def centroid(pts):
    sx = sum(p[0] for p in pts)
    sy = sum(p[1] for p in pts)
    return (sx / len(pts), sy / len(pts))


def point_in_ring(p, ring):
    x, y = p
    inside = False
    n = len(ring)
    j = n - 1
    for i in range(n):
        xi, yi = ring[i]
        xj, yj = ring[j]
        if (yi > y) != (yj > y) and x < (xj - xi) * (y - yi) / (yj - yi) + xi:
            inside = not inside
        j = i
    return inside


def clip_polygon(pts, rect):
    """Sutherland-Hodgman clip of a ring to an axis-aligned rectangle."""
    x0, y0, x1, y1 = rect
    for edge in range(4):
        if not pts:
            return []
        out = []
        for i in range(len(pts)):
            a, b = pts[i - 1], pts[i]
            ia, ib = _inside(a, edge, rect), _inside(b, edge, rect)
            if ib:
                if not ia:
                    out.append(_cut(a, b, edge, rect))
                out.append(b)
            elif ia:
                out.append(_cut(a, b, edge, rect))
        pts = out
    return pts


def _inside(p, edge, rect):
    x0, y0, x1, y1 = rect
    return (p[0] >= x0, p[0] <= x1, p[1] >= y0, p[1] <= y1)[edge]


def _cut(a, b, edge, rect):
    x0, y0, x1, y1 = rect
    if edge < 2:
        x = (x0, x1)[edge]
        t = (x - a[0]) / (b[0] - a[0])
        return (x, a[1] + (b[1] - a[1]) * t)
    y = (y0, y1)[edge - 2]
    t = (y - a[1]) / (b[1] - a[1])
    return (a[0] + (b[0] - a[0]) * t, y)


def clip_line(pts, rect):
    """Pieces of a polyline inside the rectangle (Liang-Barsky per segment)."""
    x0, y0, x1, y1 = rect
    pieces, cur = [], []
    for i in range(len(pts) - 1):
        a, b = pts[i], pts[i + 1]
        dx, dy = b[0] - a[0], b[1] - a[1]
        t0, t1 = 0.0, 1.0
        ok = True
        for p, q in ((-dx, a[0] - x0), (dx, x1 - a[0]), (-dy, a[1] - y0), (dy, y1 - a[1])):
            if p == 0:
                if q < 0:
                    ok = False
                    break
            else:
                r = q / p
                if p < 0:
                    t0 = max(t0, r)
                else:
                    t1 = min(t1, r)
        if not ok or t0 > t1:
            if cur:
                pieces.append(cur)
                cur = []
            continue
        pa = (a[0] + dx * t0, a[1] + dy * t0)
        pb = (a[0] + dx * t1, a[1] + dy * t1)
        if not cur:
            cur = [pa]
        cur.append(pb)
        if t1 < 1.0:
            pieces.append(cur)
            cur = []
    if cur:
        pieces.append(cur)
    return [p for p in pieces if len(p) >= 2]


def simplify_ring(ring, eps):
    if len(ring) < 4:
        return ring
    r = bt.rdp(list(ring) + [ring[0]], eps)[:-1]
    return r if len(r) >= 3 else []


def seg_intersect(a, b, c, d):
    """Parameters (t along ab, u along cd) of the intersection of two segments, or None."""
    rx, ry = b[0] - a[0], b[1] - a[1]
    sx, sy = d[0] - c[0], d[1] - c[1]
    den = rx * sy - ry * sx
    if abs(den) < 1e-12:
        return None
    qx, qy = c[0] - a[0], c[1] - a[1]
    t = (qx * sy - qy * sx) / den
    u = (qx * ry - qy * rx) / den
    if 0 <= t <= 1 and 0 <= u <= 1:
        return t, u
    return None


class SegIndex:
    """Bucket grid over the segments of a polyline, for distances and crossings near it."""

    def __init__(self, pts, closed, cell=50.0):
        self.cell = cell
        self.segs = []
        self.grid = {}
        src = list(pts) + ([pts[0]] if closed else [])
        s = 0.0
        for i in range(len(src) - 1):
            a, b = src[i], src[i + 1]
            l = bt.dist(a, b)
            sid = len(self.segs)
            self.segs.append((a, b, s, l))
            s += l
            for cx in range(int(math.floor(min(a[0], b[0]) / cell)), int(math.floor(max(a[0], b[0]) / cell)) + 1):
                for cy in range(int(math.floor(min(a[1], b[1]) / cell)), int(math.floor(max(a[1], b[1]) / cell)) + 1):
                    self.grid.setdefault((cx, cy), []).append(sid)
        self.length = s

    def nearest(self, p, limit):
        """(distance, arc length s, signed side) of the nearest point within limit, else (inf, None, 0)."""
        r = int(math.ceil(limit / self.cell))
        cx, cy = int(math.floor(p[0] / self.cell)), int(math.floor(p[1] / self.cell))
        best = (math.inf, None, 0)
        seen = set()
        for gx in range(cx - r, cx + r + 1):
            for gy in range(cy - r, cy + r + 1):
                for sid in self.grid.get((gx, gy), ()):
                    if sid in seen:
                        continue
                    seen.add(sid)
                    a, b, s0, l = self.segs[sid]
                    dx, dy = b[0] - a[0], b[1] - a[1]
                    t = 0.0 if l == 0 else max(0.0, min(1.0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / (l * l)))
                    qx, qy = a[0] + dx * t, a[1] + dy * t
                    d = math.hypot(p[0] - qx, p[1] - qy)
                    if d < best[0]:
                        side = dx * (p[1] - a[1]) - dy * (p[0] - a[0])
                        best = (d, s0 + l * t, 1 if side > 0 else -1)
        if best[0] > limit:
            return (math.inf, None, 0)
        return best

    def crossings(self, a, b):
        out = []
        cell = self.cell
        seen = set()
        for gx in range(int(math.floor(min(a[0], b[0]) / cell)), int(math.floor(max(a[0], b[0]) / cell)) + 1):
            for gy in range(int(math.floor(min(a[1], b[1]) / cell)), int(math.floor(max(a[1], b[1]) / cell)) + 1):
                for sid in self.grid.get((gx, gy), ()):
                    if sid in seen:
                        continue
                    seen.add(sid)
                    c, d, s0, l = self.segs[sid]
                    hit = seg_intersect(a, b, c, d)
                    if hit:
                        t, u = hit
                        out.append((s0 + l * u, (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)))
        return out


class DistField:
    """Approximate distance to the track over the area (two-pass chamfer transform, 25 m cells)."""

    def __init__(self, track_pts, rect, cell=25.0):
        self.rect, self.cell = rect, cell
        self.w = int((rect[2] - rect[0]) / cell) + 2
        self.h = int((rect[3] - rect[1]) / cell) + 2
        big = 1e9
        d = [big] * (self.w * self.h)
        for p in bt.resample(track_pts, cell * 0.5):
            i, j = self._ij(p)
            if 0 <= i < self.w and 0 <= j < self.h:
                d[j * self.w + i] = 0.0
        a, b = cell, cell * math.sqrt(2)
        w, h = self.w, self.h
        for j in range(h):
            for i in range(w):
                k = j * w + i
                v = d[k]
                if i > 0 and d[k - 1] + a < v:
                    v = d[k - 1] + a
                if j > 0:
                    if d[k - w] + a < v:
                        v = d[k - w] + a
                    if i > 0 and d[k - w - 1] + b < v:
                        v = d[k - w - 1] + b
                    if i < w - 1 and d[k - w + 1] + b < v:
                        v = d[k - w + 1] + b
                d[k] = v
        for j in range(h - 1, -1, -1):
            for i in range(w - 1, -1, -1):
                k = j * w + i
                v = d[k]
                if i < w - 1 and d[k + 1] + a < v:
                    v = d[k + 1] + a
                if j < h - 1:
                    if d[k + w] + a < v:
                        v = d[k + w] + a
                    if i < w - 1 and d[k + w + 1] + b < v:
                        v = d[k + w + 1] + b
                    if i > 0 and d[k + w - 1] + b < v:
                        v = d[k + w - 1] + b
                d[k] = v
        self.d = d

    def _ij(self, p):
        return int((p[0] - self.rect[0]) / self.cell), int((p[1] - self.rect[1]) / self.cell)

    def at(self, p):
        i, j = self._ij(p)
        i = min(max(i, 0), self.w - 1)
        j = min(max(j, 0), self.h - 1)
        return self.d[j * self.w + i]

    def of(self, pts):
        return min(self.at(p) for p in pts) if pts else math.inf


# ---------------------------------------------------------------------------------------------
# Elevation

class Dem:
    def __init__(self, path):
        with open(path, encoding="utf-8") as f:
            g = json.load(f)
        self.g = g
        self.rows, self.cols = g["rows"], g["cols"]
        raw = zlib.decompress(base64.b64decode(g["data"]))
        self.v = list(struct.unpack("<%df" % (self.rows * self.cols), raw))
        self.source = g["source"]
        if g["dlat"] < 0.0005:
            # The DEM is a surface model (it includes buildings and tree tops). A grey-scale opening
            # (3x3 minimum, then 3x3 maximum) removes objects narrower than about 90 m, such as
            # buildings, tree rows and grandstands, and keeps the shape of the land.
            self.v = self._filter(self._filter(self.v, min), max)

    def _filter(self, v, fn):
        r, c = self.rows, self.cols
        out = list(v)
        for y in range(r):
            for x in range(c):
                best = v[y * c + x]
                for yy in (y - 1, y, y + 1):
                    if 0 <= yy < r:
                        row = yy * c
                        for xx in (x - 1, x, x + 1):
                            if 0 <= xx < c:
                                best = fn(best, v[row + xx])
                out[y * c + x] = best
        return out

    def sample(self, lat, lon):
        g = self.g
        fr = (g["lat_first"] - lat) / g["dlat"]
        fc = (lon - g["lon_first"]) / g["dlon"]
        r0 = min(max(int(math.floor(fr)), 0), self.rows - 2)
        c0 = min(max(int(math.floor(fc)), 0), self.cols - 2)
        tr = min(max(fr - r0, 0.0), 1.0)
        tc = min(max(fc - c0, 0.0), 1.0)
        v = self.v
        k = r0 * self.cols + c0
        top = v[k] * (1 - tc) + v[k + 1] * tc
        bot = v[k + self.cols] * (1 - tc) + v[k + self.cols + 1] * tc
        return top * (1 - tr) + bot * tr


def track_profile(track_pts, dem, lat0, lon0, covered=None):
    """Smoothed height along the track. Every 5 m two values are taken: the height at the centre
    line, and a "cleaned" height: the lowest of five samples across the track up to 18 m from the
    centre (half a DEM pixel or more of open ground beside the road is enough to keep tree tops
    out), followed by an opening along the track (running minimum, then running maximum, over
    200 m), which removes bumps shorter than 200 m such as trees over the road and bridges, but
    keeps slopes and longer hills. The cleaned height is used where something stands on or over
    the track (covered[i] true: trees, buildings, grandstands, bridges over it, tunnels), the
    centre height on open ground (the cleaning would also cut sharp crests such as the climb to
    turn 1 in Austin), blended over about 100 m. Then a 55 m running median and a 35 m running
    mean. Without covered, the cleaned height is used everywhere."""
    dense = bt.resample(track_pts, 5.0)
    n = len(dense)
    raw = []
    centre = []
    for i in range(n):
        a, b = dense[i - 1], dense[(i + 1) % n]
        l = bt.dist(a, b) or 1.0
        nx, ny = -(b[1] - a[1]) / l, (b[0] - a[0]) / l
        hs = []
        for off in SIDE_SAMPLES:
            x, y = dense[i][0] + nx * off, dense[i][1] + ny * off
            hs.append(dem.sample(*unproject(x, y, lat0, lon0)))
        raw.append(min(hs))
        centre.append(hs[len(hs) // 2])
    k = OPEN_ALONG // 2
    lo = [min(raw[(i + j) % n] for j in range(-k, k + 1)) for i in range(n)]
    raw = [max(lo[(i + j) % n] for j in range(-k, k + 1)) for i in range(n)]
    if covered is not None and len(covered) == n:
        # Weight of the cleaned height: cover spread 50 m both ways, then softened over 100 m.
        m = 10
        spread = [1.0 if any(covered[(i + j) % n] for j in range(-m, m + 1)) else 0.0 for i in range(n)]
        w = [sum(spread[(i + j) % n] for j in range(-m, m + 1)) / (2 * m + 1) for i in range(n)]
        raw = [centre[i] + (raw[i] - centre[i]) * w[i] for i in range(n)]
    med = []
    for i in range(n):
        win = sorted(raw[(i + k) % n] for k in range(-5, 6))
        med.append(win[5])
    smooth = [sum(med[(i + k) % n] for k in range(-3, 4)) / 7.0 for i in range(n)]
    smooth = limit_grade(smooth, dense, MAX_GRADE)
    s = [0.0]
    for i in range(1, n):
        s.append(s[-1] + bt.dist(dense[i - 1], dense[i]))
    return dense, s, smooth


def limit_grade(h, pts, g):
    """Spread steps steeper than grade g over more track (closed loop): each too-steep step moves
    its two ends towards each other, repeated until none is left. Real circuits stay below about
    17% (the Nordschleife's steepest climb); a steeper step is a left-over of forest canopy or roofs
    where the cleaned and the centre heights meet, such as 24% over 28 m in the Nordschleife."""
    n = len(h)
    h = list(h)
    ls = [bt.dist(pts[i], pts[(i + 1) % n]) for i in range(n)]
    for _ in range(500):
        moved = False
        for i in range(n):
            j = (i + 1) % n
            e = h[j] - h[i]
            lim = g * ls[i]
            if abs(e) > lim + 1e-6:
                c = (abs(e) - lim) * (0.5 if e > 0 else -0.5)
                h[i] += c
                h[j] -= c
                moved = True
        if not moved:
            break
    return h


def heights_at(points, dense, s_dense, h_dense):
    """Heights of the track file's points (they lie on the dense loop, in order)."""
    idx = SegIndex(dense, True, cell=40.0)
    total = idx.length
    out = []
    n = len(dense)
    for p in points:
        _, s, _ = idx.nearest(p, 60.0)
        if s is None:
            s = 0.0
        f = s / 5.0
        i = int(f) % n
        t = f - int(f)
        out.append(h_dense[i] * (1 - t) + h_dense[(i + 1) % n] * t)
    return out, total


def encode_grid(vals, cols):
    """Integer decimetres, each row delta-encoded (first value of a row absolute)."""
    out = []
    for r in range(len(vals) // cols):
        prev = 0
        for c in range(cols):
            v = int(round(vals[r * cols + c] * 10))
            out.append(v - prev if c else v)
            prev = v
    return out


def encode_pts(pts):
    """Integer decimetres: first point absolute, the others as differences to the previous one."""
    out = []
    px = py = 0
    for i, (x, y) in enumerate(pts):
        ix, iy = int(round(x * 10)), int(round(y * 10))
        if i == 0:
            out += [ix, iy]
        else:
            out += [ix - px, iy - py]
        px, py = ix, iy
    return out


def decode_pts(arr):
    pts = []
    x = y = 0
    for i in range(0, len(arr), 2):
        if i == 0:
            x, y = arr[0], arr[1]
        else:
            x += arr[i]
            y += arr[i + 1]
        pts.append((x / 10.0, y / 10.0))
    return pts


# ---------------------------------------------------------------------------------------------
# OSM elements -> local geometry

def to_xy(geom, lat0, lon0):
    return [bt.project(g["lat"], g["lon"], lat0, lon0) if g else None for g in geom]


def runs_of(xy):
    """Splits at missing nodes (clipped geometry)."""
    runs, cur = [], []
    for p in xy:
        if p is None:
            if len(cur) >= 2:
                runs.append(cur)
            cur = []
        else:
            cur.append(p)
    if len(cur) >= 2:
        runs.append(cur)
    return runs


def join_rings(parts):
    """Joins open polylines that share end points into rings. Returns (rings, open leftovers)."""
    key = lambda p: (round(p[0], 2), round(p[1], 2))
    parts = [list(p) for p in parts if len(p) >= 2]
    rings, leftovers = [], []
    while parts:
        cur = parts.pop()
        changed = True
        while key(cur[0]) != key(cur[-1]) and changed:
            changed = False
            for i, p in enumerate(parts):
                if key(p[0]) == key(cur[-1]):
                    cur += p[1:]
                elif key(p[-1]) == key(cur[-1]):
                    cur += list(reversed(p))[1:]
                elif key(p[-1]) == key(cur[0]):
                    cur = p[:-1] + cur
                elif key(p[0]) == key(cur[0]):
                    cur = list(reversed(p))[:-1] + cur
                else:
                    continue
                parts.pop(i)
                changed = True
                break
        if key(cur[0]) == key(cur[-1]) and len(cur) >= 4:
            rings.append(cur[:-1])
        else:
            leftovers.append(cur)
    return rings, leftovers


def perimeter_pos(p, rect):
    """Position of a point on the rectangle's edge, anticlockwise from the south-west corner."""
    x0, y0, x1, y1 = rect
    w, h = x1 - x0, y1 - y0
    x, y = p
    e = 0.05
    if abs(y - y0) < e:
        return x - x0
    if abs(x - x1) < e:
        return w + (y - y0)
    if abs(y - y1) < e:
        return w + h + (x1 - x)
    return 2 * w + h + (y1 - y)


def close_clipped(pieces, rect, corner_inside, right_inside=False):
    """Builds polygons from ring pieces that cross a rectangle, given whether its corners are
    inside the polygon, or (right_inside) knowing that the inside is on the right of every piece
    (the sea beside a coastline). pieces: polylines whose both ends lie on the rectangle edge."""
    x0, y0, x1, y1 = rect
    w, h = x1 - x0, y1 - y0
    per = 2 * (w + h)
    corners = [(0.0, (x0, y0)), (w, (x1, y0)), (w + h, (x1, y1)), (2 * w + h, (x0, y1))]
    ends = []  # (perimeter position, piece index, 0=start/1=end)
    for i, p in enumerate(pieces):
        ends.append((perimeter_pos(p[0], rect), i, 0))
        ends.append((perimeter_pos(p[-1], rect), i, 1))
    if not ends:
        return [[c[1] for c in corners]] if corner_inside and corner_inside[0] else []
    ends.sort()
    m = len(ends)
    pos_of = {(e[1], e[2]): k for k, e in enumerate(ends)}

    # Inside-ness of the boundary arc that starts at each end point (going anticlockwise).
    def arc_has_corner(k):
        a, b = ends[k][0], ends[(k + 1) % m][0]
        for ci, (cp, _) in enumerate(corners):
            if (a <= cp < b) if a < b else (cp >= a or cp < b):
                return ci
        return None

    inside = [None] * m
    if right_inside:
        # Where a piece leaves the rectangle, the edge anticlockwise from there is on its left.
        inside[pos_of[(0, 1)]] = False
    else:
        for k in range(m):
            ci = arc_has_corner(k)
            if ci is not None:
                inside[k] = corner_inside[ci]
                break
    if all(v is None for v in inside):
        return []
    k0 = inside.index(next(v for v in inside if v is not None))
    for step in range(1, m):
        k = (k0 + step) % m
        inside[k] = not inside[(k - 1) % m]

    def arc_points(k_from, k_to):
        a, b = ends[k_from][0], ends[k_to][0]
        if b < a:
            b += per
        pts = []
        for cp, c in corners + [(cp + per, c) for cp, c in corners]:
            if a < cp < b:
                pts.append(c)
        return pts

    used = set()
    polys = []
    for start in range(len(pieces)):
        if start in used:
            continue
        ring = []
        pi, at_end = start, 0
        guard = 0
        while guard < 4 * len(pieces) + 4:
            guard += 1
            used.add(pi)
            seq = pieces[pi] if at_end == 0 else list(reversed(pieces[pi]))
            ring += seq
            k = pos_of[(pi, 1 - at_end)]
            # Leave along the inside arc next to this end (anticlockwise if the arc after it is
            # inside, else clockwise).
            if inside[k]:
                k2 = (k + 1) % m
                ring += arc_points(k, k2)
            else:
                k2 = (k - 1) % m
                ring += list(reversed(arc_points(k2, k)))
            pi, end = ends[k2][1], ends[k2][2]
            at_end = end
            if pi == start:
                break
        if len(ring) >= 3:
            polys.append(ring)
    return polys


# ---------------------------------------------------------------------------------------------
# Classification

def num(v):
    """Metres from a tag value like '12', '12.5 m', "40'" or '3;4'."""
    if v is None:
        return None
    s = str(v).strip().lower().split(";")[0].replace(",", ".")
    m = re.match(r"^(-?\d+(?:\.\d+)?)\s*(m|meters|metres|ft|')?", s)
    if not m:
        return None
    x = float(m.group(1))
    if m.group(2) in ("ft", "'"):
        x *= 0.3048
    return x


BUILDING_GUESS = {
    "house": 7, "detached": 7, "semidetached_house": 7, "terrace": 8, "bungalow": 4.5, "residential": 10,
    "apartments": 16, "dormitory": 14, "hotel": 20, "garage": 3, "garages": 3, "carport": 3, "shed": 3,
    "hut": 3, "cabin": 3.5, "kiosk": 3, "toilets": 3, "roof": 5, "service": 4, "transformer_tower": 6,
    "industrial": 9, "warehouse": 10, "manufacture": 10, "commercial": 10, "retail": 7, "supermarket": 7,
    "office": 14, "school": 10, "university": 14, "hospital": 18, "church": 15, "chapel": 7, "cathedral": 30,
    "mosque": 15, "temple": 10, "hangar": 12, "farm": 7, "barn": 8, "farm_auxiliary": 6, "stable": 5,
    "greenhouse": 4, "grandstand": 12, "stadium": 22, "sports_hall": 10, "parking": 10, "train_station": 10,
    "public": 10, "civic": 10, "government": 12, "construction": 8, "container": 3, "static_caravan": 3,
    "tower": 25, "water_tower": 25, "bunker": 3, "ruins": 4, "silo": 15, "storage_tank": 10,
}


def building_height(tags, area):
    h = num(tags.get("height"))
    if h and 1.0 <= h <= 600:
        return h, "tag"
    lv = num(tags.get("building:levels"))
    if lv is not None and 0 < lv <= 200:
        roof = num(tags.get("roof:levels")) or 0
        return lv * 3.0 + roof * 2.0 + 1.0, "levels"
    kind = tags.get("building", "yes")
    if kind in BUILDING_GUESS:
        h = float(BUILDING_GUESS[kind])
    elif area < 40:
        h = 3.0
    elif area > 5000:
        h = 12.0
    else:
        h = 7.0
    return h, None  # estimated from the kind of building and its size


def is_grandstand(tags):
    if tags.get("building") == "grandstand" or tags.get("leisure") in ("bleachers", "grandstand") or \
            tags.get("man_made") == "grandstand" or tags.get("amenity") == "grandstand" or \
            tags.get("grandstand") == "yes" or tags.get("building:use") == "grandstand":
        return True
    name = " ".join(str(tags.get(k, "")) for k in ("name", "name:en", "description"))
    return bool(name.strip()) and GRANDSTAND_NAME.search(name) is not None and \
        ("building" in tags or "leisure" in tags or "amenity" in tags)


AREA_KEYS = ("building", "landuse", "landcover", "natural", "leisure", "amenity", "area:highway", "man_made",
             "waterway", "raceway", "surface", "water", "place")
LINE_NATURAL = ("coastline", "tree_row", "cliff", "ridge", "arete", "valley", "earth_bank", "gully")
WATER_LINES = ("river", "stream", "canal", "ditch", "drain", "tidal_channel", "brook", "canoe_pass")
WATER_LINE_W = {"river": 12, "canal": 10, "stream": 3, "tidal_channel": 6, "ditch": 1.5, "drain": 2, "brook": 2}
ROAD_SKIP = ("proposed", "abandoned", "razed", "platform", "elevator", "bus_stop", "services", "rest_area",
             "emergency_bay", "turning_circle", "street_lamp")
GREEN_PARKING = ("grass", "dirt", "ground", "earth", "mud", "unpaved", "grass_paver")
# Ways that are never a part of the circuit itself (track bridges and tunnels are looked for on the others).
NOT_TRACK_WAYS = ("footway", "path", "steps", "cycleway", "bridleway", "corridor", "pedestrian", "platform")
MINOR_ROADS = ("footway", "path", "steps", "cycleway", "bridleway", "corridor", "track", "service", "pedestrian",
               "living_street", "construction", "via_ferrata", "busway")
RAIL_KEEP = ("rail", "light_rail", "tram", "subway", "narrow_gauge", "monorail", "funicular", "preserved",
             "miniature")
RUNOFF_SURFACE = {"gravel": "gravel", "fine_gravel": "gravel", "pebblestone": "gravel", "compacted": "gravel",
                  "sand": "sand", "asphalt": "asphalt", "paved": "asphalt", "concrete": "concrete",
                  "paving_stones": "asphalt", "grass": "grass", "artificial_turf": "grass", "grass_paver": "grass",
                  "dirt": "dirt", "ground": "dirt", "earth": "dirt"}
NOT_AREAS = ("peninsula", "cape", "isthmus", "archipelago", "mountain_range", "plateau", "valley", "landform",
             "ridge", "hill", "massif", "island", "islet", "bay", "strait", "gulf", "sea", "ocean")
LANDUSE_SKIP = ("nature_reserve", "protected_area", "boundary", "common", "dog_park", "fishing", "firepit",
                "picnic_table", "slipway", "bandstand", "outdoor_seating", "adult_gaming_centre")
TREE_AREA = ("wood", "forest")


def is_area(tags, closed):
    if not closed:
        return False
    if tags.get("area") == "no":
        return False
    if is_racing_line(tags) and tags.get("area") != "yes":
        return False
    if tags.get("area") == "yes":
        return True
    if "highway" in tags and "area:highway" not in tags:
        return False
    if tags.get("natural") in LINE_NATURAL or "barrier" in tags and not any(k in tags for k in AREA_KEYS):
        return False
    if tags.get("waterway") in WATER_LINES or tags.get("man_made") in ("embankment", "groyne", "breakwater"):
        return False
    if "railway" in tags and not any(k in tags for k in AREA_KEYS):
        return False
    return any(k in tags for k in AREA_KEYS) or "raceway" in tags


def is_racing_line(tags):
    return tags.get("highway") == "raceway" or (tags.get("leisure") == "track" and "motor" in tags.get("sport", "")) \
        or ("raceway" in tags and tags.get("raceway") not in ("kerb", "runoff", "gravel_trap", "escape", "start_finish",
                                                               "timing", "sector", "start", "finish", "grandstand"))


def runoff_kind(tags):
    """Surface type if the area looks like run-off (only tested next to the track)."""
    r = str(tags.get("raceway", "")).lower()
    if r in ("gravel_trap", "gravel"):
        return "gravel"
    if r in ("runoff", "escape", "escape_road", "run_off"):
        return RUNOFF_SURFACE.get(tags.get("surface", ""), "asphalt")
    if tags.get("area:highway") in ("raceway", "runoff", "service"):
        return RUNOFF_SURFACE.get(tags.get("surface", ""), "asphalt")
    if tags.get("natural") in ("sand", "beach"):
        return "sand"
    if tags.get("landcover") in ("gravel", "sand", "grass"):
        return tags["landcover"]
    if "surface" in tags and (tags.get("area") == "yes" or "landuse" not in tags):
        return RUNOFF_SURFACE.get(tags["surface"])
    if tags.get("landuse") == "grass" or tags.get("landcover") == "grass" or tags.get("leisure") == "grass":
        return "grass"
    return None


def landuse_type(tags):
    for k in ("landuse", "landcover", "natural", "leisure", "amenity", "man_made", "place"):
        v = tags.get(k)
        if v and v not in LANDUSE_SKIP:
            if k == "natural" and v in ("water", "bay", "strait", "coastline") + TREE_AREA:
                return None
            if k == "amenity" and v not in ("parking", "school", "university", "hospital", "college",
                                            "kindergarten", "grave_yard", "marketplace", "fuel"):
                return None
            if k == "man_made" and v not in ("pier", "breakwater", "bridge", "wastewater_plant", "works"):
                return None
            if k == "place" and v not in ("square",):
                return None
            return v
    if tags.get("area:highway"):
        return "paved"
    if tags.get("highway") in ("pedestrian", "footway", "service", "platform") and tags.get("area") == "yes":
        return "paved"
    return None


# ---------------------------------------------------------------------------------------------
# Building one circuit

class Feature:
    __slots__ = ("cls", "rings", "line", "props", "dist", "minor", "order")

    def __init__(self, cls, rings=None, line=None, props=None, minor=False):
        self.cls, self.rings, self.line, self.props, self.minor = cls, rings, line, props or {}, minor
        self.dist = 0.0
        self.order = 0


def build_one(c, cfg_track):
    cid = c["id"]
    lat0, lon0 = c["lat"], c["lon"]
    track = cfg_track
    tpts = [tuple(p) for p in track["points"]]
    pit_main = [tuple(p) for p in track.get("pit", [])]
    xs = [p[0] for p in tpts + pit_main]
    ys = [p[1] for p in tpts + pit_main]
    rect = (min(xs) - MARGIN, min(ys) - MARGIN, max(xs) + MARGIN, max(ys) + MARGIN)
    half_w = track.get("width_m", 13) / 2.0

    with open(os.path.join(CACHE, cid + ".osm.json"), encoding="utf-8") as f:
        osm = json.load(f)
    with open(os.path.join(CACHE, cid + ".rel.json"), encoding="utf-8") as f:
        rel = json.load(f)
    dem = Dem(os.path.join(CACHE, cid + ".dem.json"))

    tidx = SegIndex(tpts, True)
    field = DistField(tpts, rect)
    notes = []

    # ---- Collect raw elements --------------------------------------------------------------
    feats = []
    nodes = []
    racing = []      # (tags, xy) of racing ways, for widths / bridges / start lines
    layered = []     # (tags, xy) of other roads on bridges or in tunnels
    parts = []       # building:part polygons (height source for outlines without one)

    def add_polygon(tags, rings, holes, eid):
        cls_feats = classify_area(tags, rings, holes)
        for ft in cls_feats:
            ft.order = eid
            feats.append(ft)

    def classify_area(tags, rings, holes):
        out = []
        if "building:part" in tags and "building" not in tags:
            for r in rings:
                h = num(tags.get("height"))
                if h is None and num(tags.get("building:levels")) is not None:
                    h = num(tags.get("building:levels")) * 3.0 + 1.0
                if h:
                    parts.append((r, h))
            return out
        if "building" in tags and tags.get("building") not in ("no", "construction_site"):
            for r in rings:
                h, how = building_height(tags, area_abs(r))
                kind = tags.get("building", "yes")
                props = {"h": round(h, 1), "hs": how, "t": kind if kind != "yes" else None}
                if tags.get("roof:shape"):
                    props["roof"] = tags["roof:shape"]
                if tags.get("name"):
                    props["name"] = tags["name"]
                out.append(Feature("grandstands" if is_grandstand(tags) else "buildings", [r] + holes, props=props,
                                   minor=area_abs(r) < 400))
            return out
        if is_grandstand(tags):
            for r in rings:
                h, how = building_height(dict(tags, building="grandstand"), area_abs(r))
                if tags.get("leisure") == "bleachers" and how is None:
                    h = 4.0
                out.append(Feature("grandstands", [r] + holes, props={"h": round(h, 1), "hs": how,
                                                                       "t": "grandstand", "name": tags.get("name")}))
            return out
        if tags.get("amenity") in ("parking",) and tags.get("surface") in GREEN_PARKING:
            # Grass and earth car parks (event parking) are fields: grass land, not an asphalt sheet.
            for r in rings:
                out.append(Feature("landuse", [r] + holes, props={"t": "grass"}, minor=area_abs(r) < 1500))
            return out
        if tags.get("amenity") in ("parking",) and tags.get("parking") not in ("underground",):
            for r in rings:
                out.append(Feature("parking", [r] + holes, props={"t": tags.get("parking", "surface")},
                                   minor=area_abs(r) < 2000))
            return out
        wt = None
        if tags.get("natural") in ("water", "bay", "strait") or tags.get("waterway") in ("riverbank", "dock") or \
                tags.get("landuse") in ("reservoir", "basin", "salt_pond") or tags.get("leisure") == "swimming_pool" \
                or tags.get("water"):
            wt = tags.get("water") or ("pool" if tags.get("leisure") == "swimming_pool" else
                                       tags.get("landuse") or tags.get("waterway") or "water")
            if tags.get("leisure") == "swimming_pool" and tags.get("location") == "indoor":
                return out
            if tags.get("natural") not in (None, "water") and tags.get("natural") in TREE_AREA:
                wt = None
        if wt:
            for r in rings:
                out.append(Feature("water_areas", [r] + holes, props={"t": wt}, minor=wt == "pool"))
            return out
        if tags.get("natural") in TREE_AREA or tags.get("landuse") in TREE_AREA or tags.get("landcover") == "trees":
            for r in rings:
                out.append(Feature("tree_areas", [r] + holes, props={"t": "forest" if tags.get("landuse") == "forest"
                                                                      else "wood",
                                                                      "leaf": tags.get("leaf_type")}))
            return out
        rk = runoff_kind(tags)
        lt = landuse_type(tags)
        for r in rings:
            if rk:
                out.append(Feature("_runoff?", [r] + holes, props={"surface": rk, "t": lt}))
            elif lt:
                out.append(Feature("landuse", [r] + holes, props={"t": lt},
                                   minor=area_abs(r) < 1500 or lt in ("flowerbed", "garden", "playground")))
        return out

    def add_line(tags, xy, eid):
        if is_racing_line(tags):
            racing.append((tags, xy))
            if bt.is_pit(tags) and not bt.is_excluded(tags):
                feats.append(Feature("pit_lanes", line=xy, props={"name": tags.get("name")}))
                return
            # Other racing ways: alternative layouts, karting tracks, service roads of the circuit.
            props = {"t": "raceway"}
            if tags.get("width"):
                props["w"] = num(tags["width"])
            feats.append(Feature("_raceway?", line=xy, props=props))
            return
        if tags.get("barrier") == "kerb" or tags.get("raceway") == "kerb" or "kerb" in tags and "highway" not in tags:
            feats.append(Feature("_kerb?", line=xy, props={"t": tags.get("kerb", "kerb")}))
            return
        if "barrier" in tags and tags["barrier"] not in ("kerb", "yes", "entrance", "gate", "lift_gate", "border_control",
                                                          "toll_booth", "cattle_grid", "bollard", "block", "chain",
                                                          "cycle_barrier", "turnstile", "swing_gate", "planter"):
            props = {"t": tags["barrier"]}
            h = num(tags.get("height"))
            if h:
                props["h"] = h
            feats.append(Feature("barriers", line=xy, props=props, minor=tags["barrier"] in ("hedge", "fence")))
            return
        if tags.get("natural") == "coastline":
            feats.append(Feature("coast", line=xy))
            return
        if tags.get("natural") == "tree_row":
            feats.append(Feature("tree_rows", line=xy, minor=True))
            return
        if tags.get("waterway") in WATER_LINES:
            props = {"t": tags["waterway"]}
            w = num(tags.get("width"))
            props["w"] = round(w, 1) if w else WATER_LINE_W.get(tags["waterway"], 2)
            if tags.get("tunnel") in ("culvert", "yes"):
                props["tunnel"] = 1
            feats.append(Feature("water_lines", line=xy, props=props, minor=tags["waterway"] in ("ditch", "drain")))
            return
        hw = tags.get("highway")
        if hw and (tags.get("bridge") not in (None, "no") or tags.get("tunnel") not in (None, "no")):
            layered.append((tags, xy))   # may be a part of the circuit on a bridge or in a tunnel
        if hw in ("service", "unclassified", "track", "living_street") and bt.is_pit(tags) and \
                not bt.is_excluded(tags):
            feats.append(Feature("_pit?", line=xy, props={"name": tags.get("name")}))
            return
        if hw and hw not in ROAD_SKIP:
            props = {"t": hw}
            w = num(tags.get("width"))
            if w:
                props["w"] = round(w, 1)
            if tags.get("lanes"):
                ln = num(tags["lanes"])
                if ln:
                    props["lanes"] = int(ln)
            add_layers(props, tags)
            if tags.get("surface") and hw in MINOR_ROADS:
                props["surface"] = tags["surface"]
            feats.append(Feature("roads", line=xy, props=props, minor=hw in MINOR_ROADS))
            return
        rw = tags.get("railway")
        if rw in RAIL_KEEP:
            props = {"t": rw}
            add_layers(props, tags)
            feats.append(Feature("railways", line=xy, props=props))
            return
        if tags.get("man_made") in ("pier", "breakwater", "groyne"):
            feats.append(Feature("landuse_lines", line=xy, props={"t": tags["man_made"]}, minor=True))

    def add_layers(props, tags):
        if tags.get("bridge") not in (None, "no"):
            props["bridge"] = 1
        if tags.get("tunnel") not in (None, "no") or tags.get("covered") == "yes" and tags.get("layer", "0").startswith("-"):
            props["tunnel"] = 1
        try:
            layer = int(float(tags.get("layer", "0").split(";")[0]))
        except ValueError:
            layer = 0
        if layer:
            props["layer"] = layer

    seen = set()
    for e in osm["elements"]:
        if (e["type"], e["id"]) in seen:
            continue  # a way can match more than one of the requests
        seen.add((e["type"], e["id"]))
        tags = e.get("tags", {})
        if e["type"] == "node":
            nodes.append((tags, bt.project(e["lat"], e["lon"], lat0, lon0)))
            continue
        if "geometry" not in e:
            continue
        xy = [p for p in to_xy(e["geometry"], lat0, lon0) if p is not None]
        if len(xy) < 2:
            continue
        closed = len(xy) >= 4 and bt.dist(xy[0], xy[-1]) < 0.01
        if is_area(tags, closed):
            add_polygon(tags, [xy[:-1]], [], e["id"])
            # A closed racing way or barrier is also a line (e.g. a fence around a field).
            # (Not a kerb: barrier=kerb on a garden, island or fountain outline is a street kerb.)
            if "barrier" in tags and tags["barrier"] != "kerb":
                add_line({"barrier": tags["barrier"], "height": tags.get("height")}, xy, e["id"])
        else:
            add_line(tags, xy, e["id"])

    # Multipolygon relations.
    corner_sets = rel.get("corner_areas", [])
    clipped_skipped = 0
    for r in rel["elements"]:
        tags = r.get("tags", {})
        if tags.get("natural") in NOT_AREAS or "place" in tags:
            continue  # names of whole regions (the Arabian Peninsula, a bay), not land cover
        outer_parts, inner_parts = [], []
        for m in r.get("members", []):
            if m.get("type") != "way" or "geometry" not in m:
                continue
            xy = to_xy(m["geometry"], lat0, lon0)
            pieces = runs_of(xy)
            (inner_parts if m.get("role") == "inner" else outer_parts).extend(pieces)
        if r.get("_clipped"):
            inner_rect = rect  # the corners asked about are this rectangle's
            rings_o, open_o = join_rings(outer_parts)
            rings_i, open_i = join_rings(inner_parts)
            pieces = []
            for ln in open_o + open_i:
                pieces += clip_line(ln, inner_rect)
            closed_rings = [x for x in rings_o]
            pieces = [p for p in pieces if on_edge(p[0], inner_rect) and on_edge(p[-1], inner_rect)]
            inside = [r["id"] in s for s in corner_sets] if len(corner_sets) == 4 else None
            if pieces and inside is None:
                clipped_skipped += 1
                continue
            polys = close_clipped(pieces, inner_rect, inside) if pieces else []
            holes = [x for x in rings_i]
            rings = polys + closed_rings
            if not pieces and inside and all(inside) and not rings:
                rings = [[(inner_rect[0], inner_rect[1]), (inner_rect[2], inner_rect[1]),
                          (inner_rect[2], inner_rect[3]), (inner_rect[0], inner_rect[3])]]
            for ring in rings:
                hs = [h for h in holes if point_in_ring(h[0], ring)]
                add_polygon(tags, [ring], hs, r["id"])
            continue
        rings_o, open_o = join_rings(outer_parts)
        rings_i, _ = join_rings(inner_parts)
        for leftover in open_o:
            if len(leftover) >= 3 and bt.dist(leftover[0], leftover[-1]) < 50:
                rings_o.append(leftover)
        for ring in rings_o:
            hs = [h for h in rings_i if point_in_ring(h[0], ring)]
            add_polygon(tags, [ring], hs, r["id"])
    if clipped_skipped:
        notes.append("%d very large multipolygon(s) skipped (no corner information)" % clipped_skipped)

    feats = chain_lines(feats)
    feats += sea_from_coast([f.line for f in feats if f.cls == "coast"], rect)

    # ---- Clip, simplify, measure ----------------------------------------------------------
    pit_lines = [f.line for f in feats if f.cls == "pit_lanes"]
    kept = []
    for f in feats:
        if f.rings is not None:
            eps = EPS_BUILDING if f.cls in ("buildings", "grandstands", "parking") else EPS_LINE
            outer = simplify_ring(clip_polygon(f.rings[0], rect), eps)
            if len(outer) < 3 or area_abs(outer) < 2.0:
                continue
            holes = []
            for h in f.rings[1:]:
                hh = simplify_ring(clip_polygon(h, rect), eps)
                if len(hh) >= 3 and area_abs(hh) >= 2.0:
                    holes.append(hh)
            f.rings = [outer] + holes
            d = field.of(edge_samples(outer, 25.0))
            if d > MARGIN:
                # A big polygon may hold the track although all its corners are far away.
                if any(point_in_ring(p, outer) for p in tpts[::max(1, len(tpts) // 24)]):
                    d = 0.0
            if d > MARGIN + 100:
                continue
            f.dist = d
            kept.append(f)
        else:
            eps = EPS_BUILDING if f.cls in ("barriers", "_kerb?", "pit_lanes") else EPS_LINE
            for piece in clip_line(f.line, rect):
                piece = bt.rdp(piece, eps)
                if bt.poly_length(piece) < 1.0:
                    continue
                d = field.of(piece)
                if d > MARGIN + 100:
                    continue
                g = Feature(f.cls, line=piece, props=f.props, minor=f.minor)
                g.dist = d
                kept.append(g)

    # ---- Track features --------------------------------------------------------------------
    def near_track(pts, limit):
        best = math.inf
        for p in pts:
            best = min(best, tidx.nearest(p, limit)[0])
        return best

    pidx = [SegIndex(pl, False, cell=40.0) for pl in pit_lines + ([pit_main] if pit_main else [])]
    final = []
    for f in kept:
        if f.cls == "_runoff?":
            ring = f.rings[0]
            d = near_track(edge_samples(ring), 60.0) if f.dist < 120 else math.inf
            samp = tpts[::3]
            n_in = sum(1 for p in samp if point_in_ring(p, ring)) if f.dist < 60 else 0
            a = area_abs(ring)
            # Run-off lies beside the track; a polygon holding much of the track (the whole
            # circuit's tarmac or grounds) or a very large one is land use instead.
            too_big = a > (60000 if f.props["surface"] == "grass" else 120000) or n_in > 0.2 * len(samp)
            if (d - half_w <= 25.0 or n_in) and not too_big:
                f.cls = "runoff"
                f.props = {"surface": f.props["surface"]}
            elif f.props.get("t") or f.props["surface"] in ("asphalt", "concrete"):
                f.cls = "landuse"
                f.props = {"t": f.props.get("t") or "paved"}
                f.minor = area_abs(ring) < 1500
            else:
                continue
        elif f.cls == "_pit?":
            f.cls = "pit_lanes" if f.dist < 150 else "roads"
            if f.cls == "roads":
                f.props = {"t": "service"}
        elif f.cls == "_kerb?":
            # Most of the kerb must run along the track edge: a street kerb that only touches the
            # track at one end (Madrid, Las Vegas) is not a track kerb.
            ds = sorted(tidx.nearest(p, 60.0)[0] for p in bt.resample(f.line, 5.0, closed=False))
            if not ds or ds[len(ds) // 2] - half_w > 8.0:
                continue
            f.cls = "kerbs"
        elif f.cls == "_raceway?":
            # Ways that run along the loop itself are already in the track file.
            samp = bt.resample(f.line, 10.0, closed=False)
            ds = [tidx.nearest(p, 20.0)[0] for p in samp]
            if sum(1 for d in ds if d < 4.0) > 0.7 * len(ds):
                continue
            f.cls = "roads"
        elif f.cls == "buildings" and pidx:
            ring = f.rings[0]
            cpt = centroid(ring)
            dp = min(min(ix.nearest(p, 60.0)[0] for ix in pidx) for p in ring + [cpt])
            dt = tidx.nearest(cpt, 200.0)[0]
            if dp < 35.0 and dp < dt:
                f.cls = "pit_buildings"
        final.append(f)

    # Buildings without a height of their own: the tallest building:part inside them.
    for f in final:
        if f.cls in ("buildings", "grandstands", "pit_buildings") and f.props.get("hs") is None and parts:
            ring = f.rings[0]
            best = None
            for pr, ph in parts:
                if point_in_ring(centroid(pr), ring):
                    best = max(best or 0.0, ph)
            if best:
                f.props["h"] = round(best, 1)
                f.props["hs"] = "parts"

    # Track width from tagged racing ways, as ranges of arc length.
    widths = []
    bridges = []
    racing_cover = []  # arc ranges of the racing ways (they come first in the loop below)
    # (Street circuits: a public road that is part of the loop can carry the bridge or tunnel tag.)
    for is_racing, (tags, xy) in [(True, r) for r in racing] + [(False, r) for r in layered]:
        # A footway, path or service way in a tunnel (or covered) along the track is a passage under it or
        # beside it, never the track itself (Singapore's underground walkways). On a bridge it can be the
        # pavement of the road bridge the circuit uses (Anderson Bridge), so those still count.
        underground = not is_racing and tags.get("highway") in NOT_TRACK_WAYS and \
            (tags.get("tunnel") not in (None, "no") or tags.get("covered") == "yes")
        if underground and tags.get("bridge") in (None, "no"):
            continue
        samp = bt.resample(xy, 5.0, closed=False) if bt.poly_length(xy) > 5 else xy
        hits = [tidx.nearest(p, 8.0) for p in samp]
        on = [h[1] for h in hits if h[1] is not None]
        if len(on) < max(2, 0.7 * len(samp)) or bt.poly_length(xy) < 10:
            continue
        rng = arc_range(on, tidx.length)
        if rng is None or rng[1] - rng[0] < 0.6 * bt.poly_length(xy):
            continue  # it crosses the track rather than running along it
        if rng[1] - rng[0] > 1.5 * bt.poly_length(xy) + 20.0:
            continue  # it touches the track at two places far apart (Singapore's underground footways)
        if is_racing:
            racing_cover.append(rng)
        elif tags.get("bridge") in (None, "no") and span_cover(rng, racing_cover, tidx.length) > 0.1:
            # Another way in a tunnel where the mapped racing line runs on: it passes under the track
            # (where the circuit itself goes underground, its racing ways leave a gap that the tunnel's
            # way fills, as on the Madring).
            continue
        w = num(tags.get("width"))
        if is_racing and w and 4 <= w <= 40:
            widths.append([round(rng[0], 1), round(rng[1], 1), round(w, 1)])
        if tags.get("bridge") not in (None, "no"):
            bridges.append({"s0": round(rng[0], 1), "s1": round(rng[1], 1), "t": "bridge"})
        if not underground and (tags.get("tunnel") not in (None, "no") or tags.get("covered") == "yes"):
            bridges.append({"s0": round(rng[0], 1), "s1": round(rng[1], 1),
                            "t": "tunnel" if tags.get("tunnel") not in (None, "no") else "covered"})
    widths = merge_ranges(widths)
    bridges = merge_layers(bridges)

    def track_layer_at(s):
        for b in bridges:
            if in_range(s, b["s0"], b["s1"], tidx.length):
                return 1 if b["t"] == "bridge" else -1
        return 0

    # Crossings: what passes over or under the track.
    crossings = []
    for f in final:
        if f.line is None or f.cls not in ("roads", "railways", "water_lines", "pit_lanes"):
            continue
        p = f.props
        for i in range(len(f.line) - 1):
            for s, q in tidx.crossings(f.line[i], f.line[i + 1]):
                tl = track_layer_at(s)
                fl = p.get("layer", 0) + (1 if p.get("bridge") else 0) - (1 if p.get("tunnel") else 0)
                if f.cls == "water_lines":
                    fl = min(fl, -1)
                if fl > tl:
                    kind = "over"
                elif fl < tl:
                    kind = "under"
                else:
                    continue
                what = {"roads": "road", "railways": "railway", "water_lines": "water", "pit_lanes": "pit"}[f.cls]
                crossings.append({"s": round(s, 1), "x": round(q[0], 1), "y": round(q[1], 1), "kind": kind,
                                  "what": what, "t": p.get("t", "")})
    # Bridge structures mapped as areas (footbridges, advertising bridges over the track).
    for f in final:
        if f.rings is None or f.props.get("t") != "bridge" or f.dist > 30:
            continue
        ring = f.rings[0]
        ss = []
        for i in range(len(ring)):
            ss += [s for s, _ in tidx.crossings(ring[i - 1], ring[i])]
        if len(ss) >= 2:
            rng = arc_range(ss, tidx.length)
            if rng and rng[1] - rng[0] < 80:
                s = ((rng[0] + rng[1]) / 2.0) % tidx.length
                if track_layer_at(s) == 0 and not any(abs(cr["s"] - s) < 25 and cr["kind"] == "over"
                                                      for cr in crossings):
                    q = point_at(tidx, s)
                    crossings.append({"s": round(s, 1), "x": round(q[0], 1), "y": round(q[1], 1), "kind": "over",
                                      "what": "bridge", "t": "structure"})
    crossings.sort(key=lambda d: d["s"])
    crossings = dedupe(crossings, 15.0)

    # Start line and timing points tagged in the map.
    timing = []
    start_osm = None
    for tags, p in nodes:
        rw = re.sub(r"[-/ ]+", "_", str(tags.get("raceway", "")).lower())
        name = " ".join(str(tags.get(k, "")) for k in ("name", "name:en", "description"))
        if not rw and not name.strip() and tags.get("sport") != "motor":
            continue
        # Only points on the loop itself: a line 20-40 m away belongs to something else (Spa's karting
        # track has its own start/finish node 28 m from the circuit).
        d, s, _ = tidx.nearest(p, max(15.0, half_w + 8.0))
        if s is None:
            continue
        kind = None
        if rw in ("start_finish", "start", "finish", "start_line", "finish_line", "start_finish_line") or \
                (START_NODE.search(name) and ("raceway" in tags or tags.get("sport") == "motor" or d < 15)):
            kind = "start_finish" if "start" in (rw + name.lower()) or "ziel" in name.lower() else "finish"
        elif rw in ("timing", "sector", "timing_point", "split", "checkpoint") or SECTOR_NODE.search(name):
            kind = "sector" if "sector" in (rw + name.lower()) or "sektor" in name.lower() else "timing"
        elif rw:
            kind = rw
        if not kind or kind in ("kerb",):
            continue
        item = {"s": round(s, 1), "x": round(p[0], 1), "y": round(p[1], 1), "kind": kind}
        if tags.get("name"):
            item["name"] = tags["name"]
        timing.append(item)
        # A start/finish line beats a finish-only line (Barcelona has a second one for bikes).
        rank = (0 if kind == "start_finish" else 1, d)
        if kind in ("start_finish", "finish") and (start_osm is None or rank < start_osm[0]):
            start_osm = (rank, s, p)
    timing.sort(key=lambda t: t["s"])
    if start_osm:
        s = start_osm[1]
        off = s if s <= tidx.length / 2 else s - tidx.length
        start_line = {"s": 0.0, "x": tpts[0][0], "y": tpts[0][1], "source": "track file",
                      "osm_s": round(s, 1), "osm_offset_m": round(off, 1)}
        notes.append("start/finish tagged in OSM %.0f m from the track file's start" % off)
    else:
        start_line = {"s": 0.0, "x": tpts[0][0], "y": tpts[0][1], "source": "track file"}

    # Trees as single points (near the track first).
    tree_pts = []
    for tags, p in nodes:
        if tags.get("natural") == "tree" and rect[0] <= p[0] <= rect[2] and rect[1] <= p[1] <= rect[3]:
            tree_pts.append((field.at(p), p))
    tree_pts.sort()

    # ---- Elevation -----------------------------------------------------------------------
    dense0 = bt.resample(tpts, 5.0)
    covered = cover_along(dense0, final, tree_pts, crossings, bridges)
    dense, s_dense, h_dense = track_profile(tpts, dem, lat0, lon0, covered)
    ref = h_dense[0]
    track_h, loop_len = heights_at(tpts, dense, s_dense, h_dense)
    cols = int(math.ceil((rect[2] - rect[0]) / GRID_STEP)) + 1
    rows = int(math.ceil((rect[3] - rect[1]) / GRID_STEP)) + 1
    grid = []
    for r in range(rows):
        y = rect[1] + r * GRID_STEP
        for cc in range(cols):
            x = rect[0] + cc * GRID_STEP
            grid.append(dem.sample(*unproject(x, y, lat0, lon0)) - ref)
    if c.get("dem_open_m"):
        # Per-circuit (tools/circuits/wide/<id>.json): large buildings left in the surface model by the
        # 90 m opening (malls, podiums, convention halls on flat city land) taken out near the track.
        floor = c.get("dem_floor_m", -1e9)
        lowered = open_near_track(grid, cols, rows, rect[0], rect[1], GRID_STEP, tpts, c["dem_open_m"], floor)
        notes.append("height grid: buildings wider than 90 m taken out within %d m of the track (fading out by %d m) "
                     "by a %d m grey-scale opening floored at %.1f m (%d cells lowered by more than 1 m)"
                     % (OPEN_NEAR_FULL_M, OPEN_NEAR_FADE_M, c["dem_open_m"], floor, lowered))
    track_rel = [h - ref for h in track_h]

    # ---- Assemble, trimmed to the size budget ----------------------------------------------
    budget = BUDGET_BIG if loop_len > 9000 else BUDGET
    elev = {
        "source": dem.source,
        "datum": "start line",
        "start_line_m": round(ref, 1),
        "start_line_m_means": "height of the start line above the EGM2008 geoid (sea level), metres",
        "grid": {"x0": round(rect[0], 1), "y0": round(rect[1], 1), "step": GRID_STEP, "cols": cols, "rows": rows,
                 "encoding": "dm-row-delta", "h": encode_grid(grid, cols)},
        "min_m": round(min(grid), 1), "max_m": round(max(grid), 1),
        "track_h": [round(h, 1) for h in track_rel],
        "track_min_m": round(min(track_rel), 1), "track_max_m": round(max(track_rel), 1),
    }
    if c.get("sea_level_m") is not None:
        # An inland sea with its own level (the Caspian at Baku, -28 m): the game puts the water there.
        elev["sea_level_m"] = c["sea_level_m"]
        elev["sea_level_m_means"] = "level of the sea next to the circuit on the same datum as start_line_m, metres"
    if pit_main:
        elev["pit_h"] = [round(h - ref, 1) for h in heights_along(pit_main, dem, lat0, lon0)]

    head = {
        "format": "drawit-circuit-detail",
        "version": 1,
        "id": cid,
        "name": c["name"],
        "attribution": OSM_CREDIT + "; " + DEM_CREDIT[dem.source],
        "sources": [
            {"name": "OpenStreetMap", "licence": "ODbL 1.0", "url": "https://www.openstreetmap.org/copyright",
             "data_date": osm.get("osm3s", {}).get("timestamp_osm_base", osm.get("fetched"))},
            {"name": dem.source, "licence": "Copernicus DEM licence (free use with attribution)",
             "url": "https://registry.opendata.aws/copernicus-dem/", "doi": "https://doi.org/10.5270/ESA-c5d3d65",
             "fetched": dem.g.get("fetched")},
        ],
        "frame": {"origin_lat": lat0, "origin_lon": lon0, "units": "m", "axes": "x east, y north",
                  "same_as": "data/tracks/world/%s.json" % cid},
        "area": [round(v, 1) for v in rect],
        "geometry_encoding": "dm-delta",
    }

    def assemble(r_minor, r_major, tree_cap):
        sel = [f for f in final if not (f.minor and f.dist > r_minor) and
               not (f.dist > r_major and trimmable(f))]
        out = dict(head)
        out["elevation"] = elev
        trk = {"start_line": start_line, "timing": timing, "widths": widths, "track_bridges": bridges,
               "crossings": crossings}
        for key in ("pit_lanes", "pit_buildings", "kerbs", "runoff", "barriers"):
            trk[key] = [pack(f) for f in sel if f.cls == key]
        if not trk["pit_lanes"] and pit_main:
            trk["pit_lanes"] = [{"p": encode_pts(pit_main), "source": "track file"}]
        out["track"] = trk
        for key in ("buildings", "grandstands", "parking", "roads", "railways"):
            out[key] = [pack(f) for f in sel if f.cls == key]
        out["water"] = {"areas": [pack(f) for f in sel if f.cls == "water_areas"],
                        "lines": [pack(f) for f in sel if f.cls == "water_lines"],
                        "coast": [pack(f) for f in sel if f.cls == "coast"]}
        tp = [p for d, p in tree_pts if d <= r_minor][:tree_cap]
        out["trees"] = {"areas": [pack(f) for f in sel if f.cls == "tree_areas"],
                        "rows": [pack(f) for f in sel if f.cls == "tree_rows"],
                        "points": encode_pts(tp)}
        out["landuse"] = [pack(f) for f in sel if f.cls in ("landuse", "landuse_lines")]
        if r_major < MARGIN:
            out["trimmed"] = {"major_radius_m": r_major, "major_what": "buildings, car parks, land use and roads "
                                                                       "below secondary farther than this were left out "
                                                                       "as well"}
        if r_minor < MARGIN:
            out.setdefault("trimmed", {}).update({"minor_radius_m": r_minor,
                              "what": "small buildings, paths and service roads, small car parks and land use, "
                                      "hedges and fences, tree rows and single trees farther than this from the "
                                      "track were left out to keep the file small"})
        if tree_cap < len(tree_pts):
            out.setdefault("trimmed", {})["trees_kept"] = tree_cap
        if notes:
            out["notes"] = notes
        return out

    tree_cap = 6000
    text = None
    steps = [(r, MARGIN + 100) for r in (MARGIN + 100, 1200, 900, 700, 500, 350, 250)] + \
        [(250, r) for r in (1200, 1000, 800, 650, 500)]
    for r_minor, r_major in steps:
        doc = assemble(r_minor, r_major, tree_cap)
        text = json.dumps(doc, ensure_ascii=False, separators=(",", ":"))
        if len(text.encode("utf-8")) <= budget:
            break
        tree_cap = min(tree_cap, 4000)
    return doc, text, dense, track_rel


def cover_along(dense, final, tree_pts, crossings, bridges):
    """For every 5 m point of the track: does something stand on or over it in the map (trees,
    buildings, grandstands within the five cross samples, a tree row or single tree within 15 m,
    something crossing over it, or a tunnel)? The surface model measures the top of those."""
    cell = 50.0
    grid = {}

    def put(item, x0, y0, x1, y1):
        for gx in range(int(math.floor(x0 / cell)), int(math.floor(x1 / cell)) + 1):
            for gy in range(int(math.floor(y0 / cell)), int(math.floor(y1 / cell)) + 1):
                grid.setdefault((gx, gy), []).append(item)

    for f in final:
        if f.dist > 80:
            continue
        if f.rings is not None and f.cls in ("tree_areas", "buildings", "grandstands", "pit_buildings"):
            ring = f.rings[0]
            xs, ys = [p[0] for p in ring], [p[1] for p in ring]
            put(("poly", ring, (min(xs), min(ys), max(xs), max(ys))), min(xs), min(ys), max(xs), max(ys))
        elif f.line is not None and f.cls == "tree_rows":
            for i in range(len(f.line) - 1):
                a, b = f.line[i], f.line[i + 1]
                put(("seg", a, b, 15.0), min(a[0], b[0]) - 15, min(a[1], b[1]) - 15,
                    max(a[0], b[0]) + 15, max(a[1], b[1]) + 15)
    pts = [(p, 15.0) for d, p in tree_pts if d < 80] + \
        [((cr["x"], cr["y"]), 25.0) for cr in crossings if cr["kind"] == "over"]
    for p, r in pts:
        put(("seg", p, p, r), p[0] - r, p[1] - r, p[0] + r, p[1] + r)

    def hit(q):
        for item in grid.get((int(math.floor(q[0] / cell)), int(math.floor(q[1] / cell))), ()):
            if item[0] == "poly":
                x0, y0, x1, y1 = item[2]
                if x0 <= q[0] <= x1 and y0 <= q[1] <= y1 and point_in_ring(q, item[1]):
                    return True
            else:
                a, b, r = item[1], item[2], item[3]
                dx, dy = b[0] - a[0], b[1] - a[1]
                l2 = dx * dx + dy * dy
                t = 0.0 if l2 == 0 else max(0.0, min(1.0, ((q[0] - a[0]) * dx + (q[1] - a[1]) * dy) / l2))
                if math.hypot(q[0] - a[0] - dx * t, q[1] - a[1] - dy * t) <= r:
                    return True
        return False

    n = len(dense)
    out = []
    s = 0.0
    tunnels = [(b["s0"], b["s1"]) for b in bridges if b["t"] != "bridge"]
    loop = sum(bt.dist(dense[i - 1], dense[i]) for i in range(n))
    for i in range(n):
        if i:
            s += bt.dist(dense[i - 1], dense[i])
        a, b = dense[i - 1], dense[(i + 1) % n]
        l = bt.dist(a, b) or 1.0
        nx, ny = -(b[1] - a[1]) / l, (b[0] - a[0]) / l
        c = any(hit((dense[i][0] + nx * off, dense[i][1] + ny * off)) for off in SIDE_SAMPLES)
        if not c and tunnels:
            c = any(in_range(s, s0, s1, loop) for s0, s1 in tunnels)
        out.append(c)
    return out


def sea_from_coast(lines, rect):
    """Sea polygons inside the rectangle from coastline pieces (land on the left, sea on the
    right in OpenStreetMap); islands become holes."""
    pieces, islands = [], []
    for ln in lines:
        if len(ln) >= 4 and bt.dist(ln[0], ln[-1]) < 0.01:
            ring = ln[:-1]
            if all(rect[0] <= p[0] <= rect[2] and rect[1] <= p[1] <= rect[3] for p in ring):
                islands.append(ring)
                continue
        for pc in clip_line(ln, rect):
            if on_edge(pc[0], rect) and on_edge(pc[-1], rect):
                pieces.append(pc)
    if pieces:
        polys = close_clipped(pieces, rect, None, right_inside=True)
    elif islands:
        polys = [[(rect[0], rect[1]), (rect[2], rect[1]), (rect[2], rect[3]), (rect[0], rect[3])]]
    else:
        polys = []
    out = []
    for poly in polys:
        holes = [i for i in islands if point_in_ring(i[0], poly)]
        out.append(Feature("water_areas", [poly] + holes, props={"t": "sea"}))
    return out


def chain_lines(feats):
    """Joins line features of the same kind and properties that continue one another (the map
    splits a road into many ways), so that they are stored as fewer, longer lines."""
    key = lambda p: (round(p[0], 2), round(p[1], 2))
    groups = {}
    out = []
    for f in feats:
        if f.line is None:
            out.append(f)
        else:
            groups.setdefault((f.cls, f.minor, json.dumps(f.props, sort_keys=True)), []).append(f)
    for fs in groups.values():
        ends = {}
        for i, f in enumerate(fs):
            for k in (key(f.line[0]), key(f.line[-1])):
                ends.setdefault(k, []).append(i)
        used = set()
        for i, f in enumerate(fs):
            if i in used:
                continue
            used.add(i)
            pts = list(f.line)
            for forward in (True, False):
                while True:
                    k = key(pts[-1] if forward else pts[0])
                    at = ends.get(k, [])
                    nxt = [j for j in at if j not in used]
                    if len(at) != 2 or len(nxt) != 1 or key(pts[0]) == key(pts[-1]):
                        break
                    j = nxt[0]
                    used.add(j)
                    q = list(fs[j].line)
                    if forward:
                        if key(q[0]) != k:
                            q.reverse()
                        pts += q[1:]
                    else:
                        if key(q[-1]) != k:
                            q.reverse()
                        pts = q[:-1] + pts
            g = Feature(f.cls, line=pts, props=f.props, minor=f.minor)
            out.append(g)
    return out


def edge_samples(ring, step=10.0):
    pts = []
    for i in range(len(ring)):
        a, b = ring[i - 1], ring[i]
        n = max(1, int(bt.dist(a, b) / step))
        for k in range(n):
            pts.append((a[0] + (b[0] - a[0]) * k / n, a[1] + (b[1] - a[1]) * k / n))
    return pts


def point_at(idx, s):
    s %= idx.length
    for a, b, s0, l in idx.segs:
        if s0 <= s <= s0 + l:
            t = (s - s0) / l if l else 0.0
            return (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t)
    return idx.segs[0][0]


MAJOR_ROADS = ("motorway", "motorway_link", "trunk", "trunk_link", "primary", "primary_link", "secondary",
               "secondary_link", "raceway")


def trimmable(f):
    """Features dropped far from the track when a file is still too big without the minor ones."""
    if f.cls in ("buildings", "parking", "landuse"):
        return True
    return f.cls == "roads" and f.props.get("t") not in MAJOR_ROADS


def pack(f):
    d = {}
    if f.rings is not None:
        d["p"] = encode_pts(f.rings[0])
        if len(f.rings) > 1:
            d["holes"] = [encode_pts(h) for h in f.rings[1:]]
    else:
        d["p"] = encode_pts(f.line)
    for k, v in f.props.items():
        if v is not None and v != "":
            d[k] = v
    return d


def heights_along(pts, dem, lat0, lon0):
    return [dem.sample(*unproject(p[0], p[1], lat0, lon0)) for p in pts]


def rect_of_bbox(bbox, lat0, lon0):
    s, w, n, e = bbox
    a = bt.project(s, w, lat0, lon0)
    b = bt.project(n, e, lat0, lon0)
    return (a[0], a[1], b[0], b[1])


def on_edge(p, rect, e=0.05):
    return abs(p[0] - rect[0]) < e or abs(p[0] - rect[2]) < e or abs(p[1] - rect[1]) < e or abs(p[1] - rect[3]) < e


OPEN_NEAR_FULL_M = 400.0   # open_near_track: full effect this close to the track ...
OPEN_NEAR_FADE_M = 800.0   # ... none beyond this


def open_near_track(grid, cols, rows, x0, y0, step, track_pts, open_m, floor):
    """Grey-scale opening (running minimum, then maximum, over a square window of about open_m) of the
    height grid (in place), applied near the track only and only where it lowers the ground: removes
    objects narrower than the window (big buildings in the surface model) and keeps wider land. Values
    are floored at floor first, so that strips of land beside water do not sink into it. Returns the
    number of cells lowered by more than 1 m."""
    rad = max(1, int(round(open_m / step)) // 2)
    # Distance of every cell to the track (track points every step metres, cells within the fade range).
    dist = [1e9] * (cols * rows)
    reach = int(math.ceil(OPEN_NEAR_FADE_M / step))
    for px, py in bt.resample(track_pts, step):
        ci, ri = int(round((px - x0) / step)), int(round((py - y0) / step))
        for r in range(max(0, ri - reach), min(rows, ri + reach + 1)):
            y = y0 + r * step
            for cc in range(max(0, ci - reach), min(cols, ci + reach + 1)):
                d = math.hypot(x0 + cc * step - px, y - py)
                k = r * cols + cc
                if d < dist[k]:
                    dist[k] = d

    def run(v, fn):
        # Square window, separable: along rows, then along columns.
        tmp = [fn(v[r * cols + max(0, cc - rad): r * cols + min(cols, cc + rad + 1)]) for r in range(rows) for cc in range(cols)]
        return [fn(tmp[rr * cols + cc] for rr in range(max(0, r - rad), min(rows, r + rad + 1)))
                for r in range(rows) for cc in range(cols)]

    floored = [max(v, floor) for v in grid]
    opened = run(run(floored, min), max)
    lowered = 0
    for k, (v, o) in enumerate(zip(grid, opened)):
        if v <= floor or o >= v:
            continue
        w = min(1.0, max(0.0, (OPEN_NEAR_FADE_M - dist[k]) / (OPEN_NEAR_FADE_M - OPEN_NEAR_FULL_M)))
        nv = v + (o - v) * w
        if v - nv > 1.0:
            lowered += 1
        grid[k] = nv
    return lowered


def arc_range(svals, total):
    """Smallest arc (s0, s1) of a closed loop that holds all values (s1 may exceed total)."""
    sv = sorted(svals)
    if not sv:
        return None
    gaps = [(sv[(i + 1) % len(sv)] - sv[i]) % total for i in range(len(sv))]
    k = max(range(len(sv)), key=lambda i: gaps[i])
    s0 = sv[(k + 1) % len(sv)]
    s1 = sv[k]
    if s1 < s0:
        s1 += total
    if s1 - s0 > total * 0.9:
        return None
    return s0, s1


def span_cover(rng, ranges, total):
    """Share of the arc range rng (s0, s1) that the arc ranges cover (closed loop of length total)."""
    s0, s1 = rng
    if s1 - s0 <= 0:
        return 0.0
    covered = 0.0
    for a0, a1 in ranges:
        for k in (-total, 0.0, total):
            covered += max(0.0, min(s1, a1 + k) - max(s0, a0 + k))
    return min(1.0, covered / (s1 - s0))


def in_range(s, s0, s1, total):
    return s0 <= s <= s1 or s0 <= s + total <= s1


def merge_ranges(rs):
    rs.sort()
    out = []
    for r in rs:
        if out and r[0] <= out[-1][1] + 1.0 and abs(r[2] - out[-1][2]) < 0.05:
            out[-1][1] = max(out[-1][1], r[1])
        else:
            out.append(list(r))
    return out


def merge_layers(bs):
    bs.sort(key=lambda b: (b["t"], b["s0"]))
    out = []
    for b in bs:
        if out and out[-1]["t"] == b["t"] and b["s0"] <= out[-1]["s1"] + 2.0:
            out[-1]["s1"] = max(out[-1]["s1"], b["s1"])
        else:
            out.append(dict(b))
    out.sort(key=lambda b: b["s0"])
    return out


def dedupe(items, within):
    out = []
    for it in items:
        if out and abs(it["s"] - out[-1]["s"]) < within and it["what"] == out[-1]["what"] and \
                it["kind"] == out[-1]["kind"]:
            continue
        out.append(it)
    return out


# ---------------------------------------------------------------------------------------------
# Preview (our own little rasteriser)

LANDUSE_COL = {
    "grass": (150, 196, 110), "meadow": (165, 205, 120), "farmland": (226, 216, 150), "farmyard": (220, 200, 160),
    "orchard": (170, 210, 130), "vineyard": (180, 200, 120), "residential": (214, 206, 206),
    "industrial": (205, 190, 205), "commercial": (230, 200, 200), "retail": (235, 195, 195),
    "park": (170, 220, 150), "garden": (175, 220, 160), "pitch": (140, 205, 160), "golf_course": (165, 225, 165),
    "scrub": (160, 190, 120), "heath": (200, 200, 150), "grassland": (180, 210, 130), "sand": (240, 225, 170),
    "beach": (245, 230, 180), "wetland": (150, 190, 190), "cemetery": (170, 200, 170), "railway": (200, 190, 200),
    "construction": (200, 190, 160), "paved": (190, 190, 190), "brownfield": (190, 180, 150),
}
RUNOFF_COL = {"gravel": (205, 180, 120), "sand": (238, 220, 150), "asphalt": (110, 110, 115),
              "concrete": (150, 150, 150), "grass": (120, 185, 90), "dirt": (170, 140, 100)}


class Canvas:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.img = bytearray(w * h * 3)

    def blend(self, i, col, a):
        img = self.img
        if a >= 1.0:
            img[i:i + 3] = bytes(col)
        else:
            img[i] = int(img[i] * (1 - a) + col[0] * a)
            img[i + 1] = int(img[i + 1] * (1 - a) + col[1] * a)
            img[i + 2] = int(img[i + 2] * (1 - a) + col[2] * a)

    def fill(self, rings, col, a=1.0):
        edges = []
        for ring in rings:
            for i in range(len(ring)):
                p, q = ring[i - 1], ring[i]
                if p[1] != q[1]:
                    edges.append((p, q))
        if not edges:
            return
        ymin = max(0, int(math.floor(min(min(p[1], q[1]) for p, q in edges))))
        ymax = min(self.h - 1, int(math.ceil(max(max(p[1], q[1]) for p, q in edges))))
        for y in range(ymin, ymax + 1):
            yc = y + 0.5
            xs = []
            for p, q in edges:
                if (p[1] <= yc) != (q[1] <= yc):
                    xs.append(p[0] + (yc - p[1]) * (q[0] - p[0]) / (q[1] - p[1]))
            xs.sort()
            for k in range(0, len(xs) - 1, 2):
                x0 = max(0, int(math.ceil(xs[k] - 0.5)))
                x1 = min(self.w - 1, int(math.floor(xs[k + 1] - 0.5)))
                base = y * self.w * 3
                for x in range(x0, x1 + 1):
                    self.blend(base + x * 3, col, a)

    def dot(self, x, y, col, r=1, a=1.0):
        for yy in range(int(y) - r + 1, int(y) + r):
            for xx in range(int(x) - r + 1, int(x) + r):
                if 0 <= xx < self.w and 0 <= yy < self.h:
                    self.blend((yy * self.w + xx) * 3, col, a)

    def line(self, pts, col, r=1, a=1.0, dash=0):
        for i in range(len(pts) - 1):
            p, q = pts[i], pts[i + 1]
            n = int(max(abs(q[0] - p[0]), abs(q[1] - p[1]))) + 1
            for k in range(n + 1):
                if dash and (k // dash) % 2:
                    continue
                t = k / n
                self.dot(p[0] + (q[0] - p[0]) * t, p[1] + (q[1] - p[1]) * t, col, r, a)


def draw_preview(doc, track, path):
    x0, y0, x1, y1 = doc["area"]
    scale = 1100.0 / max(x1 - x0, y1 - y0)       # pixels per metre
    w, h = int((x1 - x0) * scale) + 1, int((y1 - y0) * scale) + 1
    cv = Canvas(w, h)

    def m(p):
        return ((p[0] - x0) * scale, (y1 - p[1]) * scale)

    def mp(arr):
        return [m(p) for p in decode_pts(arr)]

    # Height shading: tint by height plus light from the north-west.
    g = doc["elevation"]["grid"]
    cols, rows, step = g["cols"], g["rows"], g["step"]
    vals = []
    for r in range(rows):
        acc = 0
        for cc in range(cols):
            v = g["h"][r * cols + cc]
            acc = v if cc == 0 else acc + v
            vals.append(acc / 10.0)
    lo, hi = min(vals), max(vals)
    span = max(hi - lo, 1.0)
    for py in range(h):
        gy = (y1 - (py + 0.5) / scale - g["y0"]) / step
        r = min(max(int(gy), 0), rows - 2)
        ty = min(max(gy - r, 0.0), 1.0)
        for px in range(w):
            gx = ((px + 0.5) / scale + x0 - g["x0"]) / step
            cc = min(max(int(gx), 0), cols - 2)
            tx = min(max(gx - cc, 0.0), 1.0)
            k = r * cols + cc
            a0, a1, b0, b1 = vals[k], vals[k + 1], vals[k + cols], vals[k + cols + 1]
            v = (a0 * (1 - tx) + a1 * tx) * (1 - ty) + (b0 * (1 - tx) + b1 * tx) * ty
            dzx = (a1 - a0) * (1 - ty) + (b1 - b0) * ty
            dzy = (b0 - a0) * (1 - tx) + (b1 - a1) * tx
            shade = max(0.35, min(1.25, 1.0 + (-dzx + dzy) / step * 1.6))
            t = (v - lo) / span
            base = (int(205 - 40 * t), int(215 - 80 * t), int(170 - 70 * t))
            i = (py * w + px) * 3
            cv.img[i] = min(255, int(base[0] * shade))
            cv.img[i + 1] = min(255, int(base[1] * shade))
            cv.img[i + 2] = min(255, int(base[2] * shade))

    for f in doc["landuse"]:
        if "holes" in f or len(f["p"]) >= 6:
            col = LANDUSE_COL.get(f.get("t"), (200, 200, 180))
            cv.fill([mp(f["p"])] + [mp(hh) for hh in f.get("holes", [])], col, 0.55)
    for f in doc["trees"]["areas"]:
        cv.fill([mp(f["p"])] + [mp(hh) for hh in f.get("holes", [])], (60, 120, 60), 0.75)
    for f in doc["water"]["areas"]:
        cv.fill([mp(f["p"])] + [mp(hh) for hh in f.get("holes", [])], (90, 150, 220), 1.0)
    for f in doc["water"]["lines"]:
        cv.line(mp(f["p"]), (90, 150, 220), max(1, int(f.get("w", 2) * scale / 2 + 0.5)))
    for f in doc["water"]["coast"]:
        cv.line(mp(f["p"]), (30, 70, 160), 1)
    for f in doc["parking"]:
        cv.fill([mp(f["p"])], (175, 175, 180), 0.9)
    for f in doc["track"]["runoff"]:
        cv.fill([mp(f["p"])] + [mp(hh) for hh in f.get("holes", [])], RUNOFF_COL.get(f["surface"], (180, 180, 180)), 0.9)
    for f in doc["roads"]:
        t = f.get("t")
        if t in MINOR_ROADS:
            cv.line(mp(f["p"]), (245, 245, 235), 1, 0.7)
        else:
            cv.line(mp(f["p"]), (255, 255, 250) if t != "raceway" else (80, 80, 85), 2)
    for f in doc["railways"]:
        cv.line(mp(f["p"]), (40, 40, 40), 1, dash=4)
    for f in doc["trees"]["rows"]:
        cv.line(mp(f["p"]), (40, 100, 40), 1)
    tp = decode_pts(doc["trees"]["points"])
    for p in tp:
        q = m(p)
        cv.dot(q[0], q[1], (40, 105, 45), 2)
    for f in doc["buildings"]:
        cv.fill([mp(f["p"])], (120, 105, 100), 1.0)
    for f in doc["track"]["pit_buildings"]:
        cv.fill([mp(f["p"])], (235, 140, 40), 1.0)
    for f in doc["grandstands"]:
        cv.fill([mp(f["p"])], (200, 60, 170), 1.0)
    for f in doc["track"]["barriers"]:
        cv.line(mp(f["p"]), (200, 40, 40), 1, 0.6)
    for f in doc["track"]["pit_lanes"]:
        cv.line(mp(f["p"]), (60, 60, 70), 2)
    tr = [m(p) for p in track["points"]] + [m(track["points"][0])]
    cv.line(tr, (255, 255, 255), max(2, int(track.get("width_m", 13) * scale / 2 + 0.5)) + 1)
    cv.line(tr, (40, 40, 45), max(2, int(track.get("width_m", 13) * scale / 2 + 0.5)))
    cv.line(tr, (235, 30, 70), 1)
    for f in doc["track"]["kerbs"]:
        cv.line(mp(f["p"]), (230, 30, 30), 1)
    for cr in doc["track"]["crossings"]:
        q = m((cr["x"], cr["y"]))
        cv.dot(q[0], q[1], (0, 230, 255), 4)
    for t in doc["track"]["timing"]:
        q = m((t["x"], t["y"]))
        cv.dot(q[0], q[1], (255, 220, 0), 4)
    q = m(track["points"][0])
    cv.dot(q[0], q[1], (255, 255, 255), 5)
    bt.write_png(path, w, h, cv.img)


# ---------------------------------------------------------------------------------------------

def count_summary(doc):
    t = doc["track"]
    return {
        "pit": len(t["pit_lanes"]), "pitb": len(t["pit_buildings"]), "kerb": len(t["kerbs"]),
        "runoff": len(t["runoff"]), "barr": len(t["barriers"]), "wid": len(t["widths"]),
        "cross": len(t["crossings"]), "brdg": len(t["track_bridges"]), "timing": len(t["timing"]),
        "bldg": len(doc["buildings"]), "stand": len(doc["grandstands"]), "park": len(doc["parking"]),
        "road": len(doc["roads"]), "rail": len(doc["railways"]),
        "water": len(doc["water"]["areas"]) + len(doc["water"]["lines"]) + len(doc["water"]["coast"]),
        "wood": len(doc["trees"]["areas"]), "trow": len(doc["trees"]["rows"]),
        "tree": len(doc["trees"]["points"]) // 2, "land": len(doc["landuse"]),
    }


def build_wide_section(c, track, doc, files):
    """The "wide" section (build_wide.py) for circuits with wide_m in circuits.json."""
    import build_wide
    with open(files[0], encoding="utf-8") as f:
        osm = json.load(f)
    with open(files[1], encoding="utf-8") as f:
        rel = json.load(f)
    dem = Dem(files[2])
    ref = doc["elevation"]["start_line_m"]
    wide = build_wide.build_wide(c, track, doc, osm, rel, dem, ref, sys.modules[__name__])
    wide["source"] = {"osm_date": osm.get("osm3s", {}).get("timestamp_osm_base", osm.get("fetched")),
                      "dem": dem.source, "dem_fetched": dem.g.get("fetched")}
    return wide


def main():
    with open(os.path.join(HERE, "circuits.json"), encoding="utf-8") as f:
        cfg = json.load(f)
    # Per-circuit overrides (tools/circuits/wide/<id>.json, e.g. {"wide_m": 5000}): lets circuits be
    # tuned in parallel without everyone editing circuits.json.
    for _c in cfg["circuits"]:
        _o = os.path.join(HERE, "wide", _c["id"] + ".json")
        if os.path.exists(_o):
            with open(_o, encoding="utf-8") as _f:
                _c.update(json.load(_f))
    only = set(sys.argv[1:])
    os.makedirs(OUT_DIR, exist_ok=True)
    os.makedirs(PREVIEW, exist_ok=True)
    report = []
    total = 0
    for c in cfg["circuits"]:
        if only and c["id"] not in only:
            continue
        base = os.path.join(CACHE, c["id"])
        if not all(os.path.exists(base + ext) for ext in (".osm.json", ".rel.json", ".dem.json")):
            print("%-14s not fetched" % c["id"])
            continue
        with open(os.path.join(TRACKS, c["id"] + ".json"), encoding="utf-8") as f:
            track = json.load(f)
        doc, text, _, track_rel = build_one(c, track)
        if c.get("wide_m"):
            # "wide_cache": another circuit's wide download that covers this one too (the Nurburg GP
            # circuit lies inside the Nordschleife's).
            wbase = os.path.join(CACHE, c.get("wide_cache", c["id"]))
            wide_files = [wbase + ".wide" + ext for ext in (".osm.json", ".rel.json", ".dem.json")]
            if all(os.path.exists(p) for p in wide_files):
                doc["wide"] = build_wide_section(c, track, doc, wide_files)
                text = json.dumps(doc, ensure_ascii=False, separators=(",", ":"))
            else:
                print("%-14s wide surroundings not fetched (fetch_detail.py --wide-only)" % c["id"])
        out = os.path.join(OUT_DIR, c["id"] + ".json")
        with open(out, "w", encoding="utf-8") as f:
            f.write(text)
        size = os.path.getsize(out)
        total += size
        draw_preview(doc, track, os.path.join(PREVIEW, c["id"] + ".png"))
        cs = count_summary(doc)
        e = doc["elevation"]
        line = "%-14s %4d KB  track %5.1f m (%s)  area %5.1f..%5.1f m  " % (
            c["id"], size // 1024, e["track_max_m"] - e["track_min_m"], e["source"][-6:], e["min_m"], e["max_m"])
        line += " ".join("%s %d" % kv for kv in cs.items())
        if "trimmed" in doc:
            line += "  [trim minor %s major %s]" % (doc["trimmed"].get("minor_radius_m", "-"),
                                                    doc["trimmed"].get("major_radius_m", "-"))
        if doc.get("notes"):
            line += "  {" + "; ".join(doc["notes"]) + "}"
        print(line, flush=True)
        report.append(line)
    print("total %.1f MB" % (total / 1048576.0))


if __name__ == "__main__":
    main()

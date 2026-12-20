"""The "wide" section of a circuit detail file: the landscape far around the track, for circuits with
"wide_m" in circuits.json (the Nordschleife: 7 km), from the cache fetch_detail.py writes
(<id>.wide.osm.json, .wide.rel.json, .wide.dem.json). Coarser than the main file, so that the game can
show real hills, woods, meadows, villages and roads to the horizon at a modest file size:

  * elevation: a 60 m height grid (decimetres, relative to the start line, row-delta encoded) with the
    forest canopy taken out (the Copernicus DEM is a surface model: woods stand in it as raised blocks);
  * land: a 25 m raster of land classes, one run-length encoded string per row (south row first);
  * buildings: one oriented rectangle per building (centre, size, angle, height) plus a kind letter;
    the buildings the main file already has are left out;
  * roads and railways that the main file does not have (main roads beyond its area, smaller roads
    beyond its trimming radius), as dm-delta lines like the main file's.

Called by build_detail.py; the format is described in docs/CIRCUIT-DETAIL-FORMAT.md ("wide").
Map data (c) OpenStreetMap contributors (ODbL); heights produced using Copernicus WorldDEM-30.
"""
import math
import os

import build_tracks as bt

WIDE_GRID_STEP = 60.0
WIDE_LAND_CELL = 25.0
EPS_WIDE_LINE = 2.5
EPS_WIDE_RING = 4.0

# Land classes (one letter per raster cell).
LAND_CHARS = {
    ".": "unknown", "g": "grass", "m": "meadow", "f": "farmland", "r": "residential", "i": "industrial",
    "p": "paved", "s": "scrub", "w": "water", "k": "rock", "N": "forest (needle leaves)",
    "B": "forest (broad leaves)", "M": "forest (mixed leaves)", "F": "forest (leaves not tagged)", "d": "sand",
}
LANDUSE_CHAR = {
    "grass": "g", "greenery": "g", "village_green": "g", "grassland": "m", "meadow": "m", "park": "m",
    "garden": "m", "recreation_ground": "m", "golf_course": "m", "cemetery": "m", "pitch": "m", "orchard": "m",
    "greenfield": "m", "farmland": "f", "allotments": "f", "vineyard": "f", "plant_nursery": "f",
    "farmyard": "r", "residential": "r", "religious": "r", "education": "r", "school": "r",
    "industrial": "i", "commercial": "i", "retail": "i", "railway": "i", "construction": "i",
    "brownfield": "i", "quarry": "k", "bare_rock": "k", "scree": "k", "scrub": "s", "heath": "s",
    "wetland": "s", "sand": "d", "beach": "d", "parking": "p", "landfill": "i",
}
GREEN_SURFACES = ("grass", "dirt", "ground", "earth", "mud", "unpaved", "grass_paver")
BUILDING_KIND = {  # letter: what the game draws (house, apartments, industrial, farm, church, shed, castle)
    "house": "h", "detached": "h", "semidetached_house": "h", "terrace": "h", "bungalow": "h", "residential": "h",
    "apartments": "a", "hotel": "a", "dormitory": "a", "commercial": "a", "office": "a", "retail": "a",
    "school": "a", "public": "a", "civic": "a", "hospital": "a",
    "industrial": "i", "warehouse": "i", "manufacture": "i", "hangar": "i", "supermarket": "i",
    "farm": "f", "barn": "f", "farm_auxiliary": "f", "stable": "f", "cowshed": "f",
    "church": "c", "chapel": "c", "cathedral": "c",
    "garage": "g", "garages": "g", "shed": "g", "hut": "g", "carport": "g", "cabin": "g", "roof": "g",
    "castle": "k", "ruins": "k", "tower": "k",
}
MAIN_ROADS = ("motorway", "motorway_link", "trunk", "trunk_link", "primary", "primary_link", "secondary",
              "secondary_link")


def smoothstep(a, b, x):
    t = min(max((x - a) / (b - a), 0.0), 1.0)
    return t * t * (3 - 2 * t)


class Raster:
    """Land raster: cells of `cell` metres from (x0, y0), one-letter classes."""

    def __init__(self, rect, cell):
        self.x0, self.y0 = rect[0], rect[1]
        self.cell = cell
        self.w = int(math.ceil((rect[2] - rect[0]) / cell))
        self.h = int(math.ceil((rect[3] - rect[1]) / cell))
        self.v = bytearray(b"." * (self.w * self.h))

    def fill_rings(self, rings, ch):
        """Even-odd scanline fill at cell centres (outer ring plus holes)."""
        ys = [p[1] for r in rings for p in r]
        if not ys:
            return
        j0 = max(0, int(math.floor((min(ys) - self.y0) / self.cell)))
        j1 = min(self.h - 1, int(math.ceil((max(ys) - self.y0) / self.cell)))
        edges = []
        for r in rings:
            n = len(r)
            for i in range(n):
                a, b = r[i], r[(i + 1) % n]
                if a[1] != b[1]:
                    edges.append((a[0], a[1], b[0], b[1]))
        c = ord(ch)
        for j in range(j0, j1 + 1):
            cy = self.y0 + (j + 0.5) * self.cell
            xs = []
            for ax, ay, bx, by in edges:
                if (ay <= cy) != (by <= cy):
                    xs.append(ax + (cy - ay) / (by - ay) * (bx - ax))
            if len(xs) < 2:
                continue
            xs.sort()
            row = j * self.w
            for k in range(0, len(xs) - 1, 2):
                i0 = max(0, int(math.ceil((xs[k] - self.x0) / self.cell - 0.5)))
                i1 = min(self.w - 1, int(math.floor((xs[k + 1] - self.x0) / self.cell - 0.5)))
                for i in range(i0, i1 + 1):
                    self.v[row + i] = c

    def fill_line(self, pts, half, ch):
        c = ord(ch)
        for p in bt.resample(pts, self.cell * 0.5, False):
            r = max(half, self.cell * 0.5)
            i0 = int(math.floor((p[0] - r - self.x0) / self.cell))
            i1 = int(math.floor((p[0] + r - self.x0) / self.cell))
            j0 = int(math.floor((p[1] - r - self.y0) / self.cell))
            j1 = int(math.floor((p[1] + r - self.y0) / self.cell))
            for j in range(max(0, j0), min(self.h - 1, j1) + 1):
                for i in range(max(0, i0), min(self.w - 1, i1) + 1):
                    self.v[j * self.w + i] = c

    def at(self, x, y):
        i = int(math.floor((x - self.x0) / self.cell))
        j = int(math.floor((y - self.y0) / self.cell))
        if 0 <= i < self.w and 0 <= j < self.h:
            return chr(self.v[j * self.w + i])
        return "."

    def rle_rows(self):
        out = []
        for j in range(self.h):
            row = self.v[j * self.w:(j + 1) * self.w].decode("ascii")
            s, i = [], 0
            while i < len(row):
                k = i
                while k < len(row) and row[k] == row[i]:
                    k += 1
                n = k - i
                s.append((str(n) if n > 1 else "") + row[i])
                i = k
            out.append("".join(s))
        return out


def min_rect(ring):
    """Smallest oriented rectangle around a ring: centre, long side, short side, angle (degrees 0..180)."""
    pts = _hull(ring)
    best = None
    n = len(pts)
    for i in range(n):
        a, b = pts[i], pts[(i + 1) % n]
        dx, dy = b[0] - a[0], b[1] - a[1]
        ln = math.hypot(dx, dy)
        if ln < 1e-6:
            continue
        ux, uy = dx / ln, dy / ln
        us = [p[0] * ux + p[1] * uy for p in pts]
        vs = [-p[0] * uy + p[1] * ux for p in pts]
        area = (max(us) - min(us)) * (max(vs) - min(vs))
        if best is None or area < best[0]:
            cu, cv = (max(us) + min(us)) / 2, (max(vs) + min(vs)) / 2
            best = (area, (cu * ux - cv * uy, cu * uy + cv * ux), max(us) - min(us), max(vs) - min(vs),
                    math.degrees(math.atan2(uy, ux)))
    if best is None:
        return None
    _, c, lu, lv, ang = best
    if lv > lu:
        lu, lv = lv, lu
        ang += 90.0
    return c, lu, lv, ang % 180.0


def _hull(points):
    pts = sorted(set((round(p[0], 2), round(p[1], 2)) for p in points))
    if len(pts) < 3:
        return pts

    def cross(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])
    lower, upper = [], []
    for p in pts:
        while len(lower) >= 2 and cross(lower[-2], lower[-1], p) <= 0:
            lower.pop()
        lower.append(p)
    for p in reversed(pts):
        while len(upper) >= 2 and cross(upper[-2], upper[-1], p) <= 0:
            upper.pop()
        upper.append(p)
    return lower[:-1] + upper[:-1]


def build_wide(c, track, inner, osm, rel, dem, ref_h, helpers):
    """inner: the main detail document (already built); dem: a build_detail.Dem of the wide DEM;
    ref_h: the start line's height above sea level. helpers: build_detail's module (shared geometry)."""
    H = helpers
    lat0, lon0 = c["lat"], c["lon"]
    wide = float(c["wide_m"])
    tpts = [tuple(p) for p in track["points"]]
    xs = [p[0] for p in tpts]
    ys = [p[1] for p in tpts]
    rect = (min(xs) - wide, min(ys) - wide, max(xs) + wide, max(ys) + wide)
    rect = tuple(round(v / WIDE_GRID_STEP) * WIDE_GRID_STEP for v in rect)
    inner_rect = tuple(inner["area"])
    major_r = inner.get("trimmed", {}).get("major_radius_m", H.MARGIN + 100)
    field = H.DistField(tpts, inner_rect, 25.0)

    # ---- Elements to rings and lines ----------------------------------------------------------
    areas = []   # (char or None, tags, rings)
    lines = []   # (tags, pts)
    buildings = []
    seen = set()
    for e in osm["elements"]:
        if (e["type"], e["id"]) in seen or e["type"] != "way" or "geometry" not in e:
            continue
        seen.add((e["type"], e["id"]))
        tags = e.get("tags", {})
        xy = [p for p in H.to_xy(e["geometry"], lat0, lon0) if p is not None]
        if len(xy) < 2:
            continue
        closed = len(xy) >= 4 and bt.dist(xy[0], xy[-1]) < 0.01
        if "building" in tags and closed:
            if tags.get("building") not in ("no", "construction_site"):
                buildings.append((tags, xy[:-1]))
            continue
        if closed and H.is_area(tags, closed):
            areas.append((tags, [xy[:-1]]))
        else:
            lines.append((tags, xy))
    for r in rel["elements"]:
        tags = r.get("tags", {})
        if tags.get("natural") in H.NOT_AREAS or "place" in tags or "building" in tags:
            continue
        outer, inner_p = [], []
        for m in r.get("members", []):
            if m.get("type") != "way" or "geometry" not in m:
                continue
            pieces = H.runs_of(H.to_xy(m["geometry"], lat0, lon0))
            (inner_p if m.get("role") == "inner" else outer).extend(pieces)
        rings_o, open_o = H.join_rings(outer)
        rings_i, open_i = H.join_rings(inner_p)
        if r.get("_clipped"):
            pieces = []
            for ln in open_o + open_i:
                pieces += H.clip_line(ln, rect)
            pieces = [p for p in pieces if H.on_edge(p[0], rect) and H.on_edge(p[-1], rect)]
            corners = rel.get("corner_areas", [])
            inside = [r["id"] in s for s in corners] if len(corners) == 4 else None
            if pieces and inside is not None:
                rings_o = rings_o + H.close_clipped(pieces, rect, inside)
            elif not pieces and inside and all(inside) and not rings_o:
                rings_o = [[(rect[0], rect[1]), (rect[2], rect[1]), (rect[2], rect[3]), (rect[0], rect[3])]]
        else:
            for leftover in open_o:
                if len(leftover) >= 3 and bt.dist(leftover[0], leftover[-1]) < 50:
                    rings_o.append(leftover)
        for ring in rings_o:
            hs = [h for h in rings_i if H.point_in_ring(h[0], ring)]
            areas.append((tags, [ring] + hs))

    def area_char(tags):
        if tags.get("natural") in ("wood",) or tags.get("landuse") == "forest" or tags.get("landcover") == "trees":
            # Untagged woods ("F") take the landscape file's mix in the game; "M" only for leaf_type=mixed.
            leaf = tags.get("leaf_type")
            return {"needleleaved": "N", "broadleaved": "B", "mixed": "M"}.get(leaf, "F")
        if tags.get("natural") == "water" or tags.get("landuse") in ("reservoir", "basin") or tags.get("water") or \
                tags.get("waterway") == "riverbank":
            return "w"
        lt = H.landuse_type(tags)
        # Oil and gas well pads (the Awali field round Sakhir) are bare ground, not works: left untagged.
        if lt == "industrial" and tags.get("industrial") in ("oil", "well", "wellsite", "gas"):
            return None
        # Grass and earth car parks (event parking round the circuits) are fields, not asphalt.
        if lt == "parking" and tags.get("surface") in GREEN_SURFACES:
            return "g"
        return LANDUSE_CHAR.get(lt) if lt else None

    # ---- Land raster ---------------------------------------------------------------------------
    land = Raster(rect, WIDE_LAND_CELL)
    # Villages without land-use polygons: building density over ~75 m.
    dens = {}
    for tags, ring in buildings:
        cx, cy = H.centroid(ring)
        k = (int((cx - rect[0]) // 75.0), int((cy - rect[1]) // 75.0))
        dens[k] = dens.get(k, 0.0) + H.area_abs(ring)
    for (i, j), a in dens.items():
        if a > 0.08 * 75.0 * 75.0:
            x, y = rect[0] + i * 75.0, rect[1] + j * 75.0
            land.fill_rings([[(x, y), (x + 75, y), (x + 75, y + 75), (x, y + 75)]], "r")
    order = []
    for tags, rings in areas:
        ch = area_char(tags)
        if ch:
            order.append((H.area_abs(rings[0]), ch, rings))
    # Land use largest first (smaller polygons on top), then woods, then water.
    rank = lambda ch: 2 if ch == "w" else 1 if ch in "NBMF" else 0
    order.sort(key=lambda t: (rank(t[1]), -t[0]))
    for _, ch, rings in order:
        land.fill_rings(rings, ch)
    for tags, pts in lines:
        if tags.get("waterway") in ("river", "canal"):
            # Only waterways at least 15 m wide (by their width tag) go into the 25 m raster: narrower ones
            # became 25-50 m pale bands down the valleys (wide rivers also have water areas of their own).
            w = H.num(tags.get("width")) or (12.0 if tags["waterway"] == "river" else 8.0)
            if w >= 15.0 and tags.get("tunnel") in (None, "no"):
                land.fill_line(pts, w * 0.5, "w")

    # ---- Heights: the DEM at grid points, canopy taken out -----------------------------------
    cols = int(round((rect[2] - rect[0]) / WIDE_GRID_STEP)) + 1
    rows = int(round((rect[3] - rect[1]) / WIDE_GRID_STEP)) + 1
    hv = []
    forest = []
    for r in range(rows):
        y = rect[1] + r * WIDE_GRID_STEP
        for cc in range(cols):
            x = rect[0] + cc * WIDE_GRID_STEP
            lat, lon = H.unproject(x, y, lat0, lon0)
            hv.append(dem.sample(lat, lon) - ref_h)
            forest.append(1 if land.at(x, y) in "NBMF" else 0)
    step = canopy_step(hv, forest, cols, rows)
    if step > 0.5:
        dist = chamfer(forest, cols, rows)
        for i in range(len(hv)):
            if forest[i]:
                hv[i] -= step * smoothstep(0.4, 1.6, dist[i])

    # ---- Buildings (not in the main file) ------------------------------------------------------
    have = set()
    for key in ("buildings", "grandstands"):
        for b in inner.get(key, []):
            ring = H.decode_pts(b["p"])
            cx, cy = H.centroid(ring)
            have.add((int(cx // 4), int(cy // 4)))
    for b in inner.get("track", {}).get("pit_buildings", []):
        ring = H.decode_pts(b["p"])
        cx, cy = H.centroid(ring)
        have.add((int(cx // 4), int(cy // 4)))

    def known(cx, cy):
        i, j = int(cx // 4), int(cy // 4)
        return any((i + a, j + b) in have for a in (-1, 0, 1) for b in (-1, 0, 1))

    rects = []
    for tags, ring in buildings:
        a = H.area_abs(ring)
        if a < 15.0:
            continue
        cx, cy = H.centroid(ring)
        if not (rect[0] <= cx <= rect[2] and rect[1] <= cy <= rect[3]) or known(cx, cy):
            continue
        mr = min_rect(ring)
        if not mr:
            continue
        (rx, ry), lu, lv, ang = mr
        h, _ = H.building_height(tags, a)
        kind = BUILDING_KIND.get(tags.get("building", "yes"))
        if not kind:
            kind = "h" if a < 250 else "f" if a < 900 else "i"
            if tags.get("historic") in ("castle", "ruins") or tags.get("castle_type"):
                kind = "k"
        rects.append((ry, rx, lu, lv, ang, h, kind))
    rects.sort()  # south to north: small deltas
    flat, kinds = [], []
    px = py = 0
    for ry, rx, lu, lv, ang, h, kind in rects:
        ix, iy = int(round(rx * 10)), int(round(ry * 10))
        flat += [ix - px, iy - py, int(round(lu * 10)), int(round(lv * 10)), int(round(ang)) % 180,
                 int(round(h * 10))]
        px, py = ix, iy
        kinds.append(kind)

    # ---- Roads and railways (not in the main file) --------------------------------------------
    def keep_point(p, main):
        inside = inner_rect[0] <= p[0] <= inner_rect[2] and inner_rect[1] <= p[1] <= inner_rect[3]
        if not inside:
            return True
        return False if main else field.at(p) > major_r + 20.0

    roads, rails = [], []
    for tags, pts in lines:
        hw, rw = tags.get("highway"), tags.get("railway")
        if not hw and not rw:
            continue
        if tags.get("tunnel") not in (None, "no"):
            continue
        main = bool(rw) or hw in MAIN_ROADS
        dense = bt.resample(pts, 10.0, False)
        run = []
        pieces = []
        for p in dense:
            if keep_point(p, main) and rect[0] <= p[0] <= rect[2] and rect[1] <= p[1] <= rect[3]:
                run.append(p)
            else:
                if len(run) >= 2:
                    pieces.append(run)
                run = []
        if len(run) >= 2:
            pieces.append(run)
        for piece in pieces:
            simp = bt.rdp(piece, EPS_WIDE_LINE)
            if len(simp) < 2 or sum(bt.dist(simp[i], simp[i + 1]) for i in range(len(simp) - 1)) < 30.0:
                continue
            props = {"t": hw or rw, "p": H.encode_pts(simp)}
            if tags.get("bridge") not in (None, "no"):
                props["bridge"] = 1
            (rails if rw else roads).append(props)

    out = {
        "area": [round(v, 1) for v in rect],
        "elevation": {"x0": rect[0], "y0": rect[1], "step": WIDE_GRID_STEP, "cols": cols, "rows": rows,
                      "encoding": "dm-row-delta", "canopy_removed_m": round(step, 1),
                      "h": H.encode_grid(hv, cols)},
        "land": {"x0": rect[0], "y0": rect[1], "cell": WIDE_LAND_CELL, "cols": land.w, "rows": land.h,
                 "classes": LAND_CHARS, "encoding": "rle", "rows_rle": land.rle_rows()},
        "buildings": {"encoding": "rect-dm", "fields": ["dx", "dy", "length", "width", "angle_deg", "height"],
                      "b": flat, "kinds": "".join(kinds),
                      "kind_letters": {"h": "house", "a": "apartments / offices / shops", "i": "industrial",
                                       "f": "farm", "c": "church", "g": "garage / shed", "k": "castle / tower"}},
        "roads": roads,
        "railways": rails,
    }
    return out


def canopy_step(hv, forest, cols, rows, K=2):
    """Median rise of the surface model from outside to inside the woods' edges (metres)."""
    rises = []
    for y in range(K, rows - K):
        for x in range(K, cols - K):
            if not forest[y * cols + x]:
                continue
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                ok = True
                for j in range(1, K + 1):
                    if not forest[(y + dy * j) * cols + x + dx * j] or forest[(y - dy * j) * cols + x - dx * j]:
                        ok = False
                        break
                if ok:
                    rises.append(hv[(y + dy * K) * cols + x + dx * K] - hv[(y - dy * K) * cols + x - dx * K])
    if len(rises) < 40:
        return 0.0
    rises.sort()
    return min(max(rises[len(rises) // 2], 0.0), 25.0)


def chamfer(mask, cols, rows):
    """Distance into the masked cells, in cells."""
    big = 1e6
    d = [big if m else 0.0 for m in mask]
    for y in range(rows):
        for x in range(cols):
            k = y * cols + x
            v = d[k]
            if x > 0:
                v = min(v, d[k - 1] + 1)
            if y > 0:
                v = min(v, d[k - cols] + 1)
                if x > 0:
                    v = min(v, d[k - cols - 1] + 1.4142)
                if x < cols - 1:
                    v = min(v, d[k - cols + 1] + 1.4142)
            d[k] = v
    for y in range(rows - 1, -1, -1):
        for x in range(cols - 1, -1, -1):
            k = y * cols + x
            v = d[k]
            if x < cols - 1:
                v = min(v, d[k + 1] + 1)
            if y < rows - 1:
                v = min(v, d[k + cols] + 1)
                if x < cols - 1:
                    v = min(v, d[k + cols + 1] + 1.4142)
                if x > 0:
                    v = min(v, d[k + cols - 1] + 1.4142)
            d[k] = v
    return d

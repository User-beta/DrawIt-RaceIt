"""Downloads the real-world detail around each built-in circuit and caches it in cache/detail/, so
that build_detail.py can turn it into data/tracks/world/detail/<id>.json without any network.

Two open-data sources, read with the Python standard library only:

  * OpenStreetMap through the public Overpass API: buildings, grandstands, roads, railways, water,
    woods and trees, land use, barriers, run-off areas, pit lanes, kerbs and timing points within
    about 1.5 km of the track (the track comes from data/tracks/world/<id>.json, so run
    build_tracks.py first). Map data (c) OpenStreetMap contributors, ODbL.
  * Copernicus DEM GLO-30 (30 m) elevation, read straight from the Cloud-Optimised GeoTIFF tiles in
    the public AWS open-data bucket with HTTP range requests (only the 1024x1024 pixel blocks that
    cover the circuit are downloaded) and our own minimal TIFF reader. Where GLO-30 has no tile
    (Azerbaijan), GLO-90 (90 m) is used. Copernicus DEM (c) DLR e.V. 2010-2014 and (c) Airbus
    Defence and Space GmbH 2014-2018 provided under COPERNICUS by the European Union and ESA.

    py -3 -I tools/circuits/fetch_detail.py --all        fetch what is not cached yet (every circuit)
    py -3 -I tools/circuits/fetch_detail.py monza spa    fetch (again) only the given ids
    options: --osm-only, --dem-only, --wide-only, --endpoint <url>, --no-retry (no second pass for the
             circuits that failed), --help

Wide surroundings: a circuit with "wide_m" in circuits.json (the Nordschleife: 7000) also gets the
landscape out to that distance from the track (bounding box plus wide_m): heights, land use, woods,
water, buildings, main roads and railways, so the game can show real hills, forests and villages to the
horizon. build_detail.py turns it into the coarser "wide" section of the detail file. Fetched once and
cached like the rest (--wide-only fetches just that part).

Cache files (cache/ is not in git): detail/<id>.osm.json (ways and nodes), detail/<id>.rel.json
(multipolygon relations), detail/<id>.dem.json (the DEM pixels over the area); for wide circuits also
detail/<id>.wide.osm.json, .wide.rel.json and .wide.dem.json.
"""
import base64
import http.client
import itertools
import json
import math
import os
import struct
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
CACHE = os.path.join(HERE, "cache", "detail")
TRACKS = os.path.join(ROOT, "data", "tracks", "world")
R_EARTH = 6371008.8          # same sphere and projection as build_tracks.py
MARGIN = 1500.0              # metres of surroundings kept around the track
FETCH_MARGIN = 1800.0        # a little more is downloaded, so that clipping has data at the edge
USER_AGENT = "DrawIt-RaceIt-circuit-tools"
ENDPOINTS = [  # tried in turn when one is busy
    "https://maps.mail.ru/osm/tools/overpass/api/interpreter",
    "https://overpass-api.de/api/interpreter",
]
# A multipolygon with more member ways than this (a whole river, a big forest) is downloaded only
# inside the area; build_detail.py then closes the clipped rings along the area's edge.
BIG_RELATION = 600
REGION_NATURAL = ("peninsula", "cape", "isthmus", "archipelago", "mountain_range", "plateau", "valley",
                  "landform", "ridge", "hill", "massif", "island", "islet", "bay", "strait", "gulf", "sea", "ocean")
DEM_SOURCES = [
    ("Copernicus DEM GLO-30", 1, "https://copernicus-dem-30m.s3.amazonaws.com/"
     "Copernicus_DSM_COG_10_{tile}_DEM/Copernicus_DSM_COG_10_{tile}_DEM.tif"),
    ("Copernicus DEM GLO-90", 3, "https://copernicus-dem-90m.s3.amazonaws.com/"
     "Copernicus_DSM_COG_30_{tile}_DEM/Copernicus_DSM_COG_30_{tile}_DEM.tif"),
]


# ---------------------------------------------------------------------------------------------
# Area of a circuit

def unproject(x, y, lat0, lon0):
    lat = lat0 + math.degrees(y / R_EARTH)
    lon = lon0 + math.degrees(x / (R_EARTH * math.cos(math.radians(lat0))))
    return lat, lon


def load_track(cid):
    with open(os.path.join(TRACKS, cid + ".json"), encoding="utf-8") as f:
        return json.load(f)


def area_of(c, track, margin):
    """Local rectangle (x0, y0, x1, y1) in metres and the matching (south, west, north, east)."""
    xs = [p[0] for p in track["points"]] + [p[0] for p in track.get("pit", [])]
    ys = [p[1] for p in track["points"]] + [p[1] for p in track.get("pit", [])]
    x0, y0, x1, y1 = min(xs) - margin, min(ys) - margin, max(xs) + margin, max(ys) + margin
    s, w = unproject(x0, y0, c["lat"], c["lon"])
    n, e = unproject(x1, y1, c["lat"], c["lon"])
    return (x0, y0, x1, y1), (s, w, n, e)


# ---------------------------------------------------------------------------------------------
# Overpass

class OverpassTurn:
    """Only one process on this machine talks to the Overpass servers at a time (several circuits can
    be fetched in parallel by separate processes; they queue here). The lock is held for one request
    and released, so the queue moves round-robin. A lock left by a crashed process is freed by the OS."""

    def __enter__(self):
        import msvcrt
        os.makedirs(os.path.dirname(CACHE), exist_ok=True)
        self.f = open(os.path.join(os.path.dirname(CACHE), "overpass.lock"), "a+b")
        waited = False
        while True:
            try:
                self.f.seek(0)
                msvcrt.locking(self.f.fileno(), msvcrt.LK_NBLCK, 1)
                break
            except OSError:
                if not waited:
                    print("    waiting for our turn on the Overpass servers...", flush=True)
                    waited = True
                time.sleep(2)
        time.sleep(1.0)  # a short pause between requests from different processes
        return self

    def __exit__(self, *exc):
        import msvcrt
        try:
            self.f.seek(0)
            msvcrt.locking(self.f.fileno(), msvcrt.LK_UNLCK, 1)
        finally:
            self.f.close()


def post_overpass(query, endpoints):
    with OverpassTurn():
        return _post_overpass(query, endpoints)


def _post_overpass(query, endpoints):
    data = urllib.parse.urlencode({"data": query}).encode("utf-8")
    last = None
    for attempt in range(10):
        url = endpoints[attempt % len(endpoints)]
        req = urllib.request.Request(url, data=data, headers={"User-Agent": USER_AGENT})
        try:
            with urllib.request.urlopen(req, timeout=400) as r:
                result = json.loads(r.read().decode("utf-8"))
            if "elements" not in result:
                raise ValueError("no elements in the answer")
            if "remark" in result and "error" in result["remark"].lower():
                raise ValueError(result["remark"][:200])
            return result
        except (urllib.error.HTTPError, urllib.error.URLError, http.client.HTTPException, TimeoutError,
                ValueError, OSError) as e:
            last = e
            wait = min(300, 20 * 2 ** (attempt // len(endpoints)))  # back off, as the servers ask
            print("    %s: %s, retrying in %d s" % (url.split("/")[2], str(e)[:120], wait), flush=True)
            time.sleep(wait)
    raise RuntimeError("Overpass failed: %s" % last)


WAY_GROUPS = [
    # Split in three smaller requests: the public servers turn down big ones when they are busy.
    """way[highway];
  way[railway];
  way[waterway];
  way[barrier];
  way[raceway];
  way[kerb];
  way[sport=motor];""",
    """way[building];
  way["building:part"]["building:part"!="no"];""",
    """way[natural];
  way[landuse];
  way[landcover];
  way[leisure];
  way[amenity~"^(parking|grandstand)$"];
  way["area:highway"];
  way[man_made~"^(bridge|grandstand|embankment|pier|breakwater|groyne)$"];
  way[surface][area=yes];""",
]
NODE_GROUP = """node[natural=tree];
  node[raceway];
  node[sport=motor];
  node[name~"[Ss]ector|[Ss]ektor|[Tt]iming|[Ss]tart|[Ff]inish|[Zz]iel|[Ll]igne d.arriv"];"""


def ways_query(bbox, group, nodes):
    q = "[out:json][timeout:300][maxsize:268435456][bbox:%.6f,%.6f,%.6f,%.6f];\n(\n  %s\n);\nout geom;" % (bbox + (group,))
    if nodes:
        q += "\n(\n  %s\n);\nout;" % NODE_GROUP
    return q


REL_FILTER = '[type=multipolygon][~"^(building|landuse|natural|leisure|water|waterway|amenity|landcover|man_made|area:highway|raceway)$"~"."]'


def rel_list_query(bbox):
    return "[out:json][timeout:180][bbox:%.6f,%.6f,%.6f,%.6f];\nrel%s;\nout body;" % (bbox + (REL_FILTER,))


def rel_geom_query(ids, clip_bbox=None):
    out = "out geom;" if clip_bbox is None else "out geom(%.6f,%.6f,%.6f,%.6f);" % clip_bbox
    return "[out:json][timeout:300][maxsize:268435456];\nrel(id:%s);\n%s" % (",".join(str(i) for i in ids), out)


def corner_query(points):
    """Which multipolygon areas contain each corner of the area (to close clipped rings)."""
    parts = []
    for i, (lat, lon) in enumerate(points):
        parts.append("is_in(%.6f,%.6f)->.c%d;\n.c%d out ids;\nmake corner idx=\"%d\";\nout;" % (lat, lon, i, i, i))
    return "[out:json][timeout:300];\n" + "\n".join(parts)


# The wide surroundings: only what shapes the landscape seen from far away. The first groups cover the
# whole wide area; WIDE_NEAR_GROUPS (buildings and small roads, by far the biggest part in towns) only
# "wide_bld_m" around the track (default 3000 m: the game draws buildings up to ~2.6 km from the camera).
WIDE_WAY_GROUPS = [
    """way[highway~"^(motorway|motorway_link|trunk|trunk_link|primary|primary_link|secondary|secondary_link|tertiary|tertiary_link)$"];
  way[railway~"^(rail|light_rail|narrow_gauge|preserved)$"];
  way[waterway~"^(river|canal)$"];
  way[natural=coastline];""",
    """way[landuse];
  way[natural~"^(wood|scrub|heath|grassland|water|wetland|bare_rock|scree|sand|beach)$"];
  way[landcover];
  way[leisure~"^(park|golf_course|pitch|garden|recreation_ground|nature_reserve)$"];""",
]
WIDE_NEAR_GROUPS = [
    """way[highway~"^(unclassified|residential|living_street)$"];
  way[building];""",
]
WIDE_BLD_M = 3000.0


def fetch_osm(c, track, endpoints, margin=FETCH_MARGIN, keep_margin=MARGIN, groups=None, suffix="", near=None):
    """near: (groups, margin) fetched over a smaller area (the wide surroundings' buildings)."""
    (_, bbox) = area_of(c, track, margin)
    base = os.path.join(CACHE, c["id"] + suffix)
    t0 = time.time()
    ways = None
    groups = [(g, bbox) for g in (groups or WAY_GROUPS)]
    if near:
        nb = area_of(c, track, min(near[1], margin))[1]
        groups += [(g, nb) for g in near[0]]
    for i, (group, gbox) in enumerate(groups):
        if i:
            time.sleep(8)
        part = post_overpass(ways_query(gbox, group, i == 0 and not suffix), endpoints)
        if ways is None:
            ways = part
        else:
            ways["elements"] += part["elements"]
    print("%-14s %d ways and nodes (%.0f s)" % (c["id"], len(ways["elements"]), time.time() - t0), flush=True)
    time.sleep(8)
    lst = post_overpass(rel_list_query(bbox), endpoints)
    # Names of whole regions (a peninsula, a bay) are not land cover: not worth their download.
    rels = [e for e in lst["elements"] if e["type"] == "relation" and "place" not in e.get("tags", {}) and
            e.get("tags", {}).get("natural") not in REGION_NATURAL]
    small = [r["id"] for r in rels if sum(1 for m in r.get("members", []) if m["type"] == "way") <= BIG_RELATION]
    big = [r["id"] for r in rels if r["id"] not in small]
    geoms = []
    for chunk in range(0, len(small), 150):
        time.sleep(8)
        geoms += post_overpass(rel_geom_query(small[chunk:chunk + 150]), endpoints)["elements"]
    clipped = []
    corners = []
    if big:
        time.sleep(8)
        clipped = post_overpass(rel_geom_query(big, bbox), endpoints)["elements"]
        for r in clipped:
            r["_clipped"] = True
        s, w, n, e = area_of(c, track, keep_margin)[1]  # corners of the area build_detail.py keeps
        time.sleep(8)
        ans = post_overpass(corner_query([(s, w), (s, e), (n, e), (n, w)]), endpoints)["elements"]
        cur = []
        for el in ans:  # the area ids of corner i come before the "corner" marker with idx=i
            if el["type"] == "corner":
                corners.append([a - 3600000000 for a in cur if a > 3600000000])
                cur = []
            elif el["type"] == "area":
                cur.append(el["id"])
    print("%-14s %d multipolygons (%d big, clipped)" % (c["id"], len(geoms) + len(clipped), len(clipped)), flush=True)
    meta = {"fetched": time.strftime("%Y-%m-%d"), "bbox": bbox, "osm3s": ways.get("osm3s", {})}
    write_json(base + ".osm.json", dict(meta, elements=ways["elements"]))
    write_json(base + ".rel.json", dict(meta, elements=geoms + clipped, corner_areas=corners,
                                        corner_order="sw,se,ne,nw"))


def write_json(path, obj):
    tmp = path + ".part"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(obj, f, separators=(",", ":"))
    os.replace(tmp, path)


# ---------------------------------------------------------------------------------------------
# Minimal Cloud-Optimised GeoTIFF reader (tiled, deflate, float32, predictor 1/2/3)

def http_range(url, start, length):
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT,
                                               "Range": "bytes=%d-%d" % (start, start + length - 1)})
    last = None
    for attempt in range(6):
        try:
            with urllib.request.urlopen(req, timeout=120) as r:
                data = r.read()
            if len(data) < length and r.status == 206:
                raise ValueError("short read")
            return data[:length] if r.status == 200 else data
        except urllib.error.HTTPError as e:
            if e.code == 404:
                raise FileNotFoundError(url)
            last = e
        except (urllib.error.URLError, http.client.HTTPException, TimeoutError, ValueError, OSError) as e:
            last = e
        time.sleep(5 * (attempt + 1))
    raise RuntimeError("download failed: %s (%s)" % (url, last))


TIFF_TYPES = {1: (1, "B"), 2: (1, "c"), 3: (2, "H"), 4: (4, "I"), 5: (8, "II"), 11: (4, "f"), 12: (8, "d"),
              16: (8, "Q")}


class Cog:
    """The full-resolution image (first IFD) of a GeoTIFF read through range requests."""

    def __init__(self, url):
        self.url = url
        head = http_range(url, 0, 65536)
        bo = "<" if head[:2] == b"II" else ">"
        if struct.unpack(bo + "H", head[2:4])[0] != 42:
            raise ValueError("not a classic TIFF")
        off = struct.unpack(bo + "I", head[4:8])[0]
        n = struct.unpack(bo + "H", head[off:off + 2])[0]
        tags = {}
        for i in range(n):
            e = head[off + 2 + 12 * i: off + 14 + 12 * i]
            tag, typ, cnt = struct.unpack(bo + "HHI", e[:8])
            size, fmt = TIFF_TYPES[typ]
            nbytes = size * cnt
            if nbytes <= 4:
                raw = e[8:8 + nbytes]
            else:
                p = struct.unpack(bo + "I", e[8:12])[0]
                raw = head[p:p + nbytes] if p + nbytes <= len(head) else http_range(url, p, nbytes)
            tags[tag] = raw if typ == 2 else struct.unpack(bo + fmt * cnt, raw)
        self.bo = bo
        self.width, self.height = tags[256][0], tags[257][0]
        self.tw, self.th = tags[322][0], tags[323][0]
        self.offsets, self.counts = tags[324], tags[325]
        self.compression = tags.get(259, (1,))[0]
        self.predictor = tags.get(317, (1,))[0]
        if tags.get(258, (32,))[0] != 32 or tags.get(339, (3,))[0] != 3:
            raise ValueError("only float32 rasters are supported")
        if self.compression not in (1, 8, 32946):
            raise ValueError("unsupported compression %d" % self.compression)
        self.scale = tags[33550][:2]                      # degrees per pixel (lon, lat)
        self.tie = tags[33922][3:5]                      # lon, lat of the centre of pixel (0, 0)
        self.tiles_across = (self.width + self.tw - 1) // self.tw

    def tile(self, tx, ty):
        i = ty * self.tiles_across + tx
        raw = http_range(self.url, self.offsets[i], self.counts[i])
        if self.compression != 1:
            raw = zlib.decompress(raw)
        w, h = self.tw, self.th
        if self.predictor == 3:      # floating-point predictor: byte planes, then differences
            out = bytearray(len(raw))
            row = 4 * w
            for y in range(h):
                r = bytes(itertools.accumulate(raw[y * row:(y + 1) * row], lambda a, b: (a + b) & 255))
                planes = [r[0:w], r[w:2 * w], r[2 * w:3 * w], r[3 * w:4 * w]]   # most significant first
                o = out
                base = y * row
                o[base:base + row:4] = planes[3]
                o[base + 1:base + row:4] = planes[2]
                o[base + 2:base + row:4] = planes[1]
                o[base + 3:base + row:4] = planes[0]
            return struct.unpack("<%df" % (w * h), bytes(out))
        vals = list(struct.unpack(self.bo + "%df" % (w * h), raw))
        if self.predictor == 2:
            raise ValueError("integer predictor on float data is not supported")
        return vals


def tile_name(lat, lon):
    return "%s%02d_00_%s%03d_00" % ("N" if lat >= 0 else "S", abs(lat), "E" if lon >= 0 else "W", abs(lon))


def fetch_dem(c, track, margin=FETCH_MARGIN, suffix=""):
    (_, (s, w, n, e)) = area_of(c, track, margin)
    for name, arcsec, pattern in DEM_SOURCES:
        try:
            grid = read_dem(pattern, s, w, n, e)
        except FileNotFoundError as ex:
            print("%-14s no %s tile (%s)" % (c["id"], name, os.path.basename(str(ex))), flush=True)
            continue
        grid["source"] = name
        grid["url_pattern"] = pattern
        grid["fetched"] = time.strftime("%Y-%m-%d")
        write_json(os.path.join(CACHE, c["id"] + suffix + ".dem.json"), grid)
        print("%-14s %s %dx%d pixels, %.1f .. %.1f m" % (c["id"], name, grid["cols"], grid["rows"],
                                                          grid["min"], grid["max"]), flush=True)
        return
    raise RuntimeError("no elevation source covers %s" % c["id"])


def read_dem(pattern, s, w, n, e):
    """DEM pixels covering (s, w, n, e) on one regular grid (the tiles' own grid)."""
    lat_tiles = range(math.floor(s), math.floor(n) + 1)
    lon_tiles = range(math.floor(w), math.floor(e) + 1)
    cogs = {}
    for la in lat_tiles:
        for lo in lon_tiles:
            cogs[(la, lo)] = Cog(pattern.format(tile=tile_name(la, lo)))
    any_cog = next(iter(cogs.values()))
    dlon, dlat = any_cog.scale
    if any(abs(g.scale[0] - dlon) > 1e-12 or abs(g.scale[1] - dlat) > 1e-12 for g in cogs.values()):
        raise ValueError("tiles with different pixel sizes")
    # Global pixel index: column 0 at the west edge of the westmost tile, row 0 at the north edge of
    # the northmost tile (pixel centres sit on whole multiples of the pixel size from the corner).
    lon_ref = float(lon_tiles[0])
    lat_ref = float(lat_tiles[-1] + 1)
    c0 = int(math.floor((w - lon_ref) / dlon)) - 1
    c1 = int(math.ceil((e - lon_ref) / dlon)) + 1
    r0 = int(math.floor((lat_ref - n) / dlat)) - 1
    r1 = int(math.ceil((lat_ref - s) / dlat)) + 1
    cols, rows = c1 - c0 + 1, r1 - r0 + 1
    data = [None] * (cols * rows)
    blocks = {}
    for (la, lo), g in cogs.items():
        gc0 = int(round((g.tie[0] - lon_ref) / dlon))     # global column of the tile's pixel 0
        gr0 = int(round((lat_ref - g.tie[1]) / dlat))
        for r in range(rows):
            lr = r0 + r - gr0
            if not 0 <= lr < g.height:
                continue
            for cc in range(cols):
                lc = c0 + cc - gc0
                if not 0 <= lc < g.width:
                    continue
                key = (la, lo, lc // g.tw, lr // g.th)
                if key not in blocks:
                    blocks[key] = g.tile(lc // g.tw, lr // g.th)
                v = blocks[key][(lr % g.th) * g.tw + (lc % g.tw)]
                data[r * cols + cc] = v
    vals = [v for v in data if v is not None and v > -1000]
    lo_v = min(vals)
    data = [lo_v if (v is None or v <= -1000) else v for v in data]
    packed = base64.b64encode(zlib.compress(struct.pack("<%df" % len(data), *data), 9)).decode("ascii")
    return {"lat_first": lat_ref - r0 * dlat, "lon_first": lon_ref + c0 * dlon, "dlat": dlat, "dlon": dlon,
            "rows": rows, "cols": cols, "blocks_read": len(blocks), "min": round(min(data), 1),
            "max": round(max(data), 1), "encoding": "base64(zlib(float32 little-endian, row-major, north row first))",
            "data": packed}


# ---------------------------------------------------------------------------------------------

def main():
    with open(os.path.join(HERE, "circuits.json"), encoding="utf-8") as f:
        circuits = json.load(f)["circuits"]
        # Per-circuit overrides (tools/circuits/wide/<id>.json, e.g. {"wide_m": 5000}): lets circuits be
        # tuned in parallel without everyone editing circuits.json.
        for _c in circuits:
            _o = os.path.join(os.path.dirname(os.path.abspath(__file__)), "wide", _c["id"] + ".json")
            if os.path.exists(_o):
                with open(_o, encoding="utf-8") as _f:
                    _c.update(json.load(_f))
    args = sys.argv[1:]
    if any(a in ("-h", "--help", "/?") for a in args):
        # (Without this, an unknown option such as --help left no circuit id and fetched every circuit.)
        print(__doc__)
        return
    unknown = [a for a in args if a.startswith("-") and a not in ("--osm-only", "--dem-only", "--wide-only", "--endpoint", "--no-retry", "--all")]
    if unknown:
        print("unknown option(s): %s (see --help)" % " ".join(unknown))
        sys.exit(2)
    endpoints = ENDPOINTS
    if "--endpoint" in args:
        i = args.index("--endpoint")
        endpoints = [args[i + 1]]
        del args[i:i + 2]
    if not [a for a in args if not a.startswith("-")] and "--all" not in args:
        print("give circuit ids (or --all to fetch every circuit); see --help")
        sys.exit(2)
    wide_only = "--wide-only" in args
    do_osm = "--dem-only" not in args and not wide_only
    do_dem = "--osm-only" not in args and not wide_only
    only = {a for a in args if not a.startswith("--")}
    os.makedirs(CACHE, exist_ok=True)
    failed = []
    for c in circuits:
        if only and c["id"] not in only:
            continue
        if not os.path.exists(os.path.join(TRACKS, c["id"] + ".json")):
            failed.append(c["id"] + " (no track file)")
            continue
        track = load_track(c["id"])
        base = os.path.join(CACHE, c["id"])
        try:
            if do_dem and (only or not os.path.exists(base + ".dem.json")):
                fetch_dem(c, track)
            if do_osm and (only or not os.path.exists(base + ".rel.json")):
                fetch_osm(c, track, endpoints)
                time.sleep(10)  # be gentle with the public servers
            wide = c.get("wide_m")
            # "wide_cache": the wide surroundings come from another circuit's download (nothing to fetch).
            if wide and not c.get("wide_cache") and "--dem-only" not in args and "--osm-only" not in args:
                if only or not os.path.exists(base + ".wide.dem.json"):
                    fetch_dem(c, track, wide + 300.0, ".wide")
                if only or not os.path.exists(base + ".wide.rel.json"):
                    near = (WIDE_NEAR_GROUPS, float(c.get("wide_bld_m", WIDE_BLD_M)) + 300.0)
                    fetch_osm(c, track, endpoints, wide + 300.0, wide, WIDE_WAY_GROUPS, ".wide", near)
                    time.sleep(10)
        except Exception as e:  # network, server or data trouble: report and go on with the others
            print("%-14s SKIPPED: %s (run again later to retry)" % (c["id"], e), flush=True)
            failed.append(c["id"])
    if failed and "--no-retry" not in args:
        # One more pass later in the run: the public servers are often only busy for a while.
        print("Retrying in 5 minutes: " + ", ".join(failed), flush=True)
        time.sleep(300)
        retry = [f for f in failed if "(" not in f]  # not the ones without a track file
        if retry:
            import subprocess
            opts = [a for a in sys.argv[1:] if a.startswith("--") and a not in ("--endpoint", "--all")]
            sys.exit(subprocess.call([sys.executable, "-I", os.path.abspath(__file__), "--no-retry"] + opts + retry))
    if failed:
        print("Not fetched: " + ", ".join(failed), flush=True)
        sys.exit(1)


if __name__ == "__main__":
    main()

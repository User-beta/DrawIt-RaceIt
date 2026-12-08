"""Turns the cached OpenStreetMap data (see fetch_osm.py) into the game's built-in circuits:
data/tracks/world/<id>.json and data/tracks/world/index.json.

For each circuit it builds a graph of the racing ways, finds the loop whose length is closest to
the published lap length, orients it in the racing direction (one-way tags, else the known
direction), starts it at the start/finish line (beside the middle of the pit lane) and stores it
in metres. A contact sheet of all layouts is written to out/circuits/contact.png for checking.

    py -3 -I tools/circuits/build_tracks.py [id ...]

Map data (c) OpenStreetMap contributors, available under the Open Database Licence (ODbL).
"""
import json
import math
import re
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
CACHE = os.path.join(HERE, "cache")
OUT_DIR = os.path.join(ROOT, "data", "tracks", "world")
PREVIEW = os.path.join(ROOT, "out", "circuits")
R_EARTH = 6371008.8

# Names of pit lanes, entries and exits ("National Pit Straight" and "Ligne droite des stands" are
# straights of the circuit, not pit lanes).
# Karting tracks next to a circuit ("Virage du Karting" is a corner of Le Mans, so not just "kart").
KART_NAME = re.compile(r"^kart|kartbahn|kart(ing)? (track|circuit)|(piste|circuit) de karting")
START_NAME = re.compile(r"pit straight|start.?finish|start.?ziel|main straight|front straight|home straight|"
                        r"ligne droite des stands|rettifilo (di partenza|principale)|recta principal|"
                        r"reta principal|reta dos boxes|recta de meta")
PIT_NAME = re.compile(r"\bpit\b(?!\s*straight)|pitlane|pit-lane|\bbox(en)?\b|boxengasse|boxenausfahrt|"
                      r"boxeneinfahrt|(voie|sortie|entr[ée]e) des stands|corsia box")


# ---------------------------------------------------------------------------------------------
# Geometry helpers

def project(lat, lon, lat0, lon0):
    x = math.radians(lon - lon0) * R_EARTH * math.cos(math.radians(lat0))
    y = math.radians(lat - lat0) * R_EARTH
    return (x, y)


def dist(a, b):
    return math.hypot(a[0] - b[0], a[1] - b[1])


def poly_length(pts, closed=False):
    n = sum(dist(pts[i], pts[i + 1]) for i in range(len(pts) - 1))
    if closed and len(pts) > 1:
        n += dist(pts[-1], pts[0])
    return n


def signed_area(pts):
    s = 0.0
    for i in range(len(pts)):
        x0, y0 = pts[i]
        x1, y1 = pts[(i + 1) % len(pts)]
        s += x0 * y1 - x1 * y0
    return s * 0.5  # > 0: anticlockwise (x east, y north)


def resample(pts, step, closed=True):
    """Points every `step` metres along the polyline (closed loop by default)."""
    src = list(pts) + ([pts[0]] if closed else [])
    out = [src[0]]
    carry = 0.0
    for i in range(len(src) - 1):
        a, b = src[i], src[i + 1]
        seg = dist(a, b)
        if seg <= 0:
            continue
        t = step - carry
        while t <= seg:
            f = t / seg
            out.append((a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f))
            t += step
        carry = seg - (t - step)
    if closed and len(out) > 1 and dist(out[-1], out[0]) < step * 0.5:
        out.pop()
    return out


def rdp(pts, eps):
    """Ramer-Douglas-Peucker simplification of an open polyline (iterative)."""
    if len(pts) < 3:
        return list(pts)
    keep = [False] * len(pts)
    keep[0] = keep[-1] = True
    stack = [(0, len(pts) - 1)]
    while stack:
        i0, i1 = stack.pop()
        a, b = pts[i0], pts[i1]
        dx, dy = b[0] - a[0], b[1] - a[1]
        l2 = dx * dx + dy * dy
        best, bi = -1.0, -1
        for i in range(i0 + 1, i1):
            p = pts[i]
            if l2 == 0:
                d = dist(p, a)
            else:
                t = max(0.0, min(1.0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / l2))
                d = math.hypot(p[0] - (a[0] + dx * t), p[1] - (a[1] + dy * t))
            if d > best:
                best, bi = d, i
        if best > eps:
            keep[bi] = True
            stack.append((i0, bi))
            stack.append((bi, i1))
    return [p for p, k in zip(pts, keep) if k]


def nearest_index(pts, q):
    best, bi = 1e30, 0
    for i, p in enumerate(pts):
        d = (p[0] - q[0]) ** 2 + (p[1] - q[1]) ** 2
        if d < best:
            best, bi = d, i
    return bi, math.sqrt(best)


# ---------------------------------------------------------------------------------------------
# Graph of racing ways

def is_pit(tags):
    t = {k: str(v).lower() for k, v in tags.items()}
    if t.get("raceway") in ("pitlane", "pit_lane", "pit lane", "pit") or t.get("service") in ("pit_lane", "pitlane"):
        return True
    if "pit" in t.get("raceway", "") or "pit" in t.get("highway:raceway", ""):
        return True
    name = " ".join(t.get(k, "") for k in ("name", "name:en", "description"))
    return PIT_NAME.search(name) is not None


def is_excluded(tags):
    t = {k: str(v).lower() for k, v in tags.items()}
    if t.get("area") == "yes":
        return True
    if "karting" in t.get("sport", "") or KART_NAME.search(t.get("name", "")):
        return True
    if t.get("raceway") in ("drag_strip", "skid_pad", "paddock", "runoff", "escape", "access"):
        return True
    if t.get("highway") == "raceway" and t.get("raceway") in ("paddock",):
        return True
    return False


def oneway_of(tags):
    v = str(tags.get("oneway", "")).lower()
    if v in ("yes", "true", "1"):
        return 1
    if v == "-1":
        return -1
    return 0


class Graph:
    def __init__(self):
        self.adj = {}      # key -> list of edge ids
        self.edges = []    # (ka, kb, length, way_index, forward_sign)
        self.pos = {}

    def add_way(self, pts_keys, pts_xy, way_index, oneway):
        for i in range(len(pts_keys) - 1):
            ka, kb = pts_keys[i], pts_keys[i + 1]
            if ka == kb:
                continue
            self.pos[ka] = pts_xy[i]
            self.pos[kb] = pts_xy[i + 1]
            eid = len(self.edges)
            self.edges.append((ka, kb, dist(pts_xy[i], pts_xy[i + 1]), way_index, oneway))
            self.adj.setdefault(ka, []).append(eid)
            self.adj.setdefault(kb, []).append(eid)


def road_distance(g, a, b, cutoff):
    """Shortest distance from a to b along the graph, or infinity if longer than cutoff."""
    import heapq
    best = {a: 0.0}
    heap = [(0.0, a)]
    while heap:
        d, k = heapq.heappop(heap)
        if k == b:
            return d
        if d > best.get(k, math.inf) or d > cutoff:
            continue
        for eid in g.adj[k]:
            ka, kb, l, _, _ = g.edges[eid]
            o = kb if k == ka else ka
            nd = d + l
            if nd < best.get(o, math.inf):
                best[o] = nd
                heapq.heappush(heap, (nd, o))
    return math.inf


def bridge_gaps(g, max_gap):
    """Joins pairs of dead ends that are closer than max_gap metres. Returns how many were joined."""
    ends = [k for k, e in g.adj.items() if len(e) == 1]
    joined = set()
    count = 0
    pairs = []
    for i, a in enumerate(ends):
        for b in ends[i + 1:]:
            d = dist(g.pos[a], g.pos[b])
            # Two stubs of the same corner are close on the road too: only a real gap is far apart
            # along the road while near in a straight line.
            if d <= max_gap and road_distance(g, a, b, 300.0) > 300.0:
                pairs.append((d, a, b))
    for d, a, b in sorted(pairs):
        if a in joined or b in joined:
            continue
        eid = len(g.edges)
        g.edges.append((a, b, d, -1, 0))
        g.adj[a].append(eid)
        g.adj[b].append(eid)
        joined.update((a, b))
        count += 1
    return count


def contract(g):
    """Junction graph: links between nodes whose degree is not 2. Returns (junctions, links).
    A link is (ja, jb, [keys...], length, oneway_score) where oneway_score is the length that is
    one-way in the a->b direction minus the length one-way against it."""
    junction = {k for k, e in g.adj.items() if len(e) != 2}
    used = set()
    links = []

    def walk(start, eid):
        keys = [start]
        length = 0.0
        score = 0.0
        cur = start
        while True:
            used.add(eid)
            ka, kb, l, _, ow = g.edges[eid]
            nxt = kb if cur == ka else ka
            forward = 1 if cur == ka else -1
            length += l
            score += l * ow * forward
            keys.append(nxt)
            cur = nxt
            if cur in junction or cur == start:
                return keys, length, score
            e2 = [e for e in g.adj[cur] if e != eid]
            if not e2:
                return keys, length, score
            eid = e2[0]
            if eid in used:
                return keys, length, score

    for j in junction:
        for eid in g.adj[j]:
            if eid in used:
                continue
            keys, length, score = walk(j, eid)
            links.append((keys[0], keys[-1], keys, length, score))
    # Pure loops without any junction.
    for eid in range(len(g.edges)):
        if eid in used:
            continue
        start = g.edges[eid][0]
        keys, length, score = walk(start, eid)
        junction.add(start)
        links.append((keys[0], keys[-1], keys, length, score))
    return junction, links


def find_cycles(links, target, tolerance, limit=400000):
    """Simple cycles in the junction multigraph with length near target."""
    adj = {}
    for i, (a, b, _, _, _) in enumerate(links):
        adj.setdefault(a, []).append((i, b))
        if a != b:
            adj.setdefault(b, []).append((i, a))
    nodes = sorted(adj.keys(), key=lambda k: str(k))
    order = {k: i for i, k in enumerate(nodes)}
    max_len = target * (1 + tolerance)
    found = []
    steps = [0]
    for start in nodes:
        so = order[start]
        # Iterative DFS: (node, path_links, length, visited)
        stack = [(start, [], 0.0, {start})]
        while stack:
            steps[0] += 1
            if steps[0] > limit:
                return found, True
            node, path, length, visited = stack.pop()
            for li, other in adj[node]:
                if path and li == path[-1] and links[li][0] != links[li][1]:
                    continue
                if li in path:
                    continue
                nl = length + links[li][3]
                if nl > max_len:
                    continue
                if other == start:
                    if nl >= target * (1 - tolerance) and (len(path) == 0 or path[0] < li or len(path) >= 1):
                        found.append((path + [li], nl, start))
                    continue
                if other in visited or order[other] < so:
                    continue
                stack.append((other, path + [li], nl, visited | {other}))
    return found, False


def cycle_points(links, cycle, start, pos):
    keys = []
    node = start
    score = 0.0
    for li in cycle:
        a, b, lk, _, sc = links[li]
        if a == node:
            seq = lk
            score += sc
            node = b
        else:
            seq = list(reversed(lk))
            score -= sc
            node = a
        if keys:
            seq = seq[1:]
        keys.extend(seq)
    if len(keys) > 1 and keys[0] == keys[-1]:
        keys.pop()
    return [pos[k] for k in keys], score


# ---------------------------------------------------------------------------------------------

def is_racing_relation(tags):
    if tags.get("type") == "circuit" or tags.get("sport") == "motor" or tags.get("highway") == "raceway":
        return True
    return tags.get("route") in ("raceway", "racetrack", "motorsport")


def is_track_way(tags):
    """Ways that can be part of the racing loop (relation members are marked with _member)."""
    return tags.get("highway") == "raceway" or tags.get("leisure") == "track" or "_member" in tags


def load_elements(cid, lat0, lon0):
    with open(os.path.join(CACHE, cid + ".json"), encoding="utf-8") as f:
        data = json.load(f)
    ways = []
    for e in data.get("elements", []):
        if e["type"] == "way" and "geometry" in e:
            ways.append((e["id"], e.get("tags", {}), e["geometry"]))
    by_id = {w[0]: w for w in ways}
    for e in data.get("elements", []):
        if e["type"] != "relation" or not is_racing_relation(e.get("tags", {})):
            continue
        for m in e.get("members", []):
            if m.get("type") != "way" or "geometry" not in m:
                continue
            role = m.get("role", "").lower()
            if m["ref"] in by_id:
                tags = dict(by_id[m["ref"]][1])
            else:
                tags = {}
            tags["_member"] = e.get("tags", {}).get("name", "circuit")
            tags["_rels"] = tuple(tags.get("_rels", ())) + (e["id"],)
            if "pit" in role or "box" in role:
                tags["raceway"] = "pitlane"
            by_id[m["ref"]] = (m["ref"], tags, m["geometry"])
    out = []
    for wid, tags, geom in by_id.values():
        pts = [g for g in geom if g]
        keys = [(round(g["lat"] * 1e7), round(g["lon"] * 1e7)) for g in pts]
        xy = [project(g["lat"], g["lon"], lat0, lon0) for g in pts]
        out.append((wid, tags, keys, xy))
    return out


def chain_ways(ways):
    """Joins ways that continue one another (a pit lane is often split into entry, lane and exit)."""
    ends = {}
    for i, w in enumerate(ways):
        for k in (w[2][0], w[2][-1]):
            ends.setdefault(k, []).append(i)
    used = set()
    chains = []
    for i, w in enumerate(ways):
        if i in used:
            continue
        used.add(i)
        wid, tags, keys, xy = w[0], dict(w[1]), list(w[2]), list(w[3])
        for forward in (True, False):
            while True:
                k = keys[-1] if forward else keys[0]
                at = ends.get(k, [])
                nxt = [j for j in at if j not in used]
                if len(at) != 2 or len(nxt) != 1:
                    break
                j = nxt[0]
                used.add(j)
                wk, wxy = list(ways[j][2]), list(ways[j][3])
                if forward:
                    if wk[0] != k:
                        wk.reverse()
                        wxy.reverse()
                    keys, xy = keys + wk[1:], xy + wxy[1:]
                else:
                    if wk[-1] != k:
                        wk.reverse()
                        wxy.reverse()
                    keys, xy = wk[:-1] + keys, wxy[:-1] + xy
                if "_member" in ways[j][1]:
                    tags["_member"] = ways[j][1]["_member"]
        chains.append((wid, tags, keys, xy))
    return chains


def start_beside(dense, pit):
    """Start line beside a pit lane. The pit lane bypasses the stretch of track between its entry
    and its exit, and the start line is on that stretch (not on another part of the circuit that
    happens to run close by). Returns (index into dense, pit line in the racing direction)."""
    n = len(dense)
    i0, _ = nearest_index(dense, pit[0])
    i1, _ = nearest_index(dense, pit[-1])
    if (i1 - i0) % n > (i0 - i1) % n:
        pit = list(reversed(pit))
        i0, i1 = i1, i0
    # The start straight is where the track runs right beside the pit lane in the same direction.
    # (At a hairpin the pit lane may carry on past it; the road back out of the hairpin runs beside
    # the pit lane too, but the other way.) Take the middle of the longest such run.
    ps = resample(pit, 5.0, closed=False)
    pdirs = []
    for j in range(len(ps)):
        a, b = ps[max(0, j - 1)], ps[min(len(ps) - 1, j + 1)]
        l = math.hypot(b[0] - a[0], b[1] - a[1]) or 1.0
        pdirs.append(((b[0] - a[0]) / l, (b[1] - a[1]) / l))
    span = (i1 - i0) % n + 1
    runs, run = [], []
    for k in range(span):
        i = (i0 + k) % n
        a, b = dense[i], dense[(i + 1) % n]
        l = math.hypot(b[0] - a[0], b[1] - a[1]) or 1.0
        tdir = ((b[0] - a[0]) / l, (b[1] - a[1]) / l)
        j, d = nearest_index(ps, a)
        ok = d < 80 and tdir[0] * pdirs[j][0] + tdir[1] * pdirs[j][1] > 0.85
        if ok:
            run.append(i)
        elif run:
            runs.append(run)
            run = []
    if run:
        runs.append(run)
    if runs:
        longest = max(runs, key=len)
        return longest[len(longest) // 2], pit
    # Fallback: the point of that stretch nearest the middle of the pit lane.
    l = poly_length(pit)
    mid = resample(pit, max(1.0, l / 2.0), closed=False)
    m = mid[1] if len(mid) > 1 else pit[len(pit) // 2]
    best, best_d = i0, math.inf
    for k in range(span):
        i = (i0 + k) % n
        d = dist(dense[i], m)
        if d < best_d:
            best, best_d = i, d
    return best, pit


def build_one(c):
    lat0, lon0 = c["lat"], c["lon"]
    target = float(c["length_m"])
    ways = load_elements(c["id"], lat0, lon0)
    exclude = set(c.get("exclude_ways", []))
    main = [w for w in ways if w[0] not in exclude and is_track_way(w[1]) and not is_pit(w[1]) and not is_excluded(w[1])]
    pits = chain_ways([w for w in ways if is_pit(w[1]) and not is_excluded(w[1])])

    def search(subset):
        found, trunc, nb = None, False, 0
        g, links = Graph(), []
        for bridge in (False, True):
            g = Graph()
            for i, (wid, tags, keys, xy) in enumerate(subset):
                g.add_way(keys, xy, i, oneway_of(tags))
            if not g.edges:
                break
            if bridge:
                # Map data sometimes misses a short piece of the circuit: join loose ends that face
                # each other across a small gap, but only when no closed loop was found without it.
                nb = bridge_gaps(g, c.get("max_gap_m", 30.0))
                if not nb:
                    break
            _, links = contract(g)
            # One-way length of each link, to tell how much of a loop runs against one-way roads.
            ow_len = {}
            for ka, kb, l, _, ow in g.edges:
                if ow:
                    ow_len[(ka, kb)] = ow_len[(kb, ka)] = l
            link_ow = [sum(ow_len.get((k[i], k[i + 1]), 0.0) for i in range(len(k) - 1)) for (_, _, k, _, _) in links]
            for tol in (0.02, 0.05, 0.10):
                cycles, trunc = find_cycles(links, target, tol)
                for cyc, length, start in cycles:
                    # A loop near the right length can still be a wrong mix of layouts; the real one
                    # drives every one-way road the right way, so penalise metres driven against them.
                    node, signed = start, 0.0
                    for li in cyc:
                        a, b2, _, _, sc = links[li]
                        if a == node:
                            signed += sc
                            node = b2
                        else:
                            signed -= sc
                            node = a
                    against = (sum(link_ow[li] for li in cyc) - abs(signed)) / 2.0
                    err = abs(length - target) / target + against / length
                    if found is None or err < found[0]:
                        found = (err, cyc, length, start)
                if found:
                    break
            if found:
                break
        return found, g, links, nb, trunc

    def members(rid):
        return [w for w in main if rid in w[1].get("_rels", ())]

    if not main:
        return None, "no racing ways in the map data"
    how_loop = ""
    if "relation" in c:
        best, g, links, bridged, truncated = search(members(c["relation"]))
        how_loop = ", relation %d" % c["relation"]
    else:
        best, g, links, bridged, truncated = search(main)
        if best is None:
            # Circuits with many layouts: look inside each circuit relation on its own.
            rels = []
            for w in main:
                for rid in w[1].get("_rels", ()):
                    if rid not in rels:
                        rels.append(rid)
            for rid in rels:
                r = search(members(rid))
                if r[0] and (best is None or r[0][0] < best[0]):
                    best, g, links, bridged, truncated = r
                    how_loop = ", relation %d" % rid
    if not best:
        total = sum(l[3] for l in links)
        return None, "no loop near %.0f m (racing ways total %.0f m, %d links%s)" % (
            target, total, len(links), ", search truncated" if truncated else "")
    _, cyc, length, start = best
    err = abs(length - target) / target
    pts, ow_score = cycle_points(links, cyc, start, g.pos)

    # Racing direction.
    direction = c.get("direction", "cw")
    area = signed_area(pts)
    if abs(ow_score) > 0.15 * length:
        if ow_score < 0:
            pts.reverse()
        how = "one-way tags"
    elif direction in ("cw", "ccw"):
        want_ccw = direction == "ccw"
        if (area > 0) != want_ccw:
            pts.reverse()
        how = "known direction"
    else:
        how = "map order (no one-way tags)"
    area = signed_area(pts)
    measured = "ccw" if area > 0 else "cw"

    # Even spacing, then rotate so that the start/finish line is point 0.
    dense = resample(pts, 2.0)
    pit_line = None
    start_idx = None
    how_start = ""
    if "start" in c:
        q = project(c["start"][0], c["start"][1], lat0, lon0)
        start_idx, _ = nearest_index(dense, q)
        how_start = "given"
    if start_idx is None and pits:
        # The longest pit way that runs alongside the loop.
        cands = []
        for wid, tags, keys, xy in pits:
            l = poly_length(xy)
            if l < 120:
                continue
            mid = resample(xy, max(1.0, l / 2.0), closed=False)
            m = mid[1] if len(mid) > 1 else xy[len(xy) // 2]
            idx, d = nearest_index(dense, m)
            if d < 120:
                # Prefer the pit lane the circuit's own relation lists, then not a support-race one.
                listed = "_member" in tags
                support = any(w in str(tags.get("name", "")).lower() for w in ("support", "secondary", "f2", "f3"))
                cands.append((listed, not support, l, xy))
        if cands:
            cands.sort(key=lambda t: (not t[0], not t[1], -t[2]))
            start_idx, pit_line = start_beside(dense, cands[0][3])
            how_start = "pit lane"
    if start_idx is None:
        # No tagged pit lane: an unused way of pit-lane length running alongside the loop.
        used = set(cyc)
        cands = []
        for li, (a, b, keys, length_l, _) in enumerate(links):
            if li in used or length_l < 150 or length_l > 1300:
                continue
            xy = [g.pos[k] for k in keys]
            samp = resample(xy, 10.0, closed=False)
            ds = [nearest_index(dense, p)[1] for p in samp]
            if not ds:
                continue
            mean = sum(ds) / len(ds)
            if 5 <= mean <= 70 and max(ds) < 120:
                cands.append((length_l, xy))
        if cands:
            cands.sort(key=lambda t: -t[0])
            start_idx, pit_line = start_beside(dense, cands[0][1])
            how_start = "parallel way"
    if start_idx is None:
        # A road of the loop whose name says it is the start straight.
        cands = []
        for wid, tags, keys, xy in main:
            name = " ".join(str(tags.get(k, "")) for k in ("name", "name:en")).lower()
            if START_NAME.search(name):
                l = poly_length(xy)
                mid = resample(xy, max(1.0, l / 2.0), closed=False)
                m = mid[1] if len(mid) > 1 else xy[len(xy) // 2]
                idx, d = nearest_index(dense, m)
                if d < 15:
                    cands.append((l, idx))
        if cands:
            start_idx = max(cands)[1]
            how_start = "named start straight"
    if start_idx is None:
        # Middle of the longest nearly straight stretch.
        n = len(dense)
        heading = []
        for i in range(n):
            a, b = dense[i], dense[(i + 1) % n]
            heading.append(math.atan2(b[1] - a[1], b[0] - a[0]))
        best_run, best_mid, run = 0, 0, 0
        for i in range(2 * n):
            d = abs((heading[i % n] - heading[(i - 1) % n] + math.pi) % (2 * math.pi) - math.pi)
            run = run + 1 if d < math.radians(1.2) else 0
            if run > best_run:
                best_run, best_mid = run, (i - run // 2) % n
        start_idx = best_mid
        how_start = "longest straight"
    dense = dense[start_idx:] + dense[:start_idx]

    simple = rdp(dense + [dense[0]], 0.25)[:-1]
    track = {
        "format": "drawit-track",
        "version": 1,
        "id": c["id"],
        "name": c["name"],
        "country": c["country"],
        "group": c["group"],
        "source": "OpenStreetMap",
        "attribution": "Map data © OpenStreetMap contributors, ODbL",
        "length_m": round(poly_length(dense, True), 1),
        "official_length_m": c["length_m"],
        "direction": direction if direction == "figure8" else measured,
        "width_m": c.get("width_m", 13),
        "closed": True,
        "points": [[round(p[0], 1), round(p[1], 1)] for p in simple],
    }
    if "round" in c:
        track["round"] = c["round"]
    if pit_line is not None:
        pl = rdp(resample(pit_line, 2.0, closed=False), 0.25)
        track["pit"] = [[round(p[0], 1), round(p[1], 1)] for p in pl]
    info = "%5.1f%% off, %s, start: %s, %d points%s" % (err * 100, how, how_start, len(simple),
                                                          (", %d gap(s) bridged" % bridged if bridged else "") + how_loop)
    return track, info


# ---------------------------------------------------------------------------------------------
# Preview contact sheet (plain RGB PNG, drawn with our own tiny rasteriser)

def write_png(path, w, h, rgb):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgb[y * w * 3:(y + 1) * w * 3]

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b""))


def draw_sheet(tracks, path, cell=220, cols=6):
    rows = (len(tracks) + cols - 1) // cols
    w, h = cols * cell, rows * cell
    img = bytearray([18, 24, 40] * (w * h))

    def plot(x, y, col, r=1):
        for yy in range(int(y) - r + 1, int(y) + r):
            for xx in range(int(x) - r + 1, int(x) + r):
                if 0 <= xx < w and 0 <= yy < h:
                    i = (yy * w + xx) * 3
                    img[i:i + 3] = bytes(col)

    def line(a, b, col, r=1):
        n = int(max(abs(b[0] - a[0]), abs(b[1] - a[1]))) + 1
        for k in range(n + 1):
            t = k / n
            plot(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, col, r)

    for i, t in enumerate(tracks):
        cx, cy = (i % cols) * cell, (i // cols) * cell
        pts = t["points"]
        xs = [p[0] for p in pts]
        ys = [p[1] for p in pts]
        span = max(max(xs) - min(xs), max(ys) - min(ys)) or 1
        s = (cell - 30) / span
        ox = cx + (cell - (max(xs) - min(xs)) * s) / 2
        oy = cy + (cell - (max(ys) - min(ys)) * s) / 2

        def m(p):
            return (ox + (p[0] - min(xs)) * s, oy + (max(ys) - p[1]) * s)

        if "pit" in t:
            pp = t["pit"]
            for k in range(len(pp) - 1):
                line(m(pp[k]), m(pp[k + 1]), (90, 110, 150), 1)
        for k in range(len(pts)):
            line(m(pts[k]), m(pts[(k + 1) % len(pts)]), (182, 242, 58), 1)
        plot(*m(pts[0]), (255, 255, 255), 4)            # start / finish
        ahead, k = 0.0, 0
        while ahead < t["length_m"] * 0.04 and k < len(pts) - 1:
            ahead += dist(pts[k], pts[k + 1])
            k += 1
        plot(*m(pts[k]), (255, 93, 115), 3)              # direction: 4 % of a lap after the start
    write_png(path, w, h, img)


def main():
    with open(os.path.join(HERE, "circuits.json"), encoding="utf-8") as f:
        cfg = json.load(f)
    only = set(sys.argv[1:])
    os.makedirs(OUT_DIR, exist_ok=True)
    os.makedirs(PREVIEW, exist_ok=True)
    built = []
    failed = []
    for c in cfg["circuits"]:
        if only and c["id"] not in only:
            continue
        if not os.path.exists(os.path.join(CACHE, c["id"] + ".json")):
            failed.append((c["id"], "not fetched"))
            continue
        track, info = build_one(c)
        if track is None:
            failed.append((c["id"], info))
            print("%-14s FAILED: %s" % (c["id"], info))
            continue
        with open(os.path.join(OUT_DIR, c["id"] + ".json"), "w", encoding="utf-8") as f:
            json.dump(track, f, ensure_ascii=False, separators=(",", ":"))
        built.append(track)
        print("%-14s %7.0f m (official %5d)  %s" % (c["id"], track["length_m"], c["length_m"], info))

    if not only:
        index = {
            "format": "drawit-track-index",
            "version": 1,
            "attribution": "Circuit layouts: map data © OpenStreetMap contributors, available under the Open Database Licence (ODbL)",
            "groups": cfg["groups"],
            "tracks": [t["id"] for t in built],
        }
        with open(os.path.join(OUT_DIR, "index.json"), "w", encoding="utf-8") as f:
            json.dump(index, f, ensure_ascii=False, indent=1)
    if built:
        draw_sheet(built, os.path.join(PREVIEW, "contact.png" if not only else "contact-partial.png"))
    print("%d built, %d failed" % (len(built), len(failed)))
    for cid, why in failed:
        print("  %s: %s" % (cid, why))


if __name__ == "__main__":
    main()

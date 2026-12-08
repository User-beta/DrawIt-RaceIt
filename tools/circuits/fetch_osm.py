"""Downloads the OpenStreetMap data around each circuit in circuits.json (racing ways, race-track
lines and circuit route relations) through the public Overpass API, and caches it in cache/.

    py -3 tools/circuits/fetch_osm.py            fetch every circuit that is not cached yet
    py -3 tools/circuits/fetch_osm.py monza      fetch (again) only the given ids

Options: --endpoint <url> uses another Overpass server; --reverse works from the end of the list, so
that a second run on another server can share the work with a first one.

Map data (c) OpenStreetMap contributors, available under the Open Database Licence (ODbL).
"""
import http.client
import json
import os
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
CACHE = os.path.join(HERE, "cache")
ENDPOINTS = [
    "https://overpass-api.de/api/interpreter",
]
USER_AGENT = "DrawIt-RaceIt-circuit-tool/1.0"


def build_query(c):
    a = "around:%d,%.6f,%.6f" % (c["radius"], c["lat"], c["lon"])
    return """[out:json][timeout:180];
(
  way["highway"="raceway"](%(a)s);
  way["raceway"](%(a)s);
  way["leisure"="track"]["sport"~"motor|karting"](%(a)s);
  way["service"~"pit"](%(a)s);
  way["highway"]["name"~"[Pp]it ?[Ll]ane|[Pp]itlane|Boxengasse|[Vv]oie des stands|[Cc]orsia box"](%(a)s);
  relation["type"="circuit"](%(a)s);
  relation["sport"="motor"](%(a)s);
  relation["highway"="raceway"](%(a)s);
  relation["route"~"^(raceway|racetrack|motorsport)$"](%(a)s);
);
out geom;""" % {"a": a}


def fetch(query, endpoints):
    data = urllib.parse.urlencode({"data": query}).encode("utf-8")
    last = None
    for attempt in range(10):
        url = endpoints[attempt % len(endpoints)]
        req = urllib.request.Request(url, data=data, headers={"User-Agent": USER_AGENT})
        try:
            with urllib.request.urlopen(req, timeout=200) as r:
                result = json.loads(r.read().decode("utf-8"))
            if "elements" not in result:
                raise ValueError("no elements in the answer")
            return result
        except (urllib.error.HTTPError, urllib.error.URLError, http.client.HTTPException, TimeoutError,
                ValueError, OSError) as e:
            last = e
            wait = min(300, 15 * 2 ** attempt)  # exponential back-off, as the server asks
            print("    %s: %s, retrying in %d s" % (url.split("/")[2], e, wait), flush=True)
            time.sleep(wait)
    raise RuntimeError("Overpass failed: %s" % last)


def main():
    with open(os.path.join(HERE, "circuits.json"), encoding="utf-8") as f:
        circuits = json.load(f)["circuits"]
    args = sys.argv[1:]
    endpoints = ENDPOINTS
    if "--endpoint" in args:
        i = args.index("--endpoint")
        endpoints = [args[i + 1]]
        del args[i:i + 2]
    if "--reverse" in args:
        args.remove("--reverse")
        circuits = list(reversed(circuits))
    only = set(args)
    os.makedirs(CACHE, exist_ok=True)
    failed = []
    for c in circuits:
        path = os.path.join(CACHE, c["id"] + ".json")
        if only and c["id"] not in only:
            continue
        if not only and os.path.exists(path):
            continue
        print("%-14s fetching..." % c["id"], flush=True)
        try:
            result = fetch(build_query(c), endpoints)
        except RuntimeError as e:
            print("%-14s SKIPPED: %s (run again later to retry)" % (c["id"], e), flush=True)
            failed.append(c["id"])
            continue
        if not only and os.path.exists(path):
            continue  # the other run got there first
        tmp = path + ".part"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(result, f)
        os.replace(tmp, path)
        ways = [e for e in result.get("elements", []) if e["type"] == "way"]
        rels = [e for e in result.get("elements", []) if e["type"] == "relation"]
        print("%-14s %d ways, %d relations" % (c["id"], len(ways), len(rels)), flush=True)
        time.sleep(4)  # be gentle with the public servers
    if failed:
        print("Not fetched: " + ", ".join(failed), flush=True)
        sys.exit(1)


if __name__ == "__main__":
    main()

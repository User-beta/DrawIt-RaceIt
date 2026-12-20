# Circuit detail files (`data/tracks/world/detail/<id>.json`)

Real-world detail around each built-in circuit: elevation, the circuit's own features and its
surroundings. One file per circuit, in `data/tracks/world/detail/` (shipped with the game since the maps version);
its layout file is `data/tracks/world/<id>.json`.
Made by `tools/circuits/fetch_detail.py` (download and cache) and
`tools/circuits/build_detail.py` (cache to files, plus a preview per circuit in
`out/circuits/detail/<id>.png`). The game reads them with `game/track/circuit_detail.*` for the terrain
(`game/track/terrain.*`), the overpasses and underpasses of what crosses the track
(`game/track/track_structures.*`: the `bridge` / `tunnel` / `layer` tags of `roads`, `railways` and
`pit_lanes`, and `track_bridges` for the track's own crossings) and the scenery.

## Sources and credit

* OpenStreetMap (map data © OpenStreetMap contributors, ODbL 1.0), through the Overpass API.
* Copernicus DEM GLO-30, 30 m (GLO-90, 90 m, where GLO-30 has no tile: Baku). © DLR e.V.
  2010-2014 and © Airbus Defence and Space GmbH 2014-2018 provided under COPERNICUS by the
  European Union and ESA; all rights reserved. Free to use and redistribute with this credit; as the
  heights are adapted (resampled, filtered), the licence asks for it in the form "produced using
  Copernicus WorldDEM-30 © DLR e.V. ..." (WorldDEM-90 for Baku), which is what the files carry.

Every file carries an `attribution` string with both credits; the game must show it wherever it
shows the circuit's credits. Licence texts and links: `data/tracks/world/LICENSE.txt`. The game shows the credit on the
Circuits screen and in Settings > About.

## Frame and encodings

* Same local frame as the layout file: metres, x east, y north, origin at `frame.origin_lat` /
  `frame.origin_lon` (the circuit's entry in `tools/circuits/circuits.json`), projected with
  `x = rad(lon - lon0) * R * cos(lat0)`, `y = rad(lat - lat0) * R`, `R = 6371008.8`.
* `area` = `[x0, y0, x1, y1]`: the rectangle covered (the track's bounding box plus 1.5 km).
  Everything is clipped to it.
* Geometry (`"geometry_encoding": "dm-delta"`): every `p` (and every ring in `holes`) is a flat
  integer array in decimetres. The first pair is absolute, each following pair is the difference
  to the previous point: `[x0, y0, dx1, dy1, dx2, dy2, ...]` -> points `(x0, y0)`,
  `(x0 + dx1, y0 + dy1)`, ... divided by 10 to get metres. Polygon rings are not repeated at
  the end (the last point joins the first); orientation is not fixed. Lines are open polylines.
* Geometry was simplified with Douglas-Peucker (0.5 m for buildings, kerbs and barriers, 0.8 m
  for the rest) and rounded to 0.1 m.
* Optional properties are left out when unknown. Values such as `t` are the OpenStreetMap tag
  values (for example `t: "tertiary"` for a road, `t: "grass"` for land use).

## Top level

| key | meaning |
| --- | --- |
| `format`, `version` | `"drawit-circuit-detail"`, `1` |
| `id`, `name` | as in the layout file |
| `attribution` | credit text to show |
| `sources` | name, licence, link (and `doi` for the DEM) and data date of each source |
| `frame`, `area`, `geometry_encoding` | see above |
| `elevation` | heights, see below |
| `track` | the circuit's own features, see below |
| `buildings`, `grandstands`, `parking`, `roads`, `railways`, `water`, `trees`, `landuse` | surroundings, see below |
| `trimmed` | present when far-away features were dropped to keep the file small (`minor_radius_m`, `major_radius_m`, `trees_kept`) |
| `wide` | optional: the landscape far around the track (circuits with `wide_m` in `circuits.json`), see below |
| `notes` | remarks from the build (for example a start line tagged in OpenStreetMap that differs from the layout's) |

## `elevation`

All heights are metres **relative to the start line** (the height of track point 0 is 0).

| key | meaning |
| --- | --- |
| `source` | `Copernicus DEM GLO-30` or `Copernicus DEM GLO-90` |
| `start_line_m` | height of the start line above sea level (EGM2008 geoid) |
| `sea_level_m` | optional: the level of the sea beside the circuit on the same datum, for inland seas below the world's sea level (Baku: the Caspian, -28.0). The game puts the water at `sea_level_m - start_line_m` (0 when missing). Set by `sea_level_m` in the circuit's `tools/circuits/wide/<id>.json` |
| `grid` | `x0`, `y0` (the south-west sample, metres), `step` (30 m), `cols`, `rows`, `encoding: "dm-row-delta"`, `h` |
| `min_m`, `max_m` | range of the grid |
| `track_h` | height of every point of the layout file's `points` (same count and order) |
| `track_min_m`, `track_max_m` | range along the track |

The grid is the Copernicus surface model after a 90 m grey-scale opening (buildings, tree rows and
stands narrower than that are taken out). A circuit whose `tools/circuits/wide/<id>.json` has
`dem_open_m` (and optionally `dem_floor_m`, metres relative to the start line) gets a second, wider
opening of the grid near the track (full within 400 m, fading out by 800 m, only lowering the
ground; values below the floor are left alone so land beside water does not sink): Singapore uses
270 m and -3.5 m to take the malls and podiums round Marina Bay out of the flat reclaimed land. A note
says so.
| `pit_h` | height of every point of the layout file's `pit` line, if it has one |

`grid.h` has `cols * rows` integers, row by row from the south row (`y = y0`) to the north,
west to east within a row; sample `(c, r)` is at `(x0 + c * step, y0 + r * step)`. Values are
decimetres; the first value of each row is absolute and every other value is the difference to
the value west of it.

The DEM is a surface model: it measures the top of whatever covers the ground. The build removes
objects narrower than about 90 m (buildings, tree rows, grandstands) with a 3x3 grey-scale
opening, but forests remain as raised blocks (their canopy). The track heights are made robust
against this where the map shows something on or over the track (woods, tree rows, single trees,
buildings and grandstands within 18 m of the centre line, roads or bridges crossing over it,
tunnels): there, every 5 m the lowest of five samples across the track (up to 18 m from the
centre) is taken and an opening along the track (running minimum, then running maximum, over
200 m) removes bumps shorter than 200 m. On open track the centre-line height is used, so sharp
crests (the climb to turn 1 in Austin) are kept; the two are blended over about 100 m. Then a
55 m running median and a 35 m running mean smooth it, and steps steeper than 18% are spread over
more track (real circuits stay below about 17%; steeper steps are canopy or roof left-overs where
the cleaned and the centre heights meet). Expect an error of a few metres where the
track runs through long stretches of forest that the map does not show. Terrain code should treat the track heights
as the truth along the track and blend the grid into them.

## `track`

| key | contents |
| --- | --- |
| `start_line` | `s` (0), `x`, `y`, `source` (`"track file"`); `osm_s` / `osm_offset_m` when OpenStreetMap tags a start/finish point on the track (offset along the track from point 0, metres, negative = before) |
| `timing` | points tagged in OpenStreetMap on the track (within 15 m of the centre line, or half the width + 8 m if that is more; points on a karting track or pit lane further away are left out): `s`, `x`, `y`, `kind` (`start_finish`, `finish`, `sector`, `timing`, or the `raceway` tag value), `name` |
| `widths` | `[s0, s1, width_m]` ranges where the racing way has a `width` tag (`s1` may be larger than the lap length when the range wraps past the start line) |
| `track_bridges` | `s0`, `s1`, `t` (`bridge`, `tunnel` or `covered`) where the track itself is on a bridge or in a tunnel. Taken from the racing ways' own tags and from other ways on bridges or in tunnels that run along the track; such a way does not count when it touches the track at two places far apart (its span would be more than 1.5 times its length), when it is a footway, path, steps, cycleway or corridor in a tunnel (an underground walkway; on a bridge it can be the pavement of the road bridge the circuit uses), or when it is in a tunnel where a racing way runs (more than 10 % of its span): it passes under the track. Where the circuit itself goes underground its racing ways leave a gap that the tunnel's way fills (the Madring) |
| `crossings` | things that cross the track on another level: `s`, `x`, `y`, `kind` (`over` = passes over the track, `under` = passes under it), `what` (`road`, `railway`, `water`, `pit`, `bridge` = a bridge structure mapped as an area), `t` (its type) |
| `pit_lanes` | lines (`p`, `name`) of every pit lane, entry and exit in the map |
| `pit_buildings` | polygons (`p`, `h`, ...) of the buildings right beside the pit lane (pit garages, race control) |
| `kerbs` | lines of kerbs tagged in the map with at least half of their length within 8 m of the track edge (rarely mapped; `t` = the `kerb` tag: `sloped`, `rolled`, `raised`, ... or `kerb`). Street kerbs drawn as the outline of a garden, traffic island or fountain are left out |
| `runoff` | polygons next to the track (within 25 m of its edge) with `surface` (`gravel`, `sand`, `asphalt`, `concrete`, `grass`, `dirt`) |
| `barriers` | lines with `t` (`wall`, `fence`, `guard_rail`, `jersey_barrier`, `retaining_wall`, `hedge`, ...) and `h` (height) when tagged |

`s` is the distance along the track from the start line, in the racing direction, measured on
the layout's `points` (closed loop).

## Surroundings

| key | contents |
| --- | --- |
| `buildings` | polygons with `h` (height, metres), `hs` (where `h` comes from: `tag` = height tag, `levels` = levels x 3 m + roof, `parts` = tallest building part inside; absent = estimated from the kind and size), `t` (building kind, absent = unspecified), `roof` (roof shape), `name`; `holes` for courtyards |
| `grandstands` | as buildings (tagged grandstands, bleachers and stands) |
| `parking` | car park polygons, `t` = `surface`, `multi-storey`, ... (car parks with `surface` grass, dirt, ground, earth, mud, unpaved or grass_paver are `landuse` grass instead: event parking on fields) |
| `roads` | lines with `t` (highway type; `raceway` = racing ways that are not the loop: other layouts, karting, paddock roads), `w` (width), `lanes`, `bridge`/`tunnel` (1), `layer`, `surface` (paths) |
| `railways` | lines with `t` (`rail`, `light_rail`, `tram`, `subway`, ...), `bridge`, `tunnel`, `layer` |
| `water.areas` | polygons (lakes, rivers, basins, pools, sea areas) with `t` |
| `water.lines` | rivers, streams, canals, ditches with `t`, `w` (width, tagged or typical) and `tunnel` (culverts) |
| `water.coast` | coastline pieces; land is on the left, sea on the right (OpenStreetMap rule) |
| `trees.areas` | woods and forests, `t` = `wood`/`forest`, `leaf` (`broadleaved`, `needleleaved`, `mixed`) |
| `trees.rows` | tree rows (lines) |
| `trees.points` | single trees: one flat dm-delta array of all points |
| `landuse` | polygons with `t`: `grass`, `meadow`, `farmland`, `residential`, `industrial`, `commercial`, `retail`, `park`, `pitch`, `scrub`, `sand`, `bridge`, `paved`, ... (and a few lines such as piers) |

Polygons may overlap (a park over residential land, a building in a car park). Draw land use
first, then trees, water, car parks, run-off, roads, buildings.

## Size

Files are kept to about 350 KB (520 KB for the Nordschleife and Le Mans, plus the `wide` sections of the Nordschleife and the Nurburg GP circuit), about 11 MB for all 34. When a circuit has
more, the minor far-away features (small buildings, paths and service roads, small car parks
and land use, hedges and fences, tree rows and single trees) are kept only within
`trimmed.minor_radius_m` of the track; everything else is kept within 1.5 km. If that is still
too much (dense cities), buildings, car parks, land use and roads below secondary are also kept
only within `trimmed.major_radius_m`; main roads, railways, water and woods always reach 1.5 km.

## `wide` (wide surroundings)

Circuits with `wide_m` in `tools/circuits/circuits.json` (the Nordschleife: 7000) also carry the
landscape out to that distance around the track's bounding box, so that the game shows the real
hills, woods, meadows, villages and roads to the horizon. Fetched by `fetch_detail.py` (cache files
`<id>.wide.osm.json`, `.wide.rel.json`, `.wide.dem.json`; `--wide-only` fetches just them) and built by
`tools/circuits/build_wide.py` (called by `build_detail.py`). A circuit inside another one's wide
download names it with `wide_cache` instead of fetching its own (the Nurburg GP circuit: `wide_m`
4500 from the Nordschleife's cache). It is coarser than the rest of the file:

| key | contents |
| --- | --- |
| `area` | `[x0, y0, x1, y1]`: the rectangle covered (track bounding box plus `wide_m`, on the 60 m grid) |
| `elevation` | `x0`, `y0`, `step` (60 m), `cols`, `rows`, `encoding: "dm-row-delta"`, `h` (as `elevation.grid`), `canopy_removed_m` |
| `land` | `x0`, `y0`, `cell` (25 m), `cols`, `rows`, `classes`, `encoding: "rle"`, `rows_rle` |
| `buildings` | `encoding: "rect-dm"`, `fields`, `b`, `kinds`, `kind_letters` |
| `roads`, `railways` | lines as in the main part (`t`, `p`, `bridge`) |
| `source` | data dates |

* `elevation`: Copernicus heights relative to the start line, like `elevation.grid`, but with the
  forest canopy taken out: the median rise of the surface model from outside to inside the woods'
  edges (`canopy_removed_m`) is subtracted inside the woods, fading in over their first ~100 m. The
  game uses the 30 m grid near the track and hands over to this grid over the last 600 m of the 30 m
  grid's area.
* `land`: one land class per 25 m cell, one string per row from the south row to the north, west to
  east, run-length encoded (`"12M3m."` = 12 cells `M`, 3 cells `m`, 1 cell `.`). Classes: `.` unknown
  (no land use mapped: the game fills it from the circuit's landscape preset; also military land and oil
  or gas well pads, which are mostly bare), `g` grass (also car parks on grass or earth), `m` meadow
  (also parks, pitches, orchards), `f` farmland, `r` residential (also villages found from the density
  of buildings), `i` industrial / commercial, `p` paved, `s` scrub / heath, `w` water (also rivers and
  canals whose `width` tag is at least 15 m; narrower ones became 25-50 m bands in the 25 m cells),
  `k` rock / quarry, `d` sand, `N` / `B` / `M` / `F` forest of needle / broad / mixed leaves / no
  `leaf_type` tag (`F` woods take the landscape file's mix of species; files built before 2026-12-20
  used `M` for both). Land use is drawn largest first, then woods, then water.
* `buildings`: every building of the map not already in the main part, as an oriented rectangle: six
  integers per building in `b`: the centre as a difference to the previous centre (decimetres; the
  first is absolute), the long and short side (decimetres), the long side's angle (degrees, 0..179,
  counter-clockwise from east) and the height (decimetres; tagged or estimated as in `buildings`).
  `kinds` has one letter per building: `h` house, `a` apartments / offices / shops, `i` industrial,
  `f` farm, `c` church or chapel, `g` garage / shed, `k` castle / tower (Nurburg's keep). Sorted south
  to north. The game draws buildings to about 2.6 km (Scenery High); those 40 m and
  taller also to 7 km, so a city's towers stand on the horizon (Melbourne's CBD across Albert Park).
* `roads`, `railways`: what the main part does not have: main roads (secondary and up) and railways
  beyond its area, smaller roads beyond its trimming radius; simplified to 2.5 m; tunnels left out.

The Nordschleife's file is about 1.7 MB with this section, the Nurburg GP circuit's about 0.6 MB (the
rest of the file stays within the limits above). Map data credit and licences as for the rest of the file.

## Landscape files (`data/tracks/world/landscape/<id>.json`)

The regional look of a circuit, written by hand (no tool makes them): what the ground, the woods, the
buildings, the haze and the water look like there. Optional: a circuit without one keeps the built-in
look of its region (the landscape preset of `game/track/terrain.cpp`, `terrain_landscape_for`, and the
climate region of `game/track/scenery.cpp`). Every key is optional too: what a file leaves out keeps the
built-in value; unknown keys are ignored, bad values (not a number, not three numbers) are skipped. The
game reads the file with the detail file (`track_detail_load` -> `game/track/landscape.*`); the log
says `Landscape of <id>: <region>` (or why it could not read it).

A game built into `build/` (`tools/build.ps1`, debug or release) reads `data/` of the source tree, so an
edit to a landscape or detail file shows on the next start of the game without a rebuild. Packaged and
installed copies read the `data` folder next to the exe.

Colours are `[r, g, b]`, 0..255, sRGB.

```json
{ "region": "Eifel forest",
  "ground": { "grass": [51, 93, 23], "meadow": [50, 90, 21], "field": [57, 90, 21],
              "forest_floor": [45, 42, 19], "scrub": [56, 73, 21], "sand": [135, 112, 76],
              "rock": [85, 77, 66], "urban": [63, 81, 45], "untagged": "forest", "verge": "grass" },
  "trees": { "species": [ {"kind": "spruce", "share": 0.6}, {"kind": "beech", "share": 0.4} ],
             "density": 1.0, "height": 1.0, "clumped": true },
  "canopy": { "near": [58, 88, 44], "far": [40, 62, 30] },
  "buildings": { "walls": [[238, 236, 228], [226, 220, 204]], "roofs": [[74, 76, 84], [92, 90, 92]],
                 "offices": [[70, 84, 98]], "flat_roofs": [[120, 118, 112]],
                 "roof_style": "pitched", "pitched_share": 0.7, "height_scale": 1.0 },
  "haze": { "density": 0.00011, "color": [205, 222, 241] },
  "water": [31, 52, 59], "sky_tint": [255, 255, 255] }
```

| Key | Meaning |
|---|---|
| `region` | a short name (log and notes only) |
| `ground.<class>` | the average colour of that land seen from above, in full daylight before lighting (the textures times their tint). Classes: `grass` (lawns, verges, mapped grass), `meadow` (meadows, parks, pastures), `field` (farmland; wooded-hill presets add a few straw-yellow fields), `forest_floor` (the ground under woods), `scrub` (scrub, heath), `sand` (sand, beaches, desert), `rock` (rock, quarries, and steep slopes everywhere), `urban` (residential and industrial land). The game picks the textures' mix and a tint to give that colour: green colours keep the grass texture, dry, brown or grey ones get more earth and stones in the mix. A tint can at most triple the texture's light: very light colours on dark textures stop there. The values in the example above are the built-in Eifel colours (darker than one may expect: the textures are measured without light; compare with a screenshot) |
| `ground.untagged` | what land the maps leave untagged becomes: `forest` (woods on slopes and hills, meadows and fields between: the Eifel), `meadow` (meadows and fields, a few woods away from the track), `grass` (grass and meadows, some broadleaf woods far off), `scrub` (dry grass and scrub, some pines), `sand` (sand, a little scrub), `urban` (houses and yards, works, some grass). It also chooses the built-in look for the keys a file leaves out (e.g. `forest`: tall, close woods and copses on open land) |
| `ground.verge` | the track's own verges and grass run-off (also accepted as a top-level `verge`): `grass` or left out = the file's `grass` colour, drawn with the terrain's mix of grass, earth and stones so dry and tan colours show (the plain lawn when the file has no `grass`); `sand` (desert circuits: Sakhir); `paved` (concrete and asphalt run-off of street circuits: Baku, Jeddah, Las Vegas, Monaco, and Le Castellet's painted run-off); `gravel` |
| `trees.species` | the trees: `kind` and `share` (shares are normalised). Kinds and how they are drawn: `spruce`, `fir` (a little wider, darker), `cypress` (narrow dark column): conifer (cone) mesh; `pine`: its own mesh, a tall bare trunk under a broad, flattish crown (Scots, maritime, Aleppo and stone pines); `beech`, `oak` (broad, darker), `birch` (slim, light), `poplar` (tall, narrow), `plane`, `maple`, `olive` (small, grey-green), `eucalyptus` (tall, open, blue-grey): broadleaf mesh; `palm`; `scrub`, `cactus`: bush mesh. Also accepted: `larch`, `conifer` (-> spruce), `chestnut`, `lime`, `linden`, `ash`, `broadleaf` (-> oak), `acacia` (-> olive), `bush`, `shrub` (-> scrub). The conifers' share sets the woods' mix where the map has no leaf type (mapped needle or broad woods keep theirs, using the file's species of that kind) and the far canopy's darkness; palms appear among the scattered trees; `scrub` / `cactus` grow on scrub land and among the scattered trees on open land |
| `trees.density` | 0..3: how many trees grow in woods and on open land (1 = built in; woods are nearly full at 1) |
| `trees.height` | 0.3..2.5: the trees' size (1 = built in; the `forest` preset's woods are already 1.22 times taller) |
| `trees.clumped` | `true`: on open land trees stand in copses and hedgerows, not scattered (scattered trees on meadows read as savanna) |
| `canopy.near` | the average colour of the trees' leaves (all instanced trees; the species' tints stay on top) |
| `canopy.far` | the average colour of far woods (the canopy that rises where the instanced trees end); broadleaf stands are drawn a little lighter, needle stands darker |
| `buildings.walls` | up to 8 wall colours of houses, apartments, sheds and churches (offices: `offices`; works and garages keep theirs) |
| `buildings.roofs` | up to 8 colours of pitched roofs |
| `buildings.offices` | up to 8 wall colours of offices and of towers 40 m and taller (glass and concrete; left out: the built-in office colours) |
| `buildings.flat_roofs` | up to 8 colours of flat roofs (left out: greys) |
| `buildings.roof_style` | `pitched`: houses, small blocks, sheds and barns under pitched roofs (as in the Eifel); `flat`: none (unless the map tags a pitched roof; churches stay pitched); `mixed`: `pitched_share` of them pitched. The map's own `roof:shape` tags always win |
| `buildings.pitched_share` | 0..1, with `mixed` (alone it implies `mixed`) |
| `buildings.height_scale` | 0.3..4: height of buildings without a tagged height (6 m times this) |
| `haze.density` | fog per metre at the start line's height, thinner higher up (built in: 0.00018, wooded hills 0.00011; dusty or humid air 0.00025..0.0004) |
| `haze.color` | the colour the distance fades into: the sky at the horizon (built in [205, 222, 241]) |
| `water` | the colour of deep water under its reflections (built in [31, 52, 59]) |
| `sky_tint` | multiplies the sky's colours ([255, 255, 255] = as built in) |

Screenshots for checking a look (one game at a time; the window is hidden, `--frames` frames are drawn
and the last one is written):

```
build/release/DrawIt-RaceIt.exe --screen drive --track <id> --camera chase --start-s 1500 --render-test shot.png --frames 30 --user-dir <dir> --size 1280x720
build/release/DrawIt-RaceIt.exe --screen drive --track <id> --view s:1500 --view-dist 900 --view-pitch 20 --view-yaw 40 --render-test far.png --frames 30 --user-dir <dir> --size 1280x720
```

`--view s:<m>` looks at the point `m` metres along the lap from `--view-yaw` / `--view-pitch` (degrees)
and `--view-dist` (metres); `--view xy:<x>,<y>` looks at a point of the map (track space, metres).

# ApexDrawn: how it looks and what it does

For whoever plans and builds Phases 4b to 8. This is a reference only. See "Originality rules" in `docs/PLAN.md`. Nothing here is to be copied. It is a list of ideas and levels of detail to match in our own way.

Driving numbers are in a separate note: `APEXDRAWN-HANDLING.md`.

## 1. Overview

- ApexDrawn is a browser racing game (version label v4.0). You draw a closed loop on a dark grid, and the game turns it into a 3D circuit at once. Then you race it.
- The home page offers three main ways in: draw your car, draw your track, or just race.
- Around the core there is a lot more:
  - many modes, such as championship, daily time trial, online party, leagues, drag, oval and rally;
  - 143 real British circuits;
  - about 46 cars and a full car builder;
  - export of tracks to PC sims.
- It also has a shop with coins, passes and paid packs. Our game is free, so we skip all of that.
- It runs on PC and phone (landscape). It has keyboard, controller and steering wheel support.

## 2. Look

### 2.1 3D scene, general

- Clean, low-poly, flat-shaded 3D. It looks like a tidy toy world, not photo-real. It reads well at small sizes.
- One sun with soft shadows. A mild ambient light. Light distance fog. No heavy post effects.
- Glossy paint and reflections only on cars, mainly in the car show views.
- An "HD" option rebuilds the track with softer shading, sharper shadows and more scenery. It takes about 2 minutes.
- The Low and Lowest graphics settings drop shadows, the mirror and some scenery, and bring the horizon closer. Lowest runs at 30 fps. Lap times and physics are the same at every setting.
- Colours: a near-black charcoal with a blue-green tint for UI, board and boards; an amber accent; white text; red-and-white kerbs; cars in strong primary colours. **We must not use amber on dark teal.** Our palette is our own (PLAN.md).

### 2.2 Terrain and background

- The ground is a smooth, gently rolling heightfield. The grass is one green with soft, large-scale colour variation.
- Beyond the play area the land rises into a ring of low, faceted, hazy blue-green mountains. It is real terrain around the map, like a bowl, not a painted backdrop.
- The sky is a simple gradient, pale blue to white-grey haze, with a few soft clouds. Far hills fade into the haze.
- Time of day (Dawn, Day, Sunset, Night) and sky (Sunny, Clear, Cloudy, Overcast) are listed as options but marked "soon". Only daytime is seen in images.
- Circuit guides tag each real circuit's terrain as Flat, Rolling or Hilly.
- Landscapes in the editor: Countryside (default), Alpine, Desert, City, City by day, Forest, Snow.
  - Desert: orange-ochre sand, big rounded red-brown rocks, small dark shrubs, dry grass tufts. A green verge strip still runs between kerb and sand.
  - Snow: white-grey ground, snow-dusted conifers, snow-covered rock mounds.
  - Alpine, City, Forest: no images seen. Only the names are known.

### 2.3 Scenery

- Sparse. Most of the map is plain grass. Props are grouped near the track.
- Trees: low-poly conifers (stacked cones) and round broadleaf trees, in loose clusters on the verges. A thin scatter of dark conifers on far slopes.
- Small grey rocks and bush tufts scattered on the infield. A few small huts.
- Track-side buildings:
  - start gantry: two posts, a crossbeam, a big sign board and a start-light panel (five red lights);
  - race-control tower: a white box with a dark glass top floor and a mast;
  - pit building: a long white block with roll-up garage doors and a pit box sign;
  - pit wall with a thin debris fence;
  - grandstands with a white canopy and tiny multi-coloured block "people";
  - plain box buildings, tall light poles, brake boards ("200").
- Barriers: concrete walls (often with a red-and-white top), red-and-white tyre stacks, steel Armco, block TecPro, and black advertising boards (the most common).
- Kerbs: wide red-and-white blocks, sometimes with a green strip outside.
- Road: dark grey asphalt with fine noise, white edge lines, a full-width chequered start line. Skid marks build up.
- Run-off: sandy gravel bands, grey tarmac aprons, grass.
- Water: a Lake prop and a water level in the editor. No water is seen in main-game images.

### 2.4 Cars

- Rounded, chunky low-poly bodies with smooth shading. Slightly toy-like: big wheel arches, short overhangs.
- The default GT has a big rear wing, bonnet vents, square headlights and rear light bars.
- Race liveries are mostly plain gloss colours, some with a number roundel. Show cars have stripes, stickers and gold rims.
- Modest detail: dark tinted windows, simple rims, no interior except a driver head and arms on open cars.
- Many novelty cars (trolley, tractor, bus, sleigh, jet car).

### 2.5 HUD (from text only; no HUD image was found)

- Lap number and current time; Last, Best and "Possible" lap; S1, S2, S3 splits.
- Speed in km/h, gear, tyre %, DRS and slipstream signs.
- Position, gaps to other cars, a mirror.
- A mini-map that can switch to the whole circuit.
- "Times to beat" (record vs you) in the daily mode.
- Wrong-way warning. Reaction time in drag races.
- A pit stop box where you pick tyres while the crew works.
- On phones: on-screen pedals and buttons, with a layout you can move and resize.

### 2.6 Menus

- Headings in a bold, wide sans, often uppercase, with key words in the accent colour. Numbers and small labels in a monospace font.
- Dark rounded panels with thin borders.
- Home: a top bar (Home, All modes, Garage, Tracks, Shop, Rewards, Sign in, Inbox, Profile), a large hero image, then a grid of image cards. Each card is a 3D screenshot with a small tag and a title.
- A side menu in four groups: Play, Tracks, You, Help.
- Garage: a car carousel with arrows, a one-line description, colour swatches and a drive button.
- Pause: circuit name, length and corner count, a map, a fastest-laps board with filters, then Resume, Recover, Garage, Settings.

### 2.7 Editor (the drawing board)

- A top-down dark board with a two-level square grid (fine and coarse lines).
- The track shows as a dark grey ribbon with white edges, a dashed centre line and small direction arrows.
- Corners get numbered circles outside each bend. Sector ticks (S2, S3) have light-blue labels. The pit lane is a thick parallel lane with small garage dots. The start has a small chequered mark.
- A side panel with folding sections: Draw, Size & shape, Corners, Start & pits, DRS, Track edges, Crossings, Scenery & world, Display.
- A top bar with view toggles (Plan, 3D, Flyover, Shape land) and tools (Hills & jumps, Reverse, Share, HD, Export, zoom, fit).
- A graph strip under the board for road heights, road width and water level.

## 3. Functions by area

### 3.1 Track drawing

- A closed loop makes a circuit with tarmac, kerbs, barriers, start gantry and scenery.
- The drawing direction is the lap direction. Reverse flips it.
- A crossing becomes a bridge. Each crossing can be switched to a tunnel. Tunnels can also be placed anywhere (tap entry, then exit).
- An invalid loop shows an error with Undo, Draw again and Generate.
- Drawing styles: freehand; dots; draw in sections (each drag continues the last; each section has its own height); join up; controller drawing (trigger + stick).
- Generator styles: Grand Prix, Flowing, Technical, Street, Oval, Kart, Fast, Twisty, Hairpins.
- Trace an image: size, transparency, move, remove. The image never leaves the device.
- Dots mode: dot count, straight lines, straighten all, height per dot, multi-select, level all.
- Size and shape: length readout, kart toggle (down to 300 m, tight hairpins, tyre walls close in), width (default 12 m), width that varies round the lap with an even-width reset, terrain amount (flat to mountainous), corner smoothing.
- Per corner: banking angle, own run-off, bump kerbs (height, reach, colour, on every chicane).
- Run-off: Auto, Gravel, Tarmac or Grass per corner, plus a surface brush (8 m) with undo, redo and clear.
- Start and pits: start line movable (default where you began drawing); pit lane movable, garage count (default 8); pits can be hidden while editing.
- Sectors: three equal thirds by default, movable.
- DRS zones on long straights, Simple or Realistic.
- Track edges: kerb type (Raised, Flat, Painted) in 6 colour schemes; grass and gravel penalty (Forgiving, Normal, Harsh).
- Barriers: type (TecPro, Tyres, Armco, Concrete, none), distance (default 8.5 m, up to 30 m of open grass), height (Low, Standard, Tall), colour schemes, and different types painted along sections of either side. Jumps over barriers: solid or jump across.
- Scenery: landscape choice; props placed by tapping (Grandstand, Pit garages, Tower, Building, Trees, Billboard, Brake boards, Lake, Timing board, Corner sign, Flags), then turn, resize or remove.
- Terrain editor: raise or lower the land around the track in steps, with a spread of 5 or 9 dots, "same all along", flatten, undo; a 3D dot-grid view; start from rolling hills with a flat-to-hilly slider; water floods land below a level dragged on the graph; a road height graph to drag all the way round.
- Studio (new): pick a "look" for grandstands, barriers, gantry, pit and signs from sets. Its contents were not visible in the copy.
- Board tools: undo, redo, clear, reverse, share, export, zoom, pan, fit.
- Actions: View in 3D (drag to turn, pinch or scroll to zoom), Flyover, Save, Test drive, Race it.
- Save: name, save, save as new; the last 5 drawings kept on the device.
- Circuit card: lap record, length, corners, climb, race count, drivers, likes.

### 3.2 Driving and cameras

- Keys: W/S/A/D or arrows; Space handbrake; E/Q gears in manual; R recover; R twice restarts the lap; B look behind; C camera; H horn; N map; M sound; Esc pause. All rebindable.
- Controller: triggers for throttle and brake, stick steering, buttons for look back, handbrake, gears and pause. Analogue.
- Wheel: rotation 270 to 1080°, response curve, dead zone, invert, pedal calibration, a live axis monitor, force feedback (strength, road feel, minimum force, test).
- Phone: steering under the left thumb, pedals under the right; movable, resizable layout.
- Assists: automatic or manual gears; ABS on or off (off lets the rear lock to slide); traction control on or off.
- Cameras: chase, close, bonnet, each with distance, height and FOV. FOV widens with speed. Drag to look around, and the view swings back. Look behind. Spectators get TV cameras and next/previous car.
- Pit lane speed limiter: 60 km/h until the exit line.
- Pause settings: camera, engine sound, music, "let my music play", ghost lap, fullscreen, on-screen controls, gaps to other cars, km/h, graphics mode.
- End screens: grid after qualifying; results with a tyres column; race again; change track; share; watch the race.
- Replays: saved for 24 h, 5 kept; skip ±3 or ±10 s; speed 0.1× to 2×.

### 3.3 Race settings (single player)

- Sessions: practice, qualifying from the pit lane (5 to 20 min), race with grid start and lights. Grid slot random, front or back.
- AI cars 0 to 10, with an ability level. AI car choice: one make, random or custom.
- Laps 1, 3, 5 or 10, or a timed race (10 min to 3 h).
- Tyre choice, starting tyres, pit plan.
- Weather and time (marked "soon"): track wetness, rain level (up to storm, or changing), sky, time of day.
- Toggles: contact, slipstream, damage, tyre wear (off, normal, fast), flags, safety car, DRS, parked cars.

### 3.4 Modes

- Draw & drive: unlimited laps, sectors, ghost of your best lap.
- Quick race: 2 laps against 6 AI.
- Daily time trial: one circuit for all until midnight UTC, always the GT, rolling start, record ghost, top 100 board. Rally dailies use a fixed entry speed.
- Championship: preset cups or custom (2 to 10 circuits); laps 3, 5 or 10; 5, 7 or 9 opponents; AI pace Rookie, Club, Quick, Pro, Alien; points for the top ten plus 1 for fastest lap; medals per round and a trophy at the end. Kept on the device.
- Rally stage: A to B on tarmac, dirt or snow, drawn or generated; beat rival times one by one.
- Drag race: quarter mile side by side; five red lights, random delay to green; false start; reaction time to 0.001 s.
- Oval: 10 laps on a banked oval, stock car, from the back of a full field.
- Online party: 4-letter code, up to 30 players, join in progress, waiting list, spectate, guest names. Host options: race or tag games, same car or own pick, tuned or standard, contact or ghost, slipstream strength, damage, tyre wear, recover rule, who draws the circuit (host, or each player sends one and the host's game picks one at random), practice or race, laps or time, qualifying, grid order.
- Rooms browser, an always-open public room with a new circuit every hour, an hourly league race, and Tag Arena (teams hunt and run).
- Leagues (beta): live rounds on a calendar, sign-up, practice and qualifying windows, missed-round rules, champion title.
- Community: race, like and copy other players' tracks; a 3D track show.

### 3.5 Real circuits

- 143 British circuits: 52 race circuits and 91 kart tracks, 0.32 to 5.90 km.
- Traced from GPS, with elevation data. The scenery is generic, from the game's own kit.
- Each circuit page: map with start line, arrow and numbered corners; length; corners (left/right split); type; terrain; a short generated lap guide (turn 1, tightest corner, climb); per-car boards.

### 3.6 Cars, garage and car builder

- 4 free cars (GT, Formula, Kart, Hatchback). About 46 in total, each with a one-line description, top speed and sometimes mass.
- Each car has its own best lap and board on every circuit. Tuned cars race on separate boards.
- Garage: car, colour presets, drive, tune, modify, share.
- Car builder: pick a chassis (it sets wheels, size and handling), then shape the body from a ready shape, a traced photo or dots.
  - Simple mode: buttons for nose, tail, body, roof, width.
  - Detailed mode: move dots in side, top and slice views; smooth or straight; spread.
  - Cut scoops and vents (looks only).
  - Parts: wings, lights, mirrors, floors, end plates and more; move, turn, size, mirror pairs; metal finishes.
  - Wheels: preset rims or draw one spoke; rim and tyre size (looks only).
  - Paint: base coat with finish, brush, eraser, stripes, stickers, text.
  - Tuning: a performance index and part upgrades.
  - Photo mode: backdrops, camera angles, turntable.

### 3.7 Sharing, accounts and settings

- Share a track as a picture, link or text. Share cards for laps and results.
- Export a track to BeamNG and Assetto Corsa (paid after the first few). A 3D-printable model of a track or car.
- Free accounts with email; inbox, profile, followers, achievements, stats.
- Contact form with optional screenshot, replay and device details.
- Without an account you can play, but nothing is kept across devices.
- Graphics help if WebGL is off; a low-memory warning.

## 4. Numbers and limits

| Item | Value |
|---|---|
| Default track width | 12 m |
| Kart track minimum length | 300 m |
| Default dot count | 10 |
| Default barrier distance | 8.5 m (open grass: up to 30 m) |
| Default garages | 8 |
| Kerb and barrier colour schemes | 6 each |
| Bump kerb default | 18 cm high, 4.0 m reach |
| Run-off brush | 8 m |
| Terrain step | ±2 m; spread of 5 or 9 dots |
| Pit lane limit | 60 km/h |
| DRS | from lap 3; 1.0 s gap at the detection line |
| AI cars (race weekend) | 0 to 10 |
| Championship | 2 to 10 circuits; 5, 7 or 9 opponents; laps 3, 5, 10 |
| Points | 25-18-15-12-10-8-6-4-2-1, plus 1 for fastest lap in the top ten |
| Qualifying | 5, 10, 15 or 20 min |
| Timed race | 10 min to 3 h |
| Online party | up to 30 players; 4-letter code; guest name 3 to 16 characters |
| Replays | kept 24 h, 5 newest; speed 0.1× to 2× |
| Recent drawings | 5 |
| Real circuits | 143 (52 race, 91 kart), 0.32 to 5.90 km |
| Cars | about 46; 4 free |
| Wheel rotation | 270 to 1080° |
| HD build | about 2 min |
| Lowest graphics | 30 fps |

Not given anywhere: slider ranges for hills and smoothing, the banking limit, the maximum track length, and the maximum dot count.

## 5. What this means for DrawIt-RaceIt

Phase 3 (editor) is done: freehand and dots, undo, redo, clear, reverse, length, width, smoothing, kart mode, 7 generators, rally A to B, save and load, share codes. Phase 4 is done in 0.1.0.

### Phase 4: 3D + driving (done; small additions)

- [x] Chase, cockpit, TV and free cameras; HUD; pause menu; lap and sector timing; best-lap ghost; engine sound; quick race.
- [ ] Rework Standard handling to `APEXDRAWN-HANDLING.md` (already next on the list).
- [ ] Look-behind key; drag to look around, swinging back on release.
- [ ] FOV that opens up with speed (also in the handling note).
- [ ] Recover key, and restart the lap with a double press.
- [ ] HUD: a "possible" lap time (sum of best sectors), a wrong-way warning, and a mini-map toggle for the whole circuit.
- [ ] Pause menu: track length and corner count at the top.

### Phase 4b: LAN multiplayer

- [x] Planned: host and join, lobby, synced start lights, results, rematch, up to 8 players.
- [ ] Host options worth adding: contact on or ghost; recover any time or only when stuck; same car or own choice; laps or time; grid random or join order.
- [ ] "Everyone sends a track and one is picked at random": a nice idea for LAN play.
- [ ] Spectate ("just watch") and join a race in progress: later, if cheap.
- Skip: party codes over the internet, rooms browser, public hourly room, leagues, 30 players. They need a server (Phase 11 at the earliest).
- Skip for now: Tag modes. Maybe later as a fun extra.

### Phase 5: Track studio (the biggest list)

- [ ] Editor board clarity: numbered corner badges, direction arrows, sector ticks, a visible pit lane, a two-level grid, and a strip graph under the board for heights, width and water.
- [ ] Draw in sections with their own height; join up; controller drawing.
- [ ] More generator styles (Fast, Twisty, Hairpins) if ours lack them.
- [ ] Image trace (already in our Phase 5 list). Keep the image local.
- [ ] Width that varies round the lap, with an even-width reset.
- [ ] Per-corner banking and run-off; bump kerbs on chicanes.
- [ ] Run-off types (grass, gravel, tarmac) plus a paint brush with undo.
- [ ] Kerb types (raised, flat, painted) and colour schemes. Our own colours, and colour-blind safe ones (Phase 8).
- [ ] Barrier types (concrete, tyres, steel rail, block modules, none), distance, height, colours, and per-section painting.
- [ ] Crossings: bridge or tunnel per crossing; tunnels placed anywhere; barrier jump on or off.
- [ ] Start, pit lane (garage count), sectors and DRS zones, movable.
- [ ] Grass and gravel penalty (forgiving, normal, harsh).
- [ ] Terrain: heightfield with an amount (at least flat, rolling, hilly), a local brush, a road height graph, and water below a level. This matches the "lift and shift" plan. Ours goes further with the shift tools.
- [ ] Background: a far mountain ring made of real terrain, plus fog and a gradient sky. Matches our horizon plan.
- [ ] Landscapes: our 6 (Grassland, Forest, Desert, Snow, Coast, City) cover theirs. Add a mountain (Alpine-style) preset with a taller ring. Each needs ground colour, tree set, rock style, sky and fog colours, and a horizon shape.
- [ ] Props: start gantry with lights, control tower, pit building and garages, pit wall fence, grandstands with a crowd, light poles, brake boards, corner signs, flags, timing board, billboards (our own brand), plain buildings, trees, rocks, bushes, lakes. Place, turn, resize, remove.
- [ ] Scenery density: about the same as theirs or richer. Clustered trees, a light rock and bush scatter, a thin far forest. Instancing and distance fade.
- [ ] A "look" choice per prop group (like their Studio), but with our own designs.
- [ ] Graphics presets: Full, Low, Lowest. Same physics at every level. An optional high-quality bake like their HD can come later.
- [ ] 3D preview of the track from the editor, and a flyover.
- [ ] Circuit info card: length, corners (left/right), climb, best lap.
- Matching their look is mostly tidy, consistent low-poly props and clean colours, not complex shaders.

### Phase 6: Racing

- [ ] Race weekend: practice, qualifying from the pit lane, race; grid slot option; laps or timed.
- [ ] AI: our plan already has 0 to 20 cars. Use 5 named pace levels.
- [ ] Toggles: contact, slipstream, damage, tyre wear, flags, safety car, DRS.
- [ ] Pit lane speed limiter and a pit stop with tyre choice.
- [ ] Championship: preset cups and custom; points to the top ten plus fastest lap; medals and a trophy. Saved locally.
- [ ] Offline daily challenge (already planned, seeded by date), with a rolling start and a best-time ghost.
- [ ] Extra modes worth doing: drag race (lights, false start, reaction time), banked oval, rally stage against target times.
- [ ] Replays: save, skip, slow motion.
- [ ] Weather: they list it but have not built it. Our plan includes rain grip and visuals; that would put us ahead.
- Skip: world leaderboards, hourly leagues, public rooms (server needed).

### Phase 7: Cars and garage (waits for the user's car showcase)

- [ ] A garage with a carousel, a one-line description and specs per car, colour presets, and a drive button.
- [ ] A best lap per car per circuit, and separate boards for tuned cars.
- [ ] Car Builder ideas that fit our plan: a chassis sets the physics and the body is looks only; simple mode buttons; side, top and slice views; parts with mirror pairs; wheels; paint with stripes, stickers and a number.
- [ ] A simple photo mode (backdrop, angle, turntable).
- Skip: car market, coins for tuning parts, paid garage spaces, 3D printing, Car Pass.
- Our roster stays our own. Novelty cars are a fun idea but not needed.

### Phase 8: Controls and polish

- [ ] Full rebinding for keyboard, pad and wheel; a live axis monitor; wheel rotation, dead zone, curve and force feedback.
- [ ] Assists: manual or automatic gears, ABS, traction control (our Standard plan has them).
- [ ] Settings: km/h or mph, music and engine volume, ghost on or off, gaps on or off, fullscreen.
- [ ] Accessibility: they show no colour-blind, text-size or reduced-motion options. Our plan has them, so we can do better here.
- [ ] Phone-style on-screen controls with a movable layout: for the iPhone and Android phases.

### Deliberately skipped (whole game)

- Shop, coins, passes, packs, daily rewards, quests, sales and ads. Our game is free.
- Accounts, inbox, followers, profiles, achievements on a server.
- Online leagues, public rooms and world boards until Phase 11 (optional).
- Paid track export. Export to PC sims stays "maybe later" in our plan, and would be free.
- 3D print models.
- Their kart spin-off games.
- Their real British circuit set. We have our own 34 circuits from OpenStreetMap.
- Their brand look: amber on dark teal, their fonts, names and wording.

## 6. Gaps

- The editor, Studio, kit pages, 3D view and all in-game screens are drawn by script. Every big page in the copy is the same app shell, so the page text shows only labels and defaults. Slider ranges, Studio looks and kit contents are unknown.
- No images of the HUD, pause menu, garage screen, editor side panel, 3D editor views or the height graph. Their layout is known from labels only.
- No images of the Alpine, Forest or City landscapes, of water, or of sunset, night or rain.
- No handling numbers in the text, apart from car top speeds and masses. See `APEXDRAWN-HANDLING.md`.
- AI behaviour, damage, flags, safety car, tyre compounds and pit stop rules are only named, not explained. Weather is marked "soon".
- The car builder video was not watched (no video tool). Only its poster image was seen.
- The 52 achievements, pass rewards and quests are not listed in the static text.
- Online netcode is not described, and is out of scope.
- PLAN.md expected our own screenshots from the built-in browser. This note used the offline copy instead, so there are no screenshots of our own.

## 7. Method and originality note

- Source: the user's offline copy of the site (`C:\downloadedwebsites\apexdrawn`, saved with HTTrack). The live site was not contacted.
- Only what a visitor sees was studied: visible page text (with scripts, styles and tags removed by a small script) and about 25 images (home cards, hero images, a few circuit maps, the car builder poster).
- No `.js`, CSS, shader, JSON or cache files were read.
- Nothing was copied into the repo: no images, fonts, text passages or data. A few short labels are named only to describe a function.
- Our game keeps its own name, look, palette, fonts, wording, cars and tracks (see "Originality rules" in `docs/PLAN.md`).

## Live site check (2026-12-11, built-in browser, as a player)

- **Home:** big hero image of a race car on a wet track, "Draw a track" / "Build a car" buttons, Season pass strip with an advent-style daily door, Daily Time Trial card with time to beat, player count, prizes, leaderboard top 3. Top nav: Home, All modes, Garage, Tracks, Shop, Rewards, Sign in, Menu. Dark navy UI with amber/yellow accents.
- **Editor (Plan):** top toolbar: Plan, Tracks, Undo, Redo, Clear, Reverse, Hills & jumps, Hide pits, Share, HD toggle ("soft shade, sharper shadows, more scenery", about 2 minutes to build). Left panel with numbered sections: 1 Draw (Circuit / Rally stage; Saved / Real circuits / Community; Freehand / Dots; "Draw in sections"; generators Grand Prix, Flowing, Technical, Street, Oval, Kart; Trace an image), 2 Size & shape (length, width, terrain), 3 Corners, "More settings". Board: dark grid, track drawn as a grey ribbon with an amber start section, numbered corner markers, sector markers S1/S2, zoom/pan/fit controls. Right: Export, View in 3D, Save this track; big Test drive / Race it buttons. Bottom stats bar: length, corners, longest straight, max gradient, elevation change, tightest radius.
- **Hills & jumps:** bottom panel with a height profile along the lap (Heights / Width tabs), draggable dots, corner labels T1..Tn along the distance axis, Water button, Flat to Hilly slider, Level all.
- **3D view:** rolling hilly terrain under and around the whole track (the track follows it), distant mountain silhouettes on the horizon, scattered trees (dense rows at the edges), small buildings, grass with colour variation. Buttons: Back to drawing, Move, Flyover, Shape land, Drive it.
- **Shape land:** a grid of white height dots over the terrain; drag a dot up or down; -2 m, +2 m, Undo, Flatten; brush size slider (dots); "Adjusting dots" toggle. The track stays as drawn.
- **Test drive start:** car (red GT) in a pit box with a green "BOX" marking; pit garages with "PIT BOX" signs, control tower, start gantry with sponsor boards, barriers with ad boards, kerbs, cloudy sky, mountains. HUD: lap/last/best times and sectors top-left, rear-view mirror top-centre, big speed number + rev bar top-right, minimap right, key hints bottom-right. "PIT LANE - cross the line whenever you're ready".
- I clicked Clear by mistake once (the toolbar shifted); it only cleared the site's default demo loop, which the site also keeps under Recent drawings.
- **Pause menu (test drive):** Resume, Share your lap, Recover car, Back to the start, Garage (car picker: GT, Formula, Yaris, Kart, Rally Car, plus more), Camera, Ghost lap, Engine sound, Controls, Fullscreen, On-screen controls, Gaps to other cars, Speed units, Low performance mode, a Lowest-graphics hint, Back to the drawing board, Home. Left side: track name with length and corners, message log, minimap with distance to the line, fastest-laps table filtered Standard/Tuned and All cars/this car.
- **Driving it from the browser is not possible:** the game rejects scripted driving keys on purpose (anti-cheat), and the browser tool cannot hold a key.

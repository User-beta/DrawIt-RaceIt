# Release notes

## DrawIt-RaceIt 0.1.10

- All 34 real circuits now have their real surroundings and regional look: Zandvoort's dunes, Madrid, Le Mans and Le Castellet's Provence hills are done too.
- The grass and run-off beside the track take the region's colour: sand at Sakhir, paved run-off at Baku, Jeddah, Las Vegas, Monaco and Le Castellet.
- Woods look like the real ones (pines, broadleaf, palms), and city towers show from far away, e.g. Melbourne across Albert Park.
- Rivers and lakes look calmer; Baku's Caspian Sea sits at its real level.
- Fixed false tunnels at Baku and Monaco.
- Much faster loading at Montreal, Melbourne, Madrid, Mexico City and Shanghai.

## DrawIt-RaceIt 0.1.9

- What's new: after each update a small popup shows what the new version brought.
- Update log: every version and what it brought, from the title screen (click the version line) or Settings > About.
- 28 more real circuits now have their real surroundings for several kilometres around the track, and the look of their region: desert at Sakhir, Lusail and Abu Dhabi, forest at Spa, alpine hills at the Red Bull Ring, the city and the sea at Monaco, Baku, Singapore and Las Vegas, and more.
- Each circuit's regional look (ground, trees, buildings, roofs, haze, water) now comes from its own data file.
- Zandvoort, Madrid, Le Mans and Le Castellet follow in the next version.

## DrawIt-RaceIt 0.1.8

- Out lap: you start on the grid behind the line and the first lap is an untimed out lap. Timing starts when you first cross the line.
- New lap (Esc menu, N on the keyboard, X on a gamepad): puts you back a short way before the line, already moving, to start a fresh timed lap.
- Old ghost cars from the flat maps (0.1.7 and older) are no longer shown; your next best lap records a new one. Formula handling ghosts are kept apart from Standard ones.
- The Formula handling choice is hidden.

## DrawIt-RaceIt 0.1.7

- Real bridges: where a track crosses itself, the upper road is an open bridge on pillars with railings, not an earth bank. The Nordschleife's Breidscheid and Quiddelbacher Hoehe are open bridges too.
- Tunnels: a crossing can be a tunnel instead, with portals, walls, a ceiling and lights; it is darker inside and the camera stays under the roof.
- Monaco's tunnel is now a real tunnel.
- Editor: a Crossings panel (or click a crossing on the map) chooses bridge or tunnel and which road goes over. Saved in track files and share codes; older tracks load as before.
- A track can never have a flat crossing.

## DrawIt-RaceIt 0.1.6

- Keep 60 fps no longer makes the picture blurry for no reason: with VSync on, the game had counted the wait for the screen as work and lowered the 3D resolution all the time. Now it lowers it only when the graphics chip really can't keep up.
- The speed overlay (--perf-log) shows the wait for the screen separately.

## DrawIt-RaceIt 0.1.5

- Nordschleife: the trackside TV cameras now have a clear view of the road; trees no longer fill the whole picture.
- Nordschleife: calmer water in the distance, and Nurburg castle stands on a grassy hill top above the woods.
- Nurburg GP circuit: now also has its real wide surroundings.

## DrawIt-RaceIt 0.1.4

- Much faster: only what you can see is drawn, shadows are cheaper and maps load in under a second. The Nordschleife runs about twice as fast as in 0.1.3.
- New setting: Keep 60 fps, which briefly lowers the picture's resolution when the game can't keep up.
- Banked corners: real angles at Zandvoort (Hugenholtzbocht 18, final corner 18 degrees), the Nordschleife's Karussell and other circuits, and a gentle camber on every other corner. Banked corners can be taken faster.
- Editor: a Banking panel sets each corner's bank from 0 to 30 degrees; it is saved in track files and share codes. Share codes with banked corners need this version or newer.
- Nordschleife: real Eifel surroundings for 7 km around the track: wooded hills to the horizon, fields, villages and Nurburg castle on its hill.

## DrawIt-RaceIt 0.1.3

- Real hills: every built-in circuit now sits on its real terrain from elevation data, and the road climbs and drops like the real one (Spa about 100 m, the Nordschleife about 290 m). Drawn tracks get rolling hills (or choose Flat in the editor), and every map has distant mountains on the horizon.
- The ground is coloured by what is really there: meadows, fields, forest floor, towns, sand and rock.
- No more flat crossings: where a track crosses itself one part goes over on a bridge, and real roads, paths and railways cross the circuits on bridges or underpasses.
- Going off the road no longer makes a lap invalid; instead grass and gravel hold the car to 60 km/h.
- Work in progress: buildings, forests and other scenery are still being built and will improve in the next versions.
- Map data (c) OpenStreetMap contributors (ODbL); elevation produced using Copernicus WorldDEM-30 (c) DLR e.V. 2010-2014 and (c) Airbus Defence and Space GmbH 2014-2018, provided under COPERNICUS by the European Union and ESA.

## DrawIt-RaceIt 0.1.2

- New: draw a track and drive it. Press Drive in the track editor (or Enter) and you are on the grid in 3D within seconds. The real-world circuits can be driven too, and Quick race puts you on a freshly generated track.
- Three cars, all new and detailed: a single-seater for circuits, a kart for kart tracks and a rally car for rally stages, with eight colour schemes and race numbers.
- Standard handling is quick and arcade-like: steering costs no speed, the brakes never lock, the car never spins out, and the handbrake (Space) drifts. Hold the throttle through the start lights for a good launch. Grass and gravel slow you down hard.
- Formula handling (beta) is a more detailed model for those who want it, off by default. Automatic gears and the driving assists are in Settings > Driving.
- Keyboard and controller. Cameras: chase (it pulls back and widens with speed), cockpit and TV, and a free camera around the car while paused.
- Start lights, lap and sector times, a live gap to your best lap, track limits, and a see-through ghost of your best lap that is kept for next time.
- Engine sound made by the game itself, with tyre squeal and wind.
- Settings > Driving: handling, assists, starting camera and km/h or mph.
- Track editor fixes: undo after opening another track no longer saves over the wrong file, scribbles with too many crossings are refused, very far zoom stays fast, and a mouse drag released outside the window ends properly.

## DrawIt-RaceIt 0.0.4

- New: the track editor. Draw a circuit with your mouse or finger, move its dots, change length, width and smoothing, and switch between circuit, kart and rally stage.
- New: track generator with seven styles: grand prix, flowing, technical, street, oval, kart and rally stage.
- Save and open your own tracks, and share them as short codes.

## DrawIt-RaceIt 0.0.3

- New: the game updates itself. It checks for a new version when it starts (you can turn this off in Settings), shows what's new, downloads it and restarts as the new version.
- Settings > Updates has a working "Check for updates" button.
- Updates are signed and checked before they are installed; a damaged or changed download is never used.

## DrawIt-RaceIt 0.0.2

- New: Circuits. 34 real-world layouts to browse: the 24 venues of the 2027 world tour, the Nürburg GP circuit and Nordschleife, and eight classic European circuits.
- New: a Windows installer with Start menu and desktop shortcuts and an uninstaller that can keep your settings.
- The title screen makes room for the new Circuits menu on small windows.

## DrawIt-RaceIt 0.0.1

- First build: the game window, its own interface and settings.

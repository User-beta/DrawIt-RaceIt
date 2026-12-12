# ApexDrawn driving: measured behaviour and a spec for our Standard handling

For the developer who tunes **Standard** handling (see PLAN.md, update 2026-12-10).

**What this is.** Numbers measured from one screen recording of the user driving ApexDrawn, plus the user's key log. Only the picture on screen was used. ApexDrawn's code, files and network data were not opened, downloaded or inspected. The site was not visited. All the formulas in section 4 are ours. They are fitted to the measured numbers.

**Source run.** `Képernyőfelvétel 2026-12-10 194805.mp4` (2256x1420, 30 fps, 97 s) and `input-log-20261210-194636.csv`. It was a free run, not a scripted test. The car was above 200 km/h for almost all the time it was steering. The launch was the only time at lower speed, and it was on a straight.

## 1. Method

- **Frames.** A scratch decoder (Media Foundation) read every frame once. It saved three regions as raw bytes: a strip around the horizon, the car sprite, and the minimap. 27 % of the recorded frames repeat the previous frame, because the game delivered frames unevenly. So one sample is 33-66 ms, and every rate below is taken over 100-200 ms windows or averaged over many key presses.
- **Key-log alignment.** We use video time = log time + 8070 ms, as the lead found. Throttle lift and braking show in the speed digits 0-30 ms after the key. Steering shows in the minimap about 30 ms after the key. These agree, so the offset was kept. Its error is about ±30 ms, and it includes the display and capture delay.
- **Yaw (heading) from the minimap.** The minimap turns with the car: the car's heading is always up. So the minimap's rotation between frames is the car's heading change, already in degrees. Each frame pair was matched by a rigid fit (rotation about the car marker plus a shift): a coarse search on track edges, then a fine fit on grey levels. On straights the noise is about ±0.03° per frame. This is the main yaw sensor.
- **Yaw from the scenery.** For each frame we measured the height of the skyline in every column and matched it against the next frame. This gives the horizontal shift in pixels. The sky has almost no texture, and near trees and barriers add parallax. So this signal is noisy, and we used it only for the camera lag and the field of view (FOV).
- **FOV.** Scenery shift in pixels divided by minimap rotation in degrees gives pixels per degree, which gives the focal length. We used three ways: sums over whole corners, short windows, and a fit of the projection with the rotation fixed from the minimap. They disagree by ±15 %. See the table.
- **Sliding.** The minimap fit also gives how far the map moved (the car's travel) in the car's own frame. The angle between travel and heading is the body slip angle. The exact pivot point inside the marker is not known. A 5 px error in it adds a slip error of about 2°, so we compare cases (normal steering vs handbrake) rather than quoting absolute slip.
- **Camera.** We tracked the car sprite (the yellow body): its size, position and jitter. We compared the scenery rotation with the minimap rotation in time.
- **Off-road and walls.** We checked for grass-coloured pixels around and under the car, and for speed drops that the keys do not explain.

## 2. Measured numbers

Confidence: **H** high, **M** medium, **L** low.

| Item | Value | Conf. | Notes |
|---|---|---|---|
| Full-throttle acceleration | a = 16.5 - 0.00278 v² m/s² (v in m/s) | H | The lead's fit, checked. The median error on straights is -0.15 m/s². 0-100 km/h in 1.74 s. |
| Top speed | 276 km/h, no gear-shift dips | H | |
| Lift-off (coasting) deceleration | 5-8 m/s², median about 7, at 200-265 km/h | M | No clear change with speed in that range. Below 200 km/h: no data. |
| Brake (S) | about 25 m/s² (252 to 234 km/h in 0.2 s) | M | Only short presses were measured. |
| Brake + handbrake | about 19-20 m/s² | L | One event. |
| Handbrake + throttle + steering | 10-11 m/s² net slowing at 230-270 km/h | M | Three events. Space was never pressed without steering. |
| Speed cost of steering | about 0.2 m/s² | H | Negligible. |
| Steady yaw rate at 270-280 km/h (throttle) | 27.5°/s (IQR 25-29, n=74) | H | Radius 159 m. Lateral accel. 36.6 m/s². |
| Steady yaw rate at 250-260 km/h | 29.5°/s | M | R 137 m, 36.5 m/s² |
| Steady yaw rate at 240-250 km/h | 32.6°/s | M | R 120 m, 38.7 m/s² |
| Steady yaw rate at 220-240 km/h | 34-35°/s | L-M | R 104-108 m, 37.5-39.4 m/s² |
| Yaw rate when coasting (no W) | about 10 % higher (lat. 39-46 m/s²) | L | Few samples. |
| What limits the turn | A fixed lateral acceleration of about 38 m/s² (3.8 g). Yaw rate = 38 / v. | M | Yaw rate falls as speed rises, so this is not a fixed steering angle. Below 220 km/h: no data. |
| Steering onset (key down) | Yaw rate reaches 50 % at about 50-60 ms and 90 % at about 120-150 ms. It reaches 100 % by about 300 ms. | M | Includes the ~30 ms display/capture delay. The game's own ramp is therefore about 0.1 s. |
| Steering release (key up) | Yaw rate falls to 50 % in about 25-30 ms and to 0 by 60-70 ms | M | It returns to straight almost at once. There is no slow return to centre. |
| Short taps at 276 km/h | 100 ms tap gives 1.3-2.2° of heading. 200 ms tap gives 3.4-4.1°. | H | |
| Body slip, normal cornering | 0-2° | M | Pivot uncertainty about ±2°. |
| Handbrake + steering yaw rate | 55-80°/s at 230-270 km/h, about 2.2 x normal | M | 3 events. The path tightens almost as much: slip stays small. |
| Handbrake body slip | 4-10° (nose into the corner). It is back to normal about 0.2 s after Space is released. | M | Skid marks are drawn on the road. |
| Camera yaw lag | Scenery rotation lags the minimap heading by 50-65 ms | M | Cross-correlation peak at 1.5-2 frames. |
| Car offset on screen in turns | About 1.5° (20 px at 2184 px width) to the outside of the turn at about 30°/s | M | Matches a yaw lag of about 55 ms. |
| Camera focal length | about 720 px on a 2184 x 1268 viewport (range 640-880) | L | Vertical FOV about 83° (72-89°). Horizontal FOV about 113°. |
| FOV change with speed | None found between 90 and 200 km/h | L | Weak match quality. |
| Camera distance vs speed | The car looks smaller as speed rises. Its width is 0.66 x at 270 km/h compared with 100 km/h, so the camera is about 1.5 x farther away. | H (ratio) | Visible width in half-res px: 61 at 100, 53 at 160, 48 at 200, 43 at 240, 40 at 260-276 km/h. |
| Camera height vs distance | The camera's height above the car, divided by its distance, grows about 15 % from 100 to 270 km/h | L | From the car's height on screen compared with its width. |
| Camera pitch | Horizon 88 px above the image centre, so the camera looks about 7° down | L | Depends on the FOV. |
| Absolute camera distance | About 10 m at 100 km/h and 15 m at 270 km/h. About 4 m high. | L | Assumes the car is 2.0 m wide and f = 720 px. |
| Camera shake | None: horizon jitter 0.2 px, car jitter below 0.5 px at 276 km/h | H | |
| Minimap | Heading-up, about 1 m per px, about 300 m across, numbered checkpoints | M | |
| Off-road, walls, kerbs | Not seen: no grass under the car at any time, and no speed drops that the keys do not explain | H (absence) | |
| Slipstream | Cannot be measured: there were no other cars | - | The "SLIPSTREAM" sign is only an advert. |

## 3. What the numbers say, in plain words

- The car steers almost instantly. Turning builds up in about a tenth of a second and stops even faster when the key is released.
- At high speed it turns as if grip is fixed: the faster you go, the slower you turn. Steering does not slow you down.
- The car does not slide in normal corners. The handbrake makes it rotate about twice as fast, with a small slide of 5-10°, and slows it by about 10 m/s² even with the throttle held.
- The camera follows the heading with a short lag (about 55 ms). It falls back as speed rises, so the car looks smaller at speed. There is no shake.

## 4. Parameter spec for our Standard handling (120 Hz)

Units: m, s, rad unless stated. v = forward speed. ψ = car heading. dt = 1/120. **SV** = our own starting value where nothing was measured.

**Longitudinal**
- Throttle (W): a = 16.5 - 0.00278 v². This gives a top speed of 77 m/s (277 km/h).
- Coasting (no W, no S): a = -(5.5 + 0.0003 v²). This is about -7 at 70 m/s and -6.4 at 55 m/s.
- Brake (S): a = -24 (in place of throttle and coasting). Below 0.5 m/s, S = reverse (SV, not measured).
- Handbrake (Space): add -13 to whatever else applies, including throttle.
- Steering adds no drag.

**Steering input**
- target = (A held ? +1 : 0) - (D held ? +1 : 0).
- s moves toward the target at 10 per second when it grows away from 0 (0 to 1 in 0.1 s).
- s moves toward 0 at 25 per second when the target is 0 or has the other sign (1 to 0 in 0.04 s). When the key is reversed, s first falls to 0 and then grows.
- Optional extra (M): the last 15 % comes in over 0.3 s. That is, rise at 10/s up to 0.85, then at 0.5/s up to 1.0.

**Yaw**
- ω_max(v) = min(ω_kin(v), a_lat / max(v, 1)), with a_lat = 38 m/s² on throttle and 42 m/s² when coasting (the coasting value is L).
- ω_kin(v) = v · tan(δ_max) / L_wb, with L_wb = 3.0 m and δ_max = 20° (SV). The two meet at about 64 km/h. Low-speed turning is **not measured**.
- ω = s · ω_max(v). Then ψ += ω · dt.
- Check: at 276 km/h, ω = 0.495 rad/s = 28.4°/s. At 230 km/h it is 34°/s.

**Slide (velocity direction vs heading)**
- Keep a separate velocity heading φ. Each tick: φ += (ψ - φ) · (dt / τ_slip). The car moves along φ.
- Normal: τ_slip = 0.02 s. This gives about 0.6° of slip at 30°/s, which you cannot see.
- Handbrake held and |s| > 0: ω is multiplied by 2.2 and τ_slip = 0.10 s. This gives about 6.5° of slip at 65°/s.
- After Space is released, blend τ_slip back to 0.02 s over 0.15 s. The slip is then gone in about 0.2 s, as measured.
- Draw skid marks while the slip is above 3°.
- Handbrake with no steering: **not measured**. SV: only the -13 m/s² slowing and a little yaw wobble.

**Off-road, walls, kerbs** (none of these was measured; all SV)
- Grass: a_lat × 0.6, extra drag -8 m/s², top speed capped at about 120 km/h.
- Kerbs: no change in grip. Sound and a small camera bump only.
- Walls: remove the velocity part that goes into the wall and keep 70 % of the part along it. No damage.

**Camera (chase)**
- Camera yaw follows ψ with a first-order lag: yaw_cam += (ψ - yaw_cam) · (1 - exp(-dt / 0.055)).
- Distance behind the car: d(v) = d100 · (1 + 0.0034 · (v_kmh - 100)) above 100 km/h, and d100 below that. This makes it 1.55 x at 260 km/h. d100 is about 5 car widths (about 10 m for a 2 m car).
- Height: about 0.4 · d at 100 km/h, rising to 0.46 · d at 270 km/h. Pitch: about 7° down.
- Look at a point about 4 m ahead of the car along ψ. In turns the car then sits about 1.5° to the outside.
- Vertical FOV: 80° (measured 72-89°). Keep it the same at all speeds. No shake.

## 5. What could not be measured

- Steering below 200 km/h. Whether the low-speed limit is a steering angle or grip.
- Braking while steering without the handbrake, and the "hold S to lock the rear" behaviour.
- The handbrake without steering. The handbrake at low speed.
- Grass, kerbs, walls, reverse and slipstream.
- The exact FOV (±15 %) and the camera's absolute distance and height.
- Whether coasting really adds grip (only a few samples).

## 6. Test recordings still needed

General rules for every test:
- Use the same browser window size and do not move the mouse.
- Run DrawIt-InputLogger.
- Press W at the race start, as the sync point.
- Start each test from a steady state, and wait 2 s between tests.
- Draw a track with a long straight and a very wide, open area (or one big round loop) so the car can circle without hitting anything.

1. **Low-speed steering.** Get to about 50 km/h, tapping W to hold that speed. Hold A for 3 s, release it for 2 s, then hold D for 3 s. Repeat at about 100 and 150 km/h.
2. **FOV.** At about 80 km/h, hold A until the car has turned at least one full circle (360°). Do it where the horizon (hills) can be seen.
3. **Handbrake alone.** On a straight at about 150 km/h, and again at 250 km/h: keep W held, hold Space for 1.5 s, with no steering. Then do it again at 100 km/h with A held.
4. **Brake while turning.** At about 200 km/h, hold A, then also hold S for 1 s (no Space). Then try "hold S to lock the rear" at about 60 km/h with A held.
5. **Grass.** At about 150 km/h, steer gently onto the grass. Keep W held on the grass for 3 s, then come back.
6. **Walls.** Touch a barrier at a shallow angle (10-20°) at about 150 km/h. Then hit one head-on at about 80 km/h.
7. **Kerbs.** At about 200 km/h, drive along a kerb for 2 s.
8. **Reverse.** From a standstill, hold S for 4 s.

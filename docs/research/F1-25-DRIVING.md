# Formula-car driving: design notes from F1 25 research

For the developer who builds Phase 4 (3D + driving) and the "Formula handling (beta)" option in `docs/PLAN.md`.

**How this was made.** F1 25 is not installed and was never opened. Everything here comes from public web pages: EA/Codemasters pages and patch notes, EA's accessibility pages, the community copies of EA's published UDP telemetry spec, reviews, sim-racing guides, FIA/Pirelli/team technical pages and one academic paper. All text is paraphrased. Several sites (EA forums, simracingsetup, Steam, overtake.gg) blocked the fetcher; their content was read from search-engine summaries and is marked that way.

**Tags used in this document**

| Tag | Meaning |
|---|---|
| **[C]** Confirmed | A primary source, or two or more independent sources |
| **[L]** Likely | One good source |
| **[U]** Unverified | Forum posts, anecdotes, search snippets only, or sources that disagree |
| **(D)** Derived | Our own calculation from sourced numbers; not quoted from anyone |
| **(SV)** Starting value | Our own suggested tuning start. Not a sourced fact. Expect to change it |

Source codes such as [H1], [S8], [P22] point to the list in section 9 (H = handling research, S = systems research, P = real-car physics research).

**How this fits the plan.** PLAN.md (decided 2026-12-09) says:
- **Standard** handling is the default for every car. **Formula (beta)** is an opt-in setting. Both run the same deterministic 120 Hz core.
- Formula beta includes: per-wheel slip-angle / slip-ratio tyre forces, combined slip, load sensitivity, and downforce that grows with speed and depends on ride height. Assists stay simple on/off ones.
- **Left out on purpose:** tyre temperatures, brake lock-ups, energy deploy, graded assists, and user steering-filter settings (deadzone / linearity / saturation).

So every item in this document is marked with where it belongs:

| Mark | Meaning |
|---|---|
| **BETA** | Build in Phase 4 as part of Formula handling (beta) |
| **CORE** | Needed by both Standard and Formula in Phase 4 |
| **P5 / P6 / P7 / P8** | Belongs to that later phase of PLAN.md |
| **EXCLUDED** | Left out by the user's 2026-12-09 decision. Documented for reference only. Do not build unless the user asks again |

---

## 1. Summary: what makes F1 25's driving feel like an F1 car and good to play

1. **A stable, predictable base car, with difficulty layered on top.** Codemasters' stated goal for F1 25 was a stable, approachable base car. Weather, wear, fuel load and dirty tyres are added on top of it, rather than making the car itself hard to drive [L][H2]. Default setups are deliberately safe and lean towards understeer [C][H27][H28]. *For us:* Standard and Formula should both start from a car that is easy to keep on the road; the beta adds depth, not twitchiness.
2. **Two separate grip sources, tuned separately.** The main F1 25 handling change was re-balancing mechanical grip (tyres, load) against aero grip (downforce), so the car turns in predictably at low speed and stays stable in fast corners [L][H2]. The real car has downforce about equal to its weight at about 150 km/h, and the floor makes most of it [C][P45][P46]. *For us:* keep tyre grip and aero load as separate, separately tunable terms.
3. **Readable limit, catchable slides.** The praise for F1 25 is that the limit is clearer than in F1 24 and that power oversteer, the main mistake, is progressive and easy to catch [C][H1][H8][H10]. The complaint is a sudden "snap" when the car is overdriven on exit [U][H15]. *For us:* a gentle fall-off past peak grip, and clear warning cues (sound, vibration) before the slide.
4. **Speed changes everything.** Slow corners are traction-limited and need throttle care; fast corners are held by downforce and need commitment. Peak braking is about 5 g and peak lateral load 4–5 g in fast corners [C][P34][P36][P43]. That contrast is the signature of a formula car.
5. **The tyre is a slip-based model with load sensitivity.** F1 25 exports per-wheel slip ratio, slip angle, and lateral, longitudinal and vertical force [C][S8][S9]. Grip per kilogram of load falls as load rises [C][P8][P17]. This is the same family of model as our plan's tyre curve.
6. **Abuse is punished through the tyres, not by locking the controls.** Flicking the steering overheats and wears tyres faster [C][H1]. *For us:* since tyre temperature is EXCLUDED, use slip-energy-based wear in Phase 6 instead.
7. **Kerbs and surfaces matter.** Tall kerbs unsettle and bottom the car out; grass and gravel cut grip and leave dirty tyres for a while [C][H1][H6][H8]. Reviewers still say going off costs too little [L][H10]. *For us:* surface table plus kerb height, and a real time cost for leaving the track.
8. **A wide, well-explained assist ladder.** TC, ABS, steering and braking assists, auto gears, a racing line, plus excellent audio accessibility cues. Most players keep some assists on: only 18% race with no driving assists at all [L][H43]. *For us:* the same idea as simple on/off assists, plus cheap audio cues.
9. **Same physics for the AI as for the player.** Most post-launch complaints and patches were about the AI having better traction, wet pace or less floor friction than the player [C][H13][H17][H18]. *For us:* AI drives the same car model; difficulty changes driving skill, never physics.
10. **Pad steering must not feel hidden or "spongy".** Pad feel splits players; a top complaint is a hidden, non-adjustable speed-sensitive steering filter [L][H24][U][H31]. *For us:* keep a fixed, documented steering filter and show "input vs applied steering" in the debug overlay. User filter sliders are EXCLUDED by plan.

---

## 2. Real car reference numbers

### 2.1 Table (2022–2025 ground-effect cars unless stated)

| Quantity | Value | Unit | Source | Conf. |
|---|---|---|---|---|
| Minimum mass incl. driver, no fuel (2025) | 800 (798 in 2022–24; some sources still say 798 for 2025) | kg | P1 P2 P3; P4 P5 | C (sources disagree by 2 kg) |
| Race fuel cap (2025) | 110 | kg | P4 | L |
| Fuel effect on lap time | 0.03 (0.030–0.040) | s per lap per kg | P8; S28 | C |
| Front-axle weight share | 44.5–46.0 | % | P9 P7 | C |
| Wheelbase, max | 3600 (2026: 3400) | mm | P4 P7 P10 | C |
| Overall width | 2000 (2026: 1900) | mm | P4 P6 P7 | C |
| Height | 970 | mm | P6 | L |
| Track width (centre to centre) | ~1.65–1.70 front, ~1.55–1.60 rear | m | (D) from width limit | U |
| CoG height | ~0.30 | m | P8 (older car) | L |
| Yaw inertia | ~450 | kg·m² | P8 (2013–14 car, 3.4 m wheelbase) | L |
| Tyre sizes | 305/720-18 front, 405/720-18 rear | mm | P6 P12 | C |
| Tyre diameter / radius | 720 / 0.36 | mm / m | P6 | C |
| Peak μ, longitudinal | 1.75 at 2 kN, 1.40 at 6 kN per tyre | – | P8 (13-inch era) | L |
| Peak μ, lateral | 1.80 at 2 kN, 1.45 at 6 kN per tyre | – | P8 | L |
| Lateral force vs load | grows roughly with load^0.7–0.9 | – | P17 | C |
| Slip ratio at peak | ~0.10–0.11 | – | P8 P21 | L |
| Slip angle at peak | ~3° (P17), ~5–6° (P18), 8–9° (P8) | deg | P8 P17 P18 | U (sources disagree) |
| Tyre working temp (2019, 13-inch) | C1 110–140 … C5 85–115 | °C | P14 S22 | L (outdated) |
| Tyre blanket limit | 70 | °C | P12 | C |
| Cold start pressure, slicks (China 2025) | 26.5 front / 23.0 rear | psi | S20 | C |
| Hot pressure rise | ~0.12–0.13 per °C above 70 °C | psi/°C | S20 | C |
| ICE power | ~550–560 | kW | P25 P4 | L |
| MGU-K power / deploy / harvest | 120 kW / 4 MJ per lap (≈33 s) / 2 MJ per lap | – | P22 S25 | C |
| Combined power | ~680 (one source says ~750) | kW | (D); P25 | U |
| Fuel flow limit | 100 (2026: 75) | kg/h | P22 S25 | C |
| Rev limit / normal running | 15,000 / ~11,000–12,000 | rpm | P22 P24 | C / L |
| Gears | 8 forward + reverse, fixed for the season | – | P6 P23 P26 | C |
| Shift time | ~2–3 | ms | P27 | U |
| Shifts per lap | ~50 (Monaco), ~70 (Baku) | – | P28 | L |
| Full throttle share of lap | ~45% (Monaco), ~78% (Monza) | % | P28 | L |
| Top speed, Monza 2025 | 364.1 race, 355.9 qualifying | km/h | P29 | C |
| Top speed, other 2025 tracks | 306–352 (Monaco 282.8–291.5) | km/h | P30 P31 | C |
| 0–100 / 0–200 / 0–300 km/h | ~2.6 / ~4.5–5.5 / ~8.6–10.6 | s | P32 P33 | L (sources disagree) |
| Peak braking deceleration | ~4.8 (2025 sim), 5.2–5.6 (2017 peaks); 2026: ~3.3 | g | P34 P35 P36 | C |
| Average deceleration in a zone | ~3 | g | P36 | L |
| Braking, Monza T1 | ~320 → 84 km/h in ~140 m, 2.6 s | – | P38 | L |
| Braking, Melbourne T11 | 96 m / 1.80 s (2025) vs 116 m / 2.16 s (2026) | – | P34 | L |
| Brake balance | ~55–60% front; EA guide 56–58% straight stops, 52–54% trail braking | % | P41; H27 | U / C |
| Peak lateral g | 4–5 typical, >5 at Suzuka T1 (>260 km/h) | g | P43 P44 | L |
| Downforce = car weight at | ~150 | km/h | P45 P46 | C |
| Downforce at end of longest straight | ~3–4× weight | – | P45 | L |
| Cl (reference area 1.5 m²) | ~4.6 (2013) → ~5.5 (2021); 2022+ close to 2021 | – | P53 | L |
| ClA medium/high downforce | ~7–8.5 | m² | (D) | – |
| ClA Monza trim | ~5 | m² | (D) | – |
| CdA Monza / high downforce | ~1.0–1.15 / ~1.5–1.7 | m² | (D) | – |
| Drag cost at Monza | 0.01 Cd ≈ 0.09 s per lap | – | P52 | L |
| Follower downforce loss (2022 FIA target) | ~4% at 20 m, ~18% at 10 m (2021 cars: ~35% / ~46%) | – | P47 P48 | C |
| Follower downforce loss (2025 reality) | ~35% at 10 m | – | P49 | U |
| Drag reduction in a wake | up to ~23% (1990s study) | – | P48 | L |
| DRS gain by end of zone | ~10–12 km/h official; often <10 km/h in 2025; record 28 km/h | km/h | P50 P51; S27 | C (range disputed) |
| Road-wheel steering lock | ~14–17° normal, 20–22° Monaco hairpin | deg | P61 P62 | C |
| Steering-wheel rotation at hairpin | ~±180 | deg | P28 | L |
| Overall steering ratio | ~8–10:1 | – | (D) | – |
| Slick → inter → wet crossover | ~110–112% and ~118% of dry lap time | – | S23 | C |
| Damage cost | ~20 "points" of downforce ≈ 0.5–0.75 s per lap | – | S29 | C |
| Pirelli dry compounds 2025 | C1 (hardest) … C6 (softest); C6 dropped for 2026 | – | P13 S24 | C |

### 2.2 Which era should our formula class resemble?

| | 2022–2025 ground-effect cars | 2026 rules |
|---|---|---|
| Mass | 798–800 kg | 768 kg |
| Size | 3600 mm wheelbase, 2000 mm wide | 3400 mm, 1900 mm |
| Power | ~550 kW ICE + 120 kW electric | ~400 kW ICE + 350 kW electric, no MGU-H |
| Aero | Fixed wings, DRS within 1 s | Active aero on both wings for everyone, "Overtake" energy boost |
| Downforce / drag | baseline | ~30% less downforce, ~55% less drag (FIA targets) |
| Peak braking | ~4.8 g | ~3.3 g |
| What it feels like | Big downforce, fast-corner commitment, steady electric boost | Lighter, more rotation under braking, unsettled by kerbs; battery clipping at the end of straights |

Sources: [P1][P4][P10][P13][P25][P34][P51][P56][P58][P59][H29][S26]. 2026 power taper speeds disagree (zero K output at 345 km/h [P51] or 355 km/h [P4]).

**Recommendation: model a 2022–2025-style car.**
- It is what F1 25 simulates by default, and its feel comes mostly from tyres and downforce, which is exactly what the beta covers.
- The 2026 identity is energy management (boost, clipping) and active aero. Energy deploy is EXCLUDED from our beta, so a 2026-style car would lose its main feature.
- Keep "era" as data, not code: power split, ClA/CdA, mass, a `boostPower` value and an `activeAero` flag in the car definition. A 2026-like variant later becomes a tuning file (Phase 7 roster), not new physics.

---

## 3. Handling model to build

All numbers in this section marked (SV) are our own starting values. They were checked with a simple point-mass simulation (see 3.9), not taken from F1 25.

### 3.1 Shared structure (CORE)

- One physics core for every car and both handling levels, stepped at a fixed 120 Hz (dt = 1/120 s), driven only by per-tick inputs (PLAN.md).
- Per tick: read inputs → apply input shaping → suspension raycasts (normal loads) → aero loads → wheel slips → tyre forces → drivetrain and brakes (wheel spin) → integrate body → collisions → track-space query (distance, offset, layer, surface).
- Standard and Formula differ only in **parameter sets and which helpers run**, so ghosts, replays and LAN keep working with either (PLAN.md).

### 3.2 Tyre forces (BETA; a simplified curve is CORE for Standard)

**Slips**
- Slip ratio κ = (ω·R − vx) / max(|vx|, v_min). Slip angle α = atan2(vy, max(|vx|, v_min)). v_min = 3 m/s (SV) to avoid dividing by zero near standstill. Below about 5 km/h, blend to a simple "sticky" friction model so the car does not creep or jitter (SV).
- Filter slips (relaxation) so forces do not buzz at 120 Hz: first-order lag with time constant τ = L_relax / max(v, 1 m/s), L_relax = 0.4 m (SV), and τ never shorter than one tick.

**Pure-slip curve** (shape from [L][P8])
- μ(ρ) = μ_peak · sin(Q · atan(S · ρ)), Q ≈ 1.9 [L][P8]. Choose S so the curve peaks at ρ = 1.
- Peak slip: κ_peak = 0.10 [L][P8]; α_peak = 5° (SV, compromise of the disagreeing sources 3°/5–6°/8–9° [U]). The 18-inch tyre is stiffer and responds faster with less slip [C][P19][P20], which argues for the low end.
- Past the peak, keep sliding grip at about 85–90% of peak (SV; real slicks fall further). This gives catchable slides, the thing F1 25 players praise [C][H8][H10].

**Combined slip** (friction-circle method from [L][P8])
- Normalise: κn = κ/κ_peak, αn = α/α_peak; ρ = √(κn² + αn²).
- Total force F = μ(ρ)·Fz, split as Fx = F·κn/ρ and Fy = F·αn/ρ.
- This gives correct behaviour for trail braking and power oversteer without extra rules: brake or throttle while turning and lateral grip drops.

**Load sensitivity** [L][P8], [C][P17]
- μ_peak falls linearly with load: lateral μ = 1.80 − 0.0000875·(Fz − 2000 N); longitudinal μ = 1.75 − 0.0000875·(Fz − 2000 N) (from the 2 kN / 6 kN table).
- At high aero loads the line goes too low, so clamp: μ_min = 1.10 (SV). Above ~7 kN per tyre the clamp sets the grip.
- Effect: downforce adds grip, but less than proportionally; weight transfer reduces total axle grip, which is what makes stiffer roll at one end cause slides at that end.

**Temperature** — EXCLUDED. For reference only, what we learned:
- F1 25 has two layers per tyre (fast surface, slow carcass) and an option for surface-only [C][S8][S9]. Players report full grip with a carcass of about 85–100 °C and about −2% / −4% grip at 4 °C below / above the window [U][S32].
- If ever wanted: grip factor = 1 − 0.005…0.01 per °C outside the window (SV), surface time constant a few seconds, carcass tens of seconds (SV).
- In the beta, grip is temperature-independent. Do not add hidden temperature effects.

**Wear** — P6 (see section 5).

### 3.3 Normal loads and suspension (CORE; BETA uses the formula-car numbers)

- Four raycast spring/damper corners (PLAN.md). Formula cars are very stiff with little travel and low ride height.
- Static front weight share 45.5% (middle of 44.5–46.0% [C][P9]).
- Longitudinal transfer m·ax·h/L with h = 0.30 m [L][P8], L = 3.6 m [C][P4]. Lateral transfer split by front roll-stiffness share 0.50 [L][P8] (SV range 0.45–0.55). **The front roll-stiffness share is the main understeer/oversteer dial**; expose it in the tuning file.
- Starting values (SV, not sourced): wheel rate 200 kN/m front, 160 kN/m rear; damping ratio 0.5; usable travel 30 mm; static plank height 25 mm front, 60 mm rear (a little rake). These give roughly 4–5 Hz ride frequency, which is stable at 120 Hz with semi-implicit integration. Add bump stops so the plank touches only on big loads or kerbs.
- Masses and inertias: 810 kg (800 kg + 10 kg fuel, SV) for Phase 4; CoG 0.30 m; yaw inertia 450–500 kg·m² (450 [L][P8] is for a shorter, older car; 500 is SV for 3.6 m).
- Wheel inertia: 1.0 kg·m² front, 1.3 kg·m² rear (SV, not sourced). F1 25 changed body, tyre and transmission inertias, but published no numbers [L][H2].

### 3.4 Aero (BETA; Standard uses a reduced, ride-height-independent version)

- Downforce DF = ½·ρ·ClA·v², drag D = ½·ρ·CdA·v², ρ = 1.225 kg/m³.
- Trim levels for the car definition (D from [P45][P53]):

| Trim | ClA (m²) | CdA (m²) | Expected top speed at 680 kW (point mass) |
|---|---|---|---|
| Low (Monza-like) | 5.0 | 1.05 | ~346 km/h |
| Medium (default, SV) | 7.0 | 1.30 | ~322 km/h |
| High (Monaco-like) | 8.3 | 1.60 | ~301 km/h |

- **Aero balance** (front share of downforce): 44% at low speed moving to about 41% at 300 km/h (SV). Rearward shift with speed is described qualitatively for ground-effect floors [L][P9]. This gives slight low-speed understeer and high-speed stability, as Codemasters intended [L][H2].
- **Ride-height sensitivity** [C][P54][P55], F1 25 uses CFD ride-height and yaw maps [L][H1]:
  - ClA multiplier as a function of front plank height: 1.0 at 15–30 mm, rising to 1.05 at 10 mm, then a stall below 6 mm that drops to 0.75 (SV).
  - Rake: raising the rear moves balance forward a little (+1% front per 10 mm, SV). Guides confirm raising the rear cures high-speed understeer [L][S13][S15].
  - Porpoising oscillation: not needed. Forum users say the games do not model it [U][S32]. Plank contact (below) gives most of the feel.
- **Plank contact**: when plank height ≤ 0, add a drag force μ_plank·N with μ_plank = 0.3 (SV) and a 10% grip loss on that axle for the contact time (SV). F1 25 models floor friction that costs top speed (patch 1.06) [C][H13][H14][S4]. **Apply exactly the same rule to AI cars**: F1 25's player car had more floor friction than the AI, and players noticed [C][H13].
- **Wake (dirty air) and slipstream** — P6 (PLAN.md lists slipstream under Racing):
  - Cone behind each car, 60 m long (SV).
  - Follower downforce loss: 20% at 10 m, 5% at 20 m, 0% beyond 40 m (SV, between the 2022 target and 2025 reality [C][P47][U][P49]).
  - Follower drag reduction: 15% at 10 m, fading to 0 at 60 m (SV; up to ~23% measured [L][P48]).
  - F1 25 made dirty air stronger than F1 24, without numbers [C][H1][H5].
- **Drag-reduction flap (our DRS-like boost)** — P5 (zone placement in Track Studio) and P6 (rules):
  - Opening the flap: CdA −12% and rear ClA −8% (SV). Tune so the gain is 8–12 km/h by the end of a typical zone (D target from FIA ~10–12 km/h [C][P50]).
  - Keep it moderate: F1 25 reviewers said passing with DRS was too easy [C][H6–H10]; real 2025 gains were often under 10 km/h [L][P51].
  - Eligibility: within 1.0 s of the car ahead at a detection point; off in the wet, under safety car, and in the first laps [C][S27][S8].
  - F1 25 v1.25 made the flap stay open only while throttle is above 90% [L][H23]. Simple, readable rule: use it.

### 3.5 Power unit and gears (CORE; BETA uses these numbers)

- Energy deploy (ERS) is EXCLUDED. Fold the electric power into one constant power curve.
- Power curve (SV): 4,000 rpm 200 kW · 6,000 rpm 330 kW · 8,000 rpm 480 kW · 9,500 rpm 610 kW · 10,500–12,000 rpm 680 kW (plateau) · limiter 12,500 rpm. Shape follows the real fuel-flow cap: power rises to ~10,500 rpm, then stays flat [C][P22][P24]. Peak torque about 590 N·m at 11,000 rpm (D).
- Driveline efficiency 0.92 (SV).
- 8 gears. Overall ratios (engine : wheel), SV, with 0.36 m tyre radius:

| Gear | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| Overall ratio | 15.0 | 11.6 | 9.6 | 8.2 | 7.1 | 6.2 | 5.4 | 4.75 |
| Speed at 12,000 rpm (km/h) | 109 | 140 | 170 | 199 | 229 | 263 | 302 | 343 |

  Low-downforce trim: 8th = 4.55 (358 km/h). Gearing becomes a Phase 7 tuning option.
- Shifts: one tick of torque cut (8.3 ms). Real shifts are ~2–3 ms [U][P27], so one tick is close enough.
- **Automatic gearbox must be smooth.** F1 25 had to smooth its clutch model because auto shifts felt "shunty" and unsettled the car [C][H1][H2]. Rules (SV): upshift at 11,800 rpm (later in the wet, as F1 25 v1.06 did [C][H13]), downshift when the lower gear would be ≤ 11,000 rpm, never downshift while the rear is sliding, no shift while rear slip ratio > 0.15.
- Throttle map: smooth at low speed (F1 25 smoothed its low-speed throttle map [L][H1]). Use throttle² below 30% pedal (SV).
- Engine braking: 150 N·m at the crank off-throttle (SV). F1 25 guides say more engine braking gives more entry oversteer [L][S14].
- Differential: a clutch-type limited-slip with on-throttle lock 60% and off-throttle lock 40% (SV). F1 25 setups expose both, 10–100% [C][S8][S15].

### 3.6 Brakes (CORE; lock-ups EXCLUDED)

- Brake force cap: 32 kN total at full pedal (SV). This keeps peak deceleration at about 4.5–5 g, matching the real ~4.8 g [L][P34]. Without the cap the tyre model reaches 6–7 g at 300 km/h.
- Balance 57% front (SV, in EA's 56–58% straight-line range [C][H27]).
- Pedal ramp: full force reached 0.15 s after full pedal (SV) — real braking starts with a ramp, and our point-mass check was 25% short without one.
- **Lock-ups are EXCLUDED.** In both levels, limit brake torque per wheel so slip ratio never goes beyond about −0.12 (SV). This is effectively always-on ABS inside the physics. See open question 8.4 about what the "ABS" assist then does.
- For reference only (not built): in F1 25, lock-ups are easier on a pad [L][H9]; late-braking lock-ups come from downforce falling away as the car slows (a reasoning note in the physics research, no direct source).

### 3.7 Steering geometry (CORE)

- Max road-wheel angle 20° below 60 km/h, falling linearly to 4° at 300 km/h (SV; real lock 14–22° [C][P61][P62]).
- At speed, limit the requested angle so the front slip angle stays near α_peak (SV). This is "slip-angle targeting"; it stops a digital tap from saturating the front tyres.
- F1 25 retuned pad steering to respond at a consistent rate at all speeds [C][H1][H4]. Our version: the rate limit is in degrees of front slip per second, not road-wheel degrees, so the response feels similar at all speeds.

### 3.8 Kerbs and surfaces (CORE; kerb styles are P5)

- Each wheel's raycast returns a surface id, like F1 25's per-wheel surface type (tarmac, rumble strip, concrete, rock, gravel, mud, sand, grass, water, cobblestone, metal, ridged) [C][S8][S10].
- Grip and drag table (all SV; F1 25 tuned grass and gravel "against real data" but published no values [C][H1]):

| Surface | Grip × | Extra rolling drag (per tyre, × Fz) | Notes |
|---|---|---|---|
| Tarmac | 1.00 | 0.015 | |
| Painted line | 0.90 | 0.015 | some players say F1 25 paint is too grippy [U][H25] |
| Flat kerb | 0.92 | 0.015 | rumble sound and vibration |
| Raised ("sausage") kerb | 0.80 | 0.03 | 40–60 mm high (SV); can lift a wheel and bottom the plank |
| Grass | 0.55 | 0.05 | leaves dirty tyres |
| Gravel | 0.45 | 0.20 | strong slowing: reviewers said off-track costs too little [L][H10] |
| Wet tarmac (P6) | 0.70 | 0.015 | |

- **Dirty tyres after leaving the track:** −8% grip that fades over about 600 m of driving (SV). F1 25 shows debris on the tyre and lowers grip until it wears off [C][H1].
- Kerbs need real height, so the car rides up, unsettles and can bottom out [L][H6][H8]. This needs the kerb geometry from the track mesh (Phase 3/5).
- Offer a **"Forgiving run-off"** option (our own name) for beginners, like F1 25's Simplified surface setting [C][S8][L][H25]: grass and gravel grip 0.80, no gravel drag.

### 3.9 Sanity check of these starting values (D)

A point-mass model (810 kg, 680 kW × 0.92, the μ table above with μ_min 1.10, the trims above, 32 kN brake cap, 0.15 s pedal ramp) gave:

| Check | Low trim | Medium trim | High trim | Real reference |
|---|---|---|---|---|
| 0–100 km/h | 2.5 s | 2.4 s | 2.4 s | ~2.6 s [L] |
| 0–200 km/h | 4.7 s | 4.5 s | 4.5 s | ~4.5–5.5 s [L] |
| Top speed | 346 km/h | 322 km/h | 301 km/h | 306–364 km/h [C] |
| 320 → 84 km/h | 108 m, 2.1 s | 100 m, 1.9 s | 96 m, 1.8 s | ~140 m, 2.6 s (Monza) [L] |
| Peak braking | 4.6 g | 4.8 g | 4.9 g | ~4.8–5.5 g [C] |
| Lateral at 250 km/h | 4.2 g | 4.9 g | 5.2 g | 4–5 g [L] |

Braking distance is still short because a point mass has no driver margin or brake release. The full 4-wheel model, with weight transfer and slip filtering, will be a little longer; measure it with `--drive-test` and tune.

### 3.10 How Standard differs (CORE)

Same code path, different parameters (SV):
- Wider, flatter tyre curve: α_peak 7°, sliding grip 95% of peak, no load sensitivity (constant μ 1.6).
- Downforce on, but ride-height map off and aero balance fixed.
- Stability help always on (section 4.1), auto gears, ABS and TC on.
- No plank friction; gravel drag halved.

---

## 4. Playability layer

### 4.1 Assists (CORE; all on/off, per PLAN.md)

F1 25's full set, for reference [C][H4][H38][H40]: Steering assist (on/off; forces braking assist and TC to maximum), Braking assist (off/low/medium/high), ABS (on/off), TC (off/medium/full), racing line (off/corners only/full, 2D/3D, colour-blind presets), gearbox (auto/manual + suggested/manual), pit, pit-release, ERS and DRS assists, assisted starts.

**Graded levels are EXCLUDED.** Our on/off set:

| Assist (our names) | What it does | Default Standard | Default Formula beta |
|---|---|---|---|
| Traction help | Caps rear slip ratio at 0.08 by cutting torque (SV; research range 0.08–0.12) | On | On |
| Brake help (ABS) | See open question 8.4 (lock-ups are excluded anyway) | On | On |
| Stability help | Small corrective yaw moment when yaw rate exceeds what the steering asks; countersteer nudge when rear slip > peak | On | Off |
| Auto gears | Smooth automatic gearbox (3.5) | On | On |
| Guide line | Line on track: green = throttle, red = brake, amber = transition (common convention [L][H41]) | On | Off |
| Braking help | Brakes automatically before corners using the AI speed profile | Off | Off |
| Steering help | Steers along the AI line; for touch, very young or first-time players | Off | Off |
| Pit help (P6) | Limiter and pit entry | On | On |
| Rewind (new idea, not in plan) | Scrub back a few seconds after a mistake | Off by default | Off by default |

Notes:
- F1 25 data: only 18% race with no driving assists; 47% use full TC, 60% ABS, 44% auto gears, but 97% turn steering assist off [L][H43]. So TC, ABS and auto gears must not feel like "cheating"; full TC in F1 25 was retuned to be "less restrictive" [C][H1][H5]. Make our Traction help cut torque smoothly, not by stuttering.
- Cost of assists in F1 25, one tester: all assists on ≈ +4 s per lap; auto gears ≈ +0.3 s [L][H42]. Ours should cost a little time, never a lot, so players feel free to keep them.
- Rewind is cheap for us: the 120 Hz deterministic state can be snapshotted every 0.5 s into a 30 s ring buffer, then re-simulated forward to the exact tick. F1 25 also offers an optional "mistake detected, rewind available" prompt [C][H4]. Off in races with others (LAN).

### 4.2 Input shaping (CORE; user sliders EXCLUDED)

F1 25 exposes Steering Rate, Deadzone, Linearity and Saturation sliders for steering, throttle and brake [C][H4][H32–H34]; guides recommend steering rate 115–130%, deadzone 0, linearity 20–40 [C]. Its hidden speed-sensitive filter is a top pad complaint [U][H31]. Per PLAN.md we ship **fixed, documented shaping**, no sliders:

- **Keyboard (digital):** steering ramps from 0 to full in 0.20 s and back to centre in 0.12 s (SV; research range 0.15–0.25 s). Throttle ramps 0 → 1 in 0.30 s in gears 1–3, 0.10 s above (SV), so a key press does not spin the rears. Brake ramps in 0.10 s.
- **Gamepad:** radial deadzone from the XInput header constant for the left stick (7849 of 32767), then a mild curve: out = sign(x)·|x|^1.5 (SV) for fine centre control. Triggers: small deadzone (XInput's trigger threshold, 30 of 255), linear.
- **All devices:** speed-sensitive maximum angle and slip-angle targeting (3.7). No other hidden filter.
- **Touch (Phase 9/10):** treat on-screen buttons as keyboard; a tilt or slider steering input as gamepad. Same pipeline. (F1 25 has no touch controls, so no reference.)
- **Transparency:** show "steer input → steer applied" and "throttle input → applied (after Traction help)" bars in the debug overlay, and explain the shaping in the in-game help.

### 4.3 Feedback cues (CORE for sound; P8 for wheel FFB)

- **Tyre sound is our force feedback.** Keyboard and pad players have no FFB, so a tyre-scrub sound that rises clearly before the grip peak (start at ρ ≈ 0.7, loud at ρ ≥ 1) is the main limit cue. F1 25's pad vibration grows as you near the grip limit [L][H32][H34].
- **Pad rumble (XInput):** low motor for kerbs and off-track, high motor for front or rear sliding, short pulse on gear shifts. F1 25 haptics signal heavy braking, missed apex and aggressive throttle [L][H10].
- **Accessibility audio cues (P8, cheap and valuable)** [C][H4][H55]: braking beeps before corners, a panned track-limit tone, a spoken or tonal gear callout, a wrong-way alert. Use our own sounds.
- **Engine sound:** procedural (PLAN.md). A 4-stroke V6 fires 3 times per revolution, so the base tone is rpm/20 Hz: 600 Hz at 12,000 rpm (D).
- **Wheel FFB (P8):** aligning torque from front lateral force and pneumatic trail falling past the slip peak (this is what tells the driver the front is saturating). F1 25 made aligning torque "more informative" and improved oversteer breakaway [C][H1]. Esports presets turn kerb and off-track effects to zero [L][H37]; keep those as separate strength settings.

### 4.4 Cameras (CORE)

F1 25 camera set: TV Pod (the esports standard), TV Pod Offset, Near/Far Chase, Cockpit, Nose, Wing; sliders for FOV, offsets, angle, shake, movement and look-to-apex [L][H50].
- PLAN.md already lists chase, cockpit, TV and free cameras. Add a **"roll-hoop" camera** (high above and just behind the driver's head; our own name). It is the most popular camera for competitive play in F1 games.
- Defaults (SV): camera shake 0 and movement low on every camera; look-to-apex low (F1 25 default 4 of 15 [L][H50]). Guides and EA both advise low shake for consistent turn-in [C][H27][H51].
- Options: FOV, height, distance, shake on/off. The "reduced motion" accessibility setting (P8) forces shake off.

### 4.5 HUD (CORE; layout must be our own)

- Phase 4: speed, gear, rev LEDs (15 is the F1 25 count [C][H38]; choose our own number and style), lap and sector times, live delta to best, mini-map, position.
- Later: proximity arrows (P6), flap/boost state (P6), tyre wear (P6).
- Every element can be hidden; F1 25 players complain about elements not aligning and want a minimal dial [U][H53]. Use our UI toolkit's layout grid so everything aligns at 100% and 175% scale.
- Our own visual design. Do not copy F1 25's dial, colours or positions.

### 4.6 AI pace and difficulty (P6)

- F1 25: a 0–110 slider; community rule of thumb about 1 s per lap per 10 points, not linear, with large per-track differences (up to ±10 points) [U][H47][L][H49]. AI is stronger on fast tracks and weaker on tight street tracks [L][H48].
- Ours (PLAN.md: ability 10–100%):
  - Map ability to a target lap time from the AI's own speed profile: 100% = the profile's ideal lap; each 10% below adds about 1.5% lap time (SV). Because tracks are drawn, per-track tuning is impossible, so this must come from the profile itself.
  - Split skill into braking-point accuracy, corner speed use and exit throttle, so each is tunable; F1 25 had to patch AI braking and exits separately [C][H18].
  - **Same physics as the player.** Never give AI cars more traction, less floor friction or better wet grip [C][H13][H17][H18].
  - Players dislike AI that brakes early and defends only by moving to the middle [U][H15]. Give the AI one clear defensive move per straight and then hold the line.

### 4.7 What players praise and complain about, and our answer

| F1 25 complaint | Source | How we avoid it |
|---|---|---|
| Hidden pad steering filter, "spongy" feel | L H24 H30; U H31 | Fixed documented shaping, overlay shows input vs applied |
| AI has better traction / wet pace / less floor friction | C H13 H17 H18 | One physics model for all cars; parity test in CI |
| Snap oversteer when overdriven | U H15 | Gentle post-peak curve (85–90%), loud tyre cue first |
| Off-track costs too little; paint and kerbs too grippy | L H10; U H25 | Gravel drag 0.20, dirty tyres, paint 0.90 |
| DRS passing too easy | C H6–H10 | Moderate flap (8–12 km/h) |
| Unclear track-limit penalties; several warnings from one moment | U H46; C H19 | Clear rule (all four wheels past the edge), one warning per incident, shown on screen |
| Auto gearbox unsettles the car | C H1 H2 | Smooth shift rules (3.5) |
| Big jumps between named difficulty levels | C H7 | Continuous ability slider |
| Pad players wear tyres faster than wheel users | U H15 | Wear from slip energy (P6), with input shaping that keeps pad slip similar |

Praised and worth copying in spirit: predictable, readable limit; catchable slides; kerbs that matter; clear differences between tyre compounds; a broad assist ladder; strong accessibility cues [C][H6–H10][H55].

---

## 5. Race systems for later phases

Note: the task asked "Phase 5/7", but in PLAN.md racing systems are **Phase 6** (Racing), Track Studio is Phase 5 and cars/tuning are Phase 7. Mapping below follows PLAN.md.

| System | F1 25 (reference) | Our simplified version | Phase |
|---|---|---|---|
| Flap (DRS-like) zones | Detection point, 1 s gap, zones per track [C][S8][S27] | Place detection and zone in Track Studio; rules in races | P5 (placement), P6 (rules) |
| Kerb styles, run-off types | LIDAR kerb heights [C][H1] | Kerb height/style per corner; surface per run-off | P5 |
| Tyre compounds | Soft/Medium/Hard picked from C1–C6; inters, wets [C][S8][P13] | Three dry compounds + one wet: grip × 1.04 / 1.00 / 0.97 and wear × 1.3 / 1.0 / 0.75 (SV) | P6 |
| Tyre wear | Per wheel %, accelerating with age; soft ~2.4 → 4.5 %/lap, hard ~2.0 → 3.5 %/lap; track factor ~2–3× [L][S16] | Wear += k·slip energy (so flicking and sliding cost more); grip falls 0.1% per 1% wear, then a cliff of −8% over the last 25% (SV) | P6 |
| Wear-dependent lap delta | Game shows expected lap-time delta per tyre set [C][S8] | Show expected delta in the pit menu; use for AI strategy | P6 |
| Tyre temperature | Surface + carcass [C][S8] | EXCLUDED | – |
| Energy deploy (ERS) | 4 MJ deploy / 2 MJ harvest per lap, modes [C real rules; L game] [S25][S14] | EXCLUDED | – |
| Fuel | Weight effect ~0.03 s/kg/lap; lean/standard mix [C][S28][L][S32] | Optional: fuel mass burns linearly per lap (car gets ~0.03 s/kg faster); no mix modes (SV) | P6 (optional) |
| Damage | Per-component % (left/right front wing, rear wing, floor, diffuser, sidepods, gearbox, engine); Off/Reduced/Standard/Simulation [C][S8] | Four parts: left front wing, right front wing, rear wing, floor. Each 0–100% removes up to 30% of that part's downforce (SV); left/right difference gives a pull. Off / Reduced / Standard | P6 |
| Weather | 6 weather states, forecast, drying line [C][S8][S1] | Dry / damp / wet grip × 1.0 / 0.85 / 0.70 (SV); crossovers to wet tyres at ~110–112% and ~118% lap time [C][S23] as tuning targets | P6 |
| Track limits | FIA: deleted lap and strikes, 5 s from the 4th [L][H45]; game criteria unclear [U][H46] | All four wheels past the edge = strike; lap invalid in time attack; in races 3 strikes then +5 s; one strike per incident (debounced 2 s, SV) | P6 |
| Setup / tuning | ~20 click-based sliders; meta exploits (max camber, max pressure, stiff front/soft rear) [C][S8][L][S15][S13] | Phase 7 tuning list from PLAN.md, each with a real trade-off (below) | P7 |

**Setup lesson for Phase 7.** F1 25's "meta" setups always max out some sliders because they have no downside [L][S13][S15]. Give every tuning slider a cost, or leave it out:

| Our tuning (PLAN.md) | Gain | Cost |
|---|---|---|
| Aero (one slider, low ↔ high) | Corner grip | Top speed (CdA tied to ClA) |
| Aero balance (front ↔ rear) | Turn-in | High-speed stability |
| Gearing (short ↔ long) | Acceleration | Top speed |
| Brakes (balance) | Rotation or stability | The other one |
| Suspension (soft ↔ stiff) | Kerbs, bumps, traction | Platform, aero ride height consistency |
| Ride height | More downforce | Plank contact and stall risk |
| Grip / power / weight | (car class tuning) | Wear, top speed or acceleration, as balanced per class |

No camber, toe or tyre pressure sliders: those were the exploited ones in F1 25 and need a tyre-temperature model to have a cost, which is excluded.

---

## 6. Telemetry and tuning targets

Inspired by the kinds of data F1 25 exposes [C][S8][S9]; our own format and names, not its packet layout.

### 6.1 Fields for `--drive-test --telemetry <file.csv>` and the debug overlay

Per tick (120 Hz), or every Nth tick when chosen:

- **Frame:** tick number, sim time (s), lap, sector, track distance (m), lateral offset (m), layer, lap invalid flag, state hash (every 120 ticks and at the end).
- **Inputs:** raw steer / throttle / brake / gear request; applied steer (deg at road wheel) / throttle / brake after shaping and assists.
- **Assists:** Traction help torque cut (%), ABS limiting (per wheel, 0/1), Stability help yaw moment (N·m), auto-gear shift event.
- **Body:** position (m), velocity (m/s, world and local), speed (km/h), yaw / pitch / roll (rad), yaw rate and angular velocity (rad/s), g-forces lateral / longitudinal / vertical, body slip angle (deg).
- **Powertrain:** rpm, gear, engine torque (N·m), power at wheels (kW), clutch / shift state.
- **Per wheel (×4, order FL, FR, RL, RR):** wheel speed (rad/s), slip ratio, slip angle (deg), combined slip ρ, Fx, Fy, Fz (N), μ used vs μ available, suspension compression (mm) and velocity (m/s), surface id, grip multiplier, on-kerb flag, airborne flag, wear % (P6).
- **Aero:** front and rear plank height (mm), plank contact flag, downforce front / rear (N), drag (N), aero balance (% front), wake factor (P6), flap state (P6).
- **Overlay views:** friction circle per wheel (ρ dot inside a ring), g-g diagram, slip curve with the current operating point, input vs applied bars, speed/rpm trace for the last 10 s.

### 6.2 Tuning targets for Formula beta (medium trim unless stated)

| Test (scripted, flat straight / skid-pad tracks) | Target | Basis |
|---|---|---|
| 0–100 km/h | 2.4–2.7 s | ~2.6 s [L][P32][P33] |
| 0–200 km/h | 4.4–5.5 s | [L][P32][P33] |
| Top speed, low trim, no flap | 345–360 km/h | Monza 355.9 qualifying [C][P29] |
| Top speed, medium trim | 315–335 km/h | (D) from 3.9 |
| Top speed with flap open (long straight) | +8–12 km/h at zone end | [C][P50] |
| Slipstream gain at 10 m behind | +4–8 km/h over a 1 km straight | (SV, no source) |
| 320 → 85 km/h, full braking | 100–140 m, 1.9–2.6 s | [L][P34][P38] |
| 200 → 0 km/h | 55–70 m | (D) from 3.9 |
| Peak deceleration | 4.5–5.5 g | [C][P34][P36] |
| Steady lateral at 250 km/h | 4.5–5.2 g | [L][P43] |
| Steady lateral at 100 km/h | 2.2–2.6 g | (D) from 3.9 |
| Downforce = weight at | 140–160 km/h | [C][P45] |
| Balance | Slight understeer on a constant-radius test at 80 km/h; neutral to slight understeer at 250 km/h | [L][H2] design intent |
| Recovery | Throttle-on oversteer at 80 km/h caught with ≤ 1 s countersteer by a scripted driver | design intent [C][H8][H10] |
| Determinism | Same inputs → same final hash, every run and in CI | PLAN.md |
| AI parity | AI car and scripted player car on the same inputs produce the same hash | [C][H13] lesson |

---

## 7. Originality guardrails

**What we take**
- Ideas and behaviour: a stable base car, layered difficulty, separate mechanical and aero grip, readable limit, catchable slides, surface-dependent grip, on/off assists, accessibility cues, AI parity.
- Public real-world physics and published numbers (masses, powers, speeds, g-forces, regulation figures) from FIA, Pirelli, teams and engineering articles. Facts are not owned; we cite them here and write our own code and tables.
- The general idea of exporting telemetry (which kinds of data are useful), not EA's format.

**What we must not take**
- Names and trademarks: "F1", "Formula 1", "Formula One", "FIA", "EA SPORTS", "Codemasters", "Grand Prix" as a brand title, team names, driver names, circuit names, sponsor names, "Pirelli" and its C0–C6 compound codes.
- Feature names: "DRS", "ERS", "MGU-K", "Overtake Mode", "Flashback", "Dynamic Racing Line", "Driving Proficiency", "T-cam", "Braking Point", "My Team". Use our own: flap, boost, rewind, guide line, assist presets, roll-hoop camera.
- Any game file, asset, car model, livery, texture, sound, voice line, music, HUD dial, menu or setup-screen layout, help text or the UDP packet layout.
- Look: do not mimic F1 25's HUD shapes, colours or positions. Our tyre-compound colours and shapes follow our own palette and must be colour-blind-safe (PLAN.md P8).
- Real circuits: PLAN.md already forbids traced real-world circuits from others' data.

**Naming our class (pick one; check for trademark clashes before release)**
1. **Groundwing** — for the downforce-from-the-floor character.
2. **Slipline Open** — open-wheel single-seater that lives in the slipstream.
3. **Vortex Single** — short, technical, easy to translate.

Avoid names with "Apex" (too close to ApexDrawn). The settings label "Formula handling (beta)" uses "formula" as a generic word, which is fine, but consider renaming it after the class (e.g. "Groundwing handling (beta)") once the name is chosen.

---

## 8. Open questions and Unverified items

### 8.1 Decisions for the user
1. **Class name** — choose from section 7.
2. **Rewind** — not in PLAN.md. Add it (cheap with deterministic snapshots) or not?
3. **One "steering speed" slider?** User filter settings are excluded. Would a single sensitivity slider be acceptable, or is fixed shaping final?
4. **What does "ABS off" mean when lock-ups are excluded?** Options: (a) ABS is hidden and always on, remove the toggle; (b) ABS off allows slip to −0.20 with reduced grip but no flat spots or smoke. Suggest (a) for the beta.
5. **Should Standard and Formula produce similar lap times?** LAN uses one level per session, so mixing is not an issue, but ghosts and time-attack records should be kept per level.
6. **Wheel inertia, spring rates and plank heights** are pure starting values; confirm by driving.

### 8.2 Unverified or disputed research items
- Slip angle at peak: 3°, 5–6° or 8–9° depending on source [U]. We use 5°.
- Whether F1 25 has more or less understeer than F1 24: reviews disagree [L][H5][H6].
- Combined power of the 2025 power unit: ~680 kW (D) vs ~750 kW [U][P25].
- 2025 minimum mass 798 or 800 kg [C, sources disagree].
- Follower downforce loss in 2025 (~35% at 10 m) [U][P49].
- DRS gain size (4–5, 10–12 or 10–15 km/h) [U][P50].
- F1 25 tyre temperature windows, pressure effects and grip cliff point [U][S18][S32].
- AI in F1 25 not simulating tyre temperature [U][S32].
- F1 25 in-game ERS numbers (inferred from real rules) [L][S14].
- Pad steering filter internals [U][H31].
- Track-limit penalty thresholds in F1 25 [U][H46].
- AI difficulty: ~1 s per 10 points, non-linear [U][H47].
- Las Vegas braking numbers conflict [U][P39][P40]; one Monza braking distance (69 m) is inconsistent and was ignored [U][P38].

### 8.3 Completeness check: what the research did not cover
- **No sourced values for:** suspension spring and damper rates, ride frequencies, real plank/ride heights, track widths, wheel inertias, engine torque curve shape below the fuel-flow plateau, real gear ratios, engine braking torque, differential settings in real units, brake torque or disc data, wet-tarmac μ, grass/gravel μ, kerb dimensions, aero centre-of-pressure numbers, slipstream speed gain. All of these are (SV) above.
- **Yaw inertia** is from a 2013–14 car with a 3.4 m wheelbase; no figure for the 3.6 m ground-effect car.
- **Keyboard driving:** the research did not cover how F1 25 handles keyboard input on PC. Our keyboard ramps are our own.
- **Touch driving:** F1 25 has none; no reference for Phases 9–10.
- **Standard handling:** the research targets the formula feel only; nothing on browser draw-and-race game handling for comparison.
- **Collisions and car-to-car contact feel** (OBB impulses in PLAN.md) were not researched.
- **Sound:** no data on F1 25's engine sound design beyond reviews; only the derived firing frequency is given here.
- **Determinism details:** nothing in the research; note for implementation: build with `-ffp-contract=off` and avoid platform-dependent math in the physics so replays shared between PCs stay identical.
- **Phase mapping:** the task listed race systems under Phase 5/7, but PLAN.md puts them in Phase 6; this document follows PLAN.md.
- **Plan conflicts:** several research recommendations (tyre temperature, lock-ups, energy deploy, graded TC, steering sliders) are EXCLUDED by the user's 2026-12-09 decision and are kept here for reference only.

---

## 9. Sources

### H — F1 25 handling, assists, presentation
- H1 EA, F1 25 deep dive: https://www.ea.com/games/f1/f1-25/news/f1-25-advancements-deep-dive
- H2 Traxion, Codemasters explains handling changes: https://traxion.gg/codemasters-explains-f1-25s-extensive-car-handling-changes/
- H3 GamingBolt interview: https://gamingbolt.com/f1-25-interview-path-tracing-lidar-scanning-my-team-mode-and-more
- H4 EA Accessibility, F1 25: https://www.ea.com/able/resources/f1-25
- H5 Overtake.gg review (snippet): https://www.overtake.gg/news/f1-25-review-the-final-evolution.3243/ ; Impulse Gamer: https://www.impulsegamer.com/f1-25-pc-review/
- H6 Traxion review: https://traxion.gg/f1-25-review/
- H7 PCGamesN review: https://www.pcgamesn.com/f1-25/review
- H8 The Race review: https://www.the-race.com/gaming/f1-25-game-review/
- H9 TheSixthAxis review: https://thesixthaxis.com/2025/05/27/f1-25-review
- H10 GamingBolt review: https://gamingbolt.com/f1-25-review-re-inventing-the-wheel
- H11 EA patch v1.04: https://www.ea.com/en/games/f1/f1-25/news/f1-25-patch-notes-v104
- H12 simracingcockpit wheel settings: https://simracingcockpit.gg/f1-25-wheel-settings
- H13 ESPN on v1.06: https://www.espn.com/gaming/story/_/id/45701772/ea-sports-f1-25-106-update
- H14 EA patch v1.06: https://www.ea.com/en/games/f1/f1-25/news/f1-25-patch-notes-v106 ; Steam: https://store.steampowered.com/news/app/3059520/view/546739082808527934
- H15 EA forum threads (snippets): https://forums.ea.com/discussions/f1-25-general-discussion-en/physics-are-terrible/12960189 ; https://forums.ea.com/discussions/f1-25-general-discussion-en/fix-the-controller-tyre-wear-now/12427499 ; https://forums.ea.com/discussions/f1-25-general-discussion-en/is-wet-handling-going-to-be-fixed/12969723 ; https://forums.ea.com/blog/f1-games-game-info-hub-en/f1%C2%AE-25---community-raised-issues-last-update-june-16/12214104
- H16 ComicBook on v1.11: https://comicbook.com/gaming/news/f1-25-game-update-patch-notes-august-2025/ ; EA v1.11: https://www.ea.com/games/f1/f1-25/news/f1-25-patch-notes-v111
- H17 EA forum v1.12: https://forums.ea.com/blog/f1-games-game-info-hub-en/f1%C2%AE-25---v1-12---patch-notes/12570124
- H18 EA patch v1.12: https://www.ea.com/en/games/f1/f1-25/news/f1-25-patch-notes-v112
- H19 EA patch v1.13: https://www.ea.com/en/games/f1/f1-25/news/f1-25-patch-notes-v113
- H20 EA 2026 Season Pack v1.20: https://www.ea.com/games/f1/f1-25/news/f1-25-2026-season-pack-patch-notes-v120
- H21 EA v1.23: https://www.ea.com/en/games/f1/f1-25/news/f1-25-2026-season-pack-patch-notes-v123
- H22 EA v1.24: https://www.ea.com/en/games/f1/f1-25/news/f1-25-2026-season-pack-patch-notes-v124
- H23 EA forum v1.25 (snippet): https://forums.ea.com/blog/f1-games-game-info-hub-en/f1%C2%AE-25-2026-season-pack-%E2%80%93-v1-25-%E2%80%93-patch-notes/13694119 ; Gamereactor: https://www.gamereactor.eu/active-aero-updated-cars-no-track-layout-changes-codemasters-reveals-the-firm-information-about-f1-25s-2026-season-pack-1722813/
- H24 Review round-up: https://www.pcgamer.com/games/racing/f1-25-review/ ; https://tech.yahoo.com/gaming/articles/despite-commendable-upgrades-f1-25-150000946.html ; https://stevivor.com/reviews/f1-25-review/
- H25 EA forum roadside grip (snippet): https://forums.ea.com/discussions/f1-25-general-discussion-en/roadside-grip/13073600 ; EA Able F1 2021 simulation: https://www.ea.com/able/resources/f1-2021/steam/simulation
- H26 Braking technique: https://simracingsetup.com/ea-sports-f1/f1-25-braking-mistakes/ ; https://www.gtplanet.net/forum/threads/how-to-brake-properly-in-f1-25.432378/ ; https://www.trophi.ai/post/the-ultimate-f1-24-braking-guide
- H27 EA 2026 Season Edition tips: https://www.ea.com/games/f1/f1-25/news/f1-25-2026-season-edition-tips-and-tricks
- H28 Traxion setup guide: https://traxion.gg/f1-25-setup-guide/
- H29 F1-Fansite, 2026 cars in F1 25: https://www.f1-fansite.com/f1-column/why-f1-25s-2026-cars-feel-so-different-to-drive/
- H30 PC Gamer review: https://www.pcgamer.com/games/racing/f1-25-review/
- H31 Steering filter threads (snippets): https://forums.ea.com/discussions/f1-25-general-discussion-en/controller-handling-is-a-downgrade-/12327758 ; https://forums.ea.com/discussions/f1-25-general-discussion-en/f1-25-with-a-controller-need-to-improved/12226493
- H32 F1Laps controller settings: https://www.f1laps.com/blog/f1-25-controller-settings/
- H33 RacingGames.gg controller settings: https://racinggames.gg/article/what-are-the-best-f1-25-controller-settings
- H34 Operation Sports: https://www.operationsports.com/best-f1-25-controller-settings/ ; Sportskeeda: https://www.sportskeeda.com/gaming-tech/best-controller-settings-f1-25
- H35 EA Able F1 22 vibration/FFB: https://www.ea.com/able/resources/f1-22/steam/vibration-force
- H36 Simracingcockpit: https://simracingcockpit.gg/f1-25-wheel-settings ; Fanatec: https://www.fanatec.com/ww/en/explorer/games/f1-2024/f1-25-fanatec-recommended-settings/
- H37 Asetek (snippet): https://www.asetek.com/simsports/guides/f1-25-wheelbase-guide/ ; esports Fanatec (snippet): https://simracingsetup.com/ea-sports-f1/f1-25-fanatec-wheel-settings-esports/
- H38 F1 24 UDP client gist: https://gist.github.com/nicosingh/a8d7214392db03cea6f5ac296d8bcf1a ; EA F1 25 UDP spec: https://forums.ea.com/blog/f1-games-game-info-hub-en/f1%C2%AE-25-udp-specification/12187347
- H39 UDP spec discussion (snippet): https://forums.ea.com/discussions/f1-25-general-discussion-en/discussion-f1%c2%ae-25-udp-specification/12187351
- H40 EA Able F1 22 assists: https://www.ea.com/able/resources/f1-22/pc/assists
- H41 Racing-line colours (snippets): https://simracingsetup.com/?p=7841940 ; https://forums.ea.com/idea/f1-25-bug-reports-en/racing-line/13670118
- H42 Gamer.org assist test: https://www.gamer.org/f1-25-guide-best-assist-settings-for-competitive-racing/
- H43 F1Laps assist usage: https://www.f1laps.com/f1-25/assists/
- H44 Fanatec, assists for new players: https://www.fanatec.com/eu/en/explorer/games/gaming-tips/how-assists-help-new-players-in-f1-sim-racing-games/
- H45 FIA 2025 penalty guidelines: https://www.fia.com/sites/default/files/2025_f1_guidelines_penalty_points_overview_-_14_may_clean_0.pdf
- H46 Track-limit reports (snippets): https://forums.ea.com/idea/f1-25-bug-reports-en/canada-t3-track-limits/12423464 ; https://forums.ea.com/idea/f1-25-bug-reports-en/strict-track-limits-broken/12671477 ; https://forums.ea.com/discussions/f1-23-en/10-second-corner-cut-penalties/8345926
- H47 AI difficulty: https://simracingsetup.com/ea-sports-f1/f1-25-how-to-find-the-perfect-ai-difficulty/ ; https://forums.ea.com/idea/f1-25-bug-reports-en/ai-are-way-too-slow-on-maximum-difficulty/12219462 ; https://www.f1laps.com/f1-25/qualifying-vs-race-ai-difficulty/
- H48 F1Laps AI calculator FAQ: https://www.f1laps.com/faqs/ai-difficulty-calculator/
- H49 F1Laps difficulty comparison: https://www.f1laps.com/f1-25/difficulty-comparison/
- H50 EA Able F1 22 camera: https://www.ea.com/able/resources/f1-22/steam/camera
- H51 Camera guides (snippets): https://racinggames.gg/article/f1-25-best-camera-settings-dominate-the-track-with-optimal-views ; https://simracingsetup.com/ea-sports-f1/f1-25-cockpit-camera-settings/
- H52 EA Able F1 22 on-screen display: https://www.ea.com/able/resources/f1-22/pc/on-screen
- H53 OSD threads (snippets): https://forums.ea.com/discussions/f1-25-general-discussion-en/f1-25-2026-dlc-hud-settings/13455288 ; https://forums.ea.com/idea/f1-25-bug-reports-en/osd-customisation--optional-plank-audio/12345314
- H54 Audio reviews (snippets): https://game8.co/articles/reviews/f1-25-review ; https://www.gamereactor.eu/?p=105909 ; https://blog.playstation.com/?p=404141
- H55 Can I Play That, accessibility: https://caniplaythat.com/2025/05/29/ea-sports-f1-25-accessibility-features-revealed/

### S — F1 25 race systems, setup, telemetry
- S1 EA deep dive: https://www.ea.com/games/f1/f1-25/news/f1-25-advancements-deep-dive
- S2 EA 2026 Season Edition tips: https://www.ea.com/games/f1/f1-25/news/f1-25-2026-season-edition-tips-and-tricks
- S3 EA 2026 new cars: https://www.ea.com/games/f1/f1-25/features/26-season-update-new-cars
- S4 EA patch v1.06: https://www.ea.com/en/games/f1/f1-25/news/f1-25-patch-notes-v106
- S5 EA patch v1.23: https://www.ea.com/en/games/f1/f1-25/news/f1-25-2026-season-pack-patch-notes-v123
- S6 EA help, car setups (snippet): https://help.ea.com/en/articles/f1/f1-25/car-setups-guide/
- S7 EA forum UDP spec: https://forums.ea.com/blog/f1-games-game-info-hub-en/f1%C2%AE-25-udp-specification/12187347
- S8 Community copy of the spec header: https://raw.githubusercontent.com/p403n1x87/f1-packets/main/data/spec.h (repo https://github.com/p403n1x87/f1-packets)
- S9 F1 25 UDP parser README: https://github.com/MacManley/f1-25-udp
- S10 F1 2020 spec mirror: https://f1-2020-telemetry.readthedocs.io/en/stable/telemetry-specification.html
- S11 EA accessibility, UDP send rate: https://ea.com/able/resources/f1-2021/ps5/telemetry
- S12 Traxion handling changes: https://traxion.gg/codemasters-explains-f1-25s-extensive-car-handling-changes/
- S13 Traxion setup guide: https://traxion.gg/f1-25-setup-guide/
- S14 Traxion F1 24 ERS modes: https://traxion.gg/f1-24s-ers-modes-explained/
- S15 f1laps meta setups: https://www.f1laps.com/f1-25/setups/qatar/meta/ ; https://www.f1laps.com/f1-25/setups/monaco/meta/ ; https://www.f1laps.com/f1-25/setups/brazil/meta/
- S16 f1laps tyre wear: https://www.f1laps.com/f1-25/tyre-wear/
- S17 solox setups: https://solox.gg/f1-25-setups/
- S18 simracingsetup tyre guide (snippet): https://simracingsetup.com/ea-sports-f1/f1-25-tyre-guide/
- S19 Reviews: https://www.pcgamesn.com/f1-25/review ; https://www.the-race.com/gaming/f1-25-game-review.md
- S20 Pirelli/FIA China 2025 preview: https://tracinginsights-archive.github.io/fiahtml/html/2025_chinese_grand_prix_-_event_notes_-_pirelli_preview.html
- S21 FIA Monaco 2025 Pirelli preview: https://www.fia.com/system/files/decision-document/2025_monaco_grand_prix_-_event_notes_-_pirelli_preview.pdf
- S22 Pirelli 2019 working ranges: https://press.pirelli.com/whats-new-with-pirellis-2019-formula-1-tyres/
- S23 Pirelli slick/inter crossover: https://www.pirelli.com/global/en-ww/race/when-it-s-time-to-change-from-slick-to-wet-tyres-in-formula-1
- S24 Pirelli 2026 compounds: https://press.pirelli.com/the-range-of-compounds-for-the-2026-season-has-been-set/
- S25 Mercedes specs and PU rules: https://www.mercedesamgf1.com/f1-w16-2025-technical-specifications ; https://www.mercedesamgf1.com/facts-and-stats-power-unit-regulation-changes
- S26 2026 terms: https://www.formula1.com/en/latest/article/explained-the-new-key-terms-for-formula-1s-new-for-2026-rules.3T5BU6TC9quGcIpGzoWkY0 ; https://www.espn.com/f1/story?id=47333501
- S27 DRS: https://en.wikipedia.org/wiki/Drag_reduction_system ; https://www.autosport.com/f1/news/what-is-drs-f1-how-does-it-work/10307184/
- S28 Fuel weight: https://www.the-race.com/formula-1/how-much-is-red-bulls-f1-weight-disadvantage-costing-it.md ; https://www.autosport.com/f1/news/why-refuelling-wouldnt-improve-f1s-racing-5112531/5112531/
- S29 Damage cost: https://www.planetf1.com/news/lewis-hamilton-20-points-downforce-loss-groundhog-incident-canadian-gp
- S30 Carcass vs surface temperature: https://www.autosport.com/f1/news/the-peak-grip-tyre-secrets-that-are-key-to-f1s-qualifying-battle/10605645/
- S31 Blistering/graining glossary: https://www.f1-fansite.com/glossary/blistering/
- S32 EA forum threads (snippets, all U): https://forums.ea.com/idea/f1-25-bug-reports-en/no-tire-temperature-simulation-for-ai-cars/12678109 ; https://forums.ea.com/idea/f1-25-bug-reports-en/tyre-physics/13114293 ; https://forums.ea.com/discussions/f1-25-general-discussion-en/wrong-ers-modes/13566460 ; https://forums.ea.com/idea/f1-25-bug-reports-en/fuel-mixture-mode/12281146 ; https://forums.ea.com/discussions/f1-24-general-discussion-en/effects-and-types-of-damage-on-monoplace-in-f1-24/8342974 ; https://forums.ea.com/discussions/f1-25-general-discussion-en/discussion-f1%C2%AE-25-udp-specification/12187351/replies/12212978

### P — Real-car physics
- P1 https://www.autosport.com/f1/news/whats-new-in-f1s-2025-regulations/10701985/
- P2 https://www.motorsport.com/f1/news/what-new-f1-2025-regulations/10701974/
- P3 https://www.formula1.com/en/latest/article/from-smaller-cars-to-a-bigger-budget-cap-12-rule-changes-you-need-to-know-about-in.56uUTFhB0z5j3iZfhC0rGP
- P4 https://f1chronicle.com/2026-vs-2025-f1-rules-comparison
- P5 https://www.silverstone.co.uk/index.php/news/f1-2026-rules-and-regulations-talking-points
- P6 https://www.williamsf1.com/posts/c15945d3-034a-4d7e-b972-e1c1bf21cbef/williams-mercedes-fw45-technical-specification
- P7 https://www.astonmartinf1.com/en-GB/AMR23
- P8 Limebeer, Perantoni & Rao, Optimal control of F1 energy recovery systems (Oxford, 2016): https://ora.ox.ac.uk/objects/uuid:db0437cc-0b4f-495d-96d5-524ea4bfda5e/files/m0745125c68504d40553beb40568db35a
- P9 https://www.the-race.com/formula-1/gary-anderson-drop-this-f1-2026-rule/
- P10 https://www.formula1.com/en/latest/article/2026-regulations-explained-all-you-need-to-know-about-f1s-new-aerodynamics.7IAt0auc32UkCEFE5ypkTB
- P11 https://africa.espn.com/racing/f1/story/_/id/48090668/2026-f1-rules-whats-new-cars-how-changes-affect-racing
- P12 https://www.pirelli.com/tyres/en-au/motorsport/f1/tyres ; https://www.planetf1.com/features/f1-tyres-compounds-rules-explained
- P13 https://press.pirelli.com/the-2025-formula-1-season-in-numbers/ ; https://www.motorsport.com/f1/news/the-challenges-pirelli-faces-to-meet-f1s-2026-rules-targets/10623997/ ; https://www.autosport.com/f1/news/pirelli-abandons-c6-tyre-as-it-sets-f1-2026-compounds/10779545/
- P14 https://www.autosport.com/f1/news/pirelli-open-to-widening-f1-tyre-working-range-for-2020-season-4987246/4987246/
- P15 https://www.formula1.com/en/latest/article/the-beginners-guide-to-formula-1-tires.61SvF0Kfg29UR2SPhakDqd
- P16 https://www.pirelli.com/global/en-ww/race/racingspot/formula-1/what-s-the-deal-with-f1-s-new-18-inch-tyres--53605/
- P17 https://en.wikipedia.org/wiki/Tire_load_sensitivity
- P18 https://www.f1technical.net/forum/viewtopic.php?p=83722
- P19 https://www.autosport.com/f1/news/how-a-new-pirelli-approach-should-silence-f1s-biggest-tyre-gripe/6655446/
- P20 https://www.the-race.com/formula-1/gary-anderson-18-inch-wheels-will-give-f1-drivers-surprises/
- P21 https://www.hpacademy.com/courses/brake-system-design-and-optimization/longitudinal-tyre-forces/
- P22 https://mercedesamgf1.com/f1-w15-2024-technical-specifications
- P23 https://www.fia.com/sites/default/files/news/files/FIA-leaflet-2014-A5-light.pdf
- P24 https://f1chronicle.com/how-high-can-an-f1-engine-rev/ ; https://engineerfix.com/what-do-f1-cars-rev-to-and-why/
- P25 https://www.motorsportmagazine.com/articles/single-seaters/f1/all-the-key-aspects-changing-on-f1s-2026-engines
- P26 https://f1chronicle.com/f1-gearbox-rules-2026
- P27 https://www.jalopnik.com/2311374/how-formula-1-transmissions-engage-two-gears-dependable-three-thousand-miles/
- P28 https://www.mercedesamgf1.com/news/explained-driver-workload-during-a-lap
- P29 https://www.fia.com/sites/default/files/2025_16_ita_f1_r0_timing_racemaximumspeeds_v01.pdf ; https://www.fia.com/sites/default/files/2025_16_ita_f1_q0_timing_qualifyingsessionmaximumspeeds_v01_0.pdf
- P30 https://www.motorsportmagazine.com/articles/single-seaters/f1/how-fast-is-the-current-generation-of-f1-cars/
- P31 https://www.fia.com/sites/default/files/2025_08_mon_f1_r0_timing_racemaximumspeeds_v01.pdf
- P32 https://motorsportexplained.com/f1-accelerate-decelerate/
- P33 https://www.autosport.com/f1/news/how-fast-is-an-f1-car-top-speeds-of-f1-indycar-motogp-and-more-4980734/4980734
- P34 https://automobilemagazine.com.tr/some-braking-movements-disappear-and-the-others-become-less-intense-brembos-numbers
- P35 https://www.motorsport.com/f1/news/braking-power-whats-the-biggest-stop-of-the-formula-1-season/3221934/
- P36 https://www.autosport.com/f1/feature/9096/explaining-the-magic-of-f1-brakes
- P37 https://www.f1technical.net/news/27738
- P38 https://f1grandprix.motorionline.com/en/f1-gran-premio-ditalia-monza-banco-prova-importante-per-i-freni-brembo/ ; https://www.autobild.de/artikel/formel-1-vettels-bremsgeheimnis-12540657.html
- P39 https://thebrakereport.com/formula-1s-braking-challenge-in-vegas/
- P40 https://scuderiafans.com/gp-las-vegas-technical-breakdown-rear-wing-insights-and-first-car-images/
- P41 https://www.f1-fansite.com/glossary/brake-balance/ ; https://en.wikipedia.org/wiki/Brake_balance
- P42 https://www.autosport.com/f1/news/demystifying-formula-1-cars-brake-by-wire-systems/10754436/
- P43 https://mercedesamgf1.com/news/g-force-and-formula-one-explained
- P44 https://oversteer48.com/maggots-and-becketts/ ; https://f1chronicle.substack.com/p/silverstone-track-guide-a-corner
- P45 https://www.mercedesamgf1.com/news/feature-downforce-in-formula-one-explained
- P46 https://f1chronicle.com/2026-f1-downforce-drag-comparison
- P47 https://bosshunting.com.au/sport/f1/2022-f1-car/ ; https://issuu.com/chelseamagazines/docs/rcef122/s/14260512
- P48 https://durham-repository.worktribe.com/output/1374025/aerodynamic-analysis-of-grand-prix-cars-operating-in-wake-flows
- P49 https://scuderiafans.com/ground-effect-regulations-failed-downforce-loss-now-at-35-as-2026-f1-reset-approaches/ ; https://www.the-race.com/formula-1/exclusive-new-data-f1-aero-losses-ruining-close-racing
- P50 https://f1chronicle.com/how-much-extra-speed-does-drs-give ; https://en.wikipedia.org/wiki/Drag_reduction_system
- P51 https://www.autosport.com/f1/news/drs-ineffective-at-monza-and-baku-in-f1-2025/10762047/
- P52 https://www.formula1.com/en/latest/article/tech-tuesday-what-monza-wing-levels-tell-us-about-the-performance-of-red.7iBpXHgy2yPnyxn00mTmou ; https://www.motorsport.com/f1/news/monza-f1-wings-explained-italian-gp/4870559/
- P53 https://www.autosport.com/f1/news/the-numbers-that-reveal-f1s-aerodynamic-efficiency-improvements/10520755/
- P54 https://www.topgear.com/car-news/formula-one/what-porpoising-f1s-aerodynamic-phenomenon-explained
- P55 https://www.autosport.com/f1/news/porpoising-explained-by-the-architect-of-f1-2022s-technical-rules/10300633/
- P56 https://www.formula1.com/en/latest/article/the-beginner's-guide-to-the-2026-regulations.6j0tS0hrHG2T01tpmK6XYz
- P57 https://www.the-race.com/formula-1/gary-anderson-f1s-engine-numbers-still-dont-add-up/
- P58 https://www.autosport.com/f1/news/the-data-that-reveals-how-different-spa-is-under-f1s-2026-rules/10840075/
- P59 https://www.planetf1.com/f1-data/2026-f1-rules-monza-temple-of-speed
- P60 https://traxion.gg/codemasters-explains-f1-25s-extensive-car-handling-changes/ ; https://www.ea.com/games/f1/f1-25/news/f1-25-advancements-deep-dive
- P61 https://www.formula1.com/en/latest/article/ferrari-sf15-t-monaco-steering-modifications.2VI1MigPJ4tIvcrdtRNiiw
- P62 https://www.motorsport.com/f1/news/monaco-grand-prix-the-latest-tech-stories/3217923/

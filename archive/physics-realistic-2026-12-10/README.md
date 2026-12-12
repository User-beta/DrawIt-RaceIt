# Archived: realistic vehicle physics (2026-12-10)

A snapshot of the first Phase 4 vehicle model, kept because the user may want it again later. It is
**not built**: nothing in CMakeLists.txt points here.

Why it was archived: the user found the driving "far too realistic" and asked for Standard handling to
match ApexDrawn's simpler, arcade-leaning feel instead (see docs/PLAN.md, "Formula handling (beta)").

## What it is

- `game/vehicle/car.h/.cpp`: a rigid body on four raycast spring/damper wheels, with:
  - per-wheel tyre forces from slip ratio and slip angle, combined slip and load sensitivity;
  - downforce that depends on speed and ride height, plus drag;
  - an engine torque curve, gears, a differential, and on/off ABS, traction control, stability and
    steering help.
  - Two handling levels in one deterministic 120 Hz core: **Standard** and **FormulaBeta**.
  - Three car classes: Formula, Kart and Rally.
- `game/vehicle/ground.h/.cpp`: the ground/wall interface and the surface grip table.
- `game/vehicle/autopilot.h/.cpp`: a speed-profile and pure-pursuit driver, used by the headless lap
  tests.
- `tests/test_vehicle.cpp`: acceleration, top speed, braking, cornering, determinism and stability
  tests.

Starting values and their sources are in `docs/research/F1-25-DRIVING.md` (public sources only).

## Bringing it back

Copy the files over `game/vehicle/` and `tests/`. The API may have changed since this snapshot, so
check `car.h` against the callers: `game/race/drive_session.*` and `game/drive_test.cpp`.

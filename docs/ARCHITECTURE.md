# Architecture

## Rules

- Everything is our own code. Platform APIs (Win32, Direct3D, XAudio2, DirectWrite, WIC; later UIKit,
  Metal, the Android NDK) are fine; third-party libraries are not.
- C++20 used in a C-like way: no exceptions, no RTTI, no standard containers. Plain structs, free
  functions, our own `Array`, `StrBuf`, `HashMap64` and `Arena`.
- The portable code (`engine/`, `game/`) never includes an OS header. It talks to the system only
  through `engine/platform.h` and to the GPU only through `engine/gfx/gfx.h`. A new platform implements
  those two files and nothing else changes.

## Layers

```
game/            screens, settings, themes, sounds         (portable)
engine/ui        immediate-mode widgets, glyph atlas         (portable)
engine/gfx       2D batch renderer on top of gfx.h           (portable)
engine/audio     mixer and synthesiser                       (portable)
engine/input     events -> per-frame state                   (portable)
engine/io        JSON                                        (portable)
engine/math      vectors, matrices, quaternions, random      (portable)
engine/base      memory, arrays, strings, hash map, log      (portable)
---------------------------------------------------------------------
platform/win32   window + loop, D3D11, XAudio2, DirectWrite, XInput, WIC, files
```

## Frame

1. The platform pumps window messages and turns them into `input::Event`s, then polls the controllers.
2. `game_frame(dt)` calls `input::begin_frame()`, lays out and draws the current screen with `ui::`
   widgets into a `draw2d::Canvas`, then renders the canvas.
3. The platform presents the frame (VSync or a frame cap from the settings).

## Coordinates and conventions

- World space: right-handed, +Y up. Matrices are column-major and multiply column vectors.
  Projections map depth to 0..1; a reversed infinite projection is available for large scenes.
- Interface: pixels with the origin at the top left. Sizes in the code are written in points and
  converted with `ui::pt()`, which includes the monitor DPI, the player's interface size and a
  shrink-to-fit factor for small windows.
- Colours: `Color` is packed RGBA8 (red in the low byte); `hex(0xRRGGBBAA)` builds one from a hex code.
  The interface is blended in gamma space with premultiplied alpha.

## Text

Glyphs are rasterised by the OS (DirectWrite on Windows) from fonts that ship with the OS (Segoe UI,
Bahnschrift), cached in one 2048 x 2048 coverage atlas and drawn as quads. No font files are shipped.

## Testing

- `drawit_tests.exe`: unit tests of the portable core.
- `DrawIt-RaceIt.exe --render-test out.png ...`: draws screens without a window (also with the WARP
  software rasteriser on CI) and saves PNGs, which are checked by eye and uploaded by CI.

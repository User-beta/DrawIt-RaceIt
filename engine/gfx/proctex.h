// Procedural surface textures, generated on the CPU at start-up (no image files). Every texture
// tiles seamlessly; the renderer uploads them with mipmaps, one per MeshMaterial value.
//
// UV convention for mesh builders: u runs across a strip (across the road, kerb or line; up a
// barrier from its foot to its top) and v runs along it (along the track). A texture covers one
// repeat of metres_per_repeat() metres in both directions unless noted below.
//   Asphalt  fine grain, aggregate specks and faint large patches
//   Kerb     one red and one white block along v (v 0..0.5 red, 0.5..1 white), darker edges at u 0 / 1
//   Grass    two-tone green noise with blade detail
//   Gravel   packed pebbles
//   Dirt     brown earth with small stones
//   Barrier  u 0..0.55 a stack of tyres, u 0.55..1 a steel guard rail; one post at v = 0
//   Line     white paint with a little wear
//   CarBody  near-white with a faint orange peel (the paint colour comes from the vertex colour);
//            alpha = metallic flakes (the shader makes them sparkle)
//   CarDark  satin black plastic with a fine grain
//   CarGlass dark tinted glass
//   Plain    white (vertex colour only)
//   CarCarbon 2x2 twill carbon weave, 16 tows per repeat; alpha = fibre sheen
//   CarMetal brushed metal, streaks along u
//   CarChrome near-white, smooth
//   CarRubber tyre, mapped once around a 1/8 of the circumference in u. v across the tyre: 0..0.5 a
//            slick (sidewall 0..0.11, tread 0.11..0.39, sidewall 0.39..0.5), 0.5..1 a treaded gravel
//            tyre with the same layout. Sidewalls carry raised bands and blocks, no lettering.
//   CarLight lens with small reflector cells
//   CarDecal race number digits, a 5 x 4 grid of cells (u 0.2 wide, v 0.25 high): rows 0-1 black
//            digits 0-4 / 5-9 on white, rows 2-3 white digits on black (tinted by the vertex colour)
//   CarSuit  fine fabric weave
//   Foliage  overlapping leaves, near-white (the vertex colour makes them green)
//   Facade   one bay (u) by one floor (v, v = 0 at the floor's top) of a wall with a window; alpha = 1
//            on the glass (the renderer makes only the glass shiny)
//   Cladding corrugated metal panels, ribs along v
//   Roof     staggered tile rows along u (10 rows per repeat)
//   Railbed  ballast, u 0..1 across a 3.2 m bed, five sleepers per repeat along v
//   Concrete cast concrete with faint stains
#pragma once

#include "mesh_data.h"

namespace proctex {

struct Image {
    i32 width = 0, height = 0;
    Array<u32> pixels;  // RGBA8 (byte 0 = red), sRGB-encoded colour, rows from the top; alpha is
                        // linear (255 for ground materials, a mask for some car materials)
};

// CarDecal glyph layout: glyph height / cell height, glyph width / height, stroke width / height.
constexpr f32 DECAL_GLYPH_H = 0.78f;
constexpr f32 DECAL_GLYPH_ASPECT = 0.62f;
constexpr f32 DECAL_STROKE = 0.15f;

// Texture rectangle (u0, v0, u1, v1) of digit 0..9 in the CarDecal texture; dark = white digit on black.
// The rectangle is the glyph's cell narrowed to the glyph (width / height about 0.6). Header-only so
// that mesh builders can use it without the renderer.
inline void decal_digit_rect(int digit, bool dark, f32 out[4]) {
    digit = digit < 0 ? 0 : digit > 9 ? 9 : digit;
    int col = digit % 5, row = digit / 5 + (dark ? 2 : 0);
    f32 cx = ((f32)col + 0.5f) * 0.2f;
    f32 half = 0.5f * DECAL_GLYPH_ASPECT * DECAL_GLYPH_H * 0.25f + 0.5f * DECAL_STROKE * DECAL_GLYPH_H * 0.25f + 0.004f;
    out[0] = cx - half;
    out[1] = (f32)row * 0.25f;
    out[2] = cx + half;
    out[3] = (f32)(row + 1) * 0.25f;
}

// Texture edge length in pixels that the renderer uses for this material (a power of two).
i32 default_size(MeshMaterial m);
// Suggested world size of one texture repeat in metres (for builders that map UVs from metres).
f32 metres_per_repeat(MeshMaterial m);
// Fills out with a size x size texture (size must be a power of two, 8..2048). Deterministic.
void generate(MeshMaterial m, i32 size, Image* out);

}  // namespace proctex

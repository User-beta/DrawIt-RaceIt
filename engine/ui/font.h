// Text rendering: glyphs come from the OS rasteriser and are cached in one texture atlas.
#pragma once

#include "../gfx/draw2d.h"

namespace font {

enum FontId : u32 {
    UI = 0,        // body text
    UI_BOLD,       // labels, buttons
    DISPLAY,       // condensed headings and numbers
    DISPLAY_BOLD,  // logo and big titles
    FONT_COUNT
};

struct Metrics {
    f32 ascent = 0;
    f32 descent = 0;
    f32 line_height = 0;
};

void init();
void shutdown();
void begin_frame();  // starts over with an empty atlas when it filled up during the last frame

Metrics metrics(FontId font, f32 px);
f32 measure(FontId font, f32 px, Str text, bool tabular_digits = false);
// Draws one line with the top of its line box at pos.y. Returns the advance width.
f32 draw(draw2d::Canvas* cv, FontId font, f32 px, Vec2 pos, Color color, Str text, bool tabular_digits = false);
// Splits text into lines that fit max_width (breaks at spaces, keeps explicit newlines).
void wrap(FontId font, f32 px, Str text, f32 max_width, Array<Str>* lines);
// Byte index in text closest to x (for text cursors).
usize hit_index(FontId font, f32 px, Str text, f32 x);

gfx::Texture atlas_texture();

}  // namespace font

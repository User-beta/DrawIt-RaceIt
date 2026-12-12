// Scripted input for headless test runs (--input-script <file>), so interaction can be tested
// without a person: drawing on the editor canvas, clicking buttons, typing, shortcuts.
//
// One command per line; '#' starts a comment. Coordinates are interface points from the window's
// top-left (multiplied by the interface scale), or percentages of the window with a '%' suffix.
//   wait <frames>
//   move <x> <y>
//   down [left|right|middle]          up [left|right|middle]
//   click <x> <y> [button]            press and release on the next frame
//   drag <x1> <y1> <x2> <y2> [steps] [button]
//   path [button] <x> <y> <x> <y> ... press at the first point, move through the rest, release
//   wheel <x> <y> <notches>
//   key <combo>                       e.g. ctrl+z, ctrl+shift+z, delete, f, escape
//   keydown <key>   keyup <key>       hold a key (e.g. up, left) over several frames
//   focuslost                         as if the window lost the keyboard focus
//   type <text>                       the rest of the line
//   shot <file.png>                   saves the frame after it is drawn
#pragma once

#include "../engine/base/str.h"

bool input_script_load(Str path);
bool input_script_active();   // loaded and not finished yet
// Call once per frame before input::begin_frame(). width / height in pixels, scale = interface scale.
void input_script_step(f32 width, f32 height, f32 scale);
// After the frame is drawn: returns true (and the path) if this frame should be saved as a PNG.
bool input_script_take_shot(StrBuf* path);

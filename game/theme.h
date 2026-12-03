// Colour themes of the game (our own palettes).
#pragma once

#include "../engine/ui/ui.h"

struct ThemeInfo {
    const char* name;
    ui::Theme theme;
};

u32 theme_count();
const ThemeInfo& theme_info(u32 index);

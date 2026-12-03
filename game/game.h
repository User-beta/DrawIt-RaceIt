// Shared state of the game shell: screens, navigation and common drawing helpers.
#pragma once

#include "../engine/gfx/draw2d.h"
#include "../engine/ui/ui.h"

enum class ScreenId : u8 { Home, Settings, Gallery, ComingSoon };

struct ComingSoonInfo {
    const char* title = "";
    const char* text = "";
    ui::Icon icon = ui::Icon::Flag;
};

void go_to(ScreenId screen);
void go_back();
ScreenId current_screen();
void show_coming_soon(const char* title, const char* text, ui::Icon icon);
const ComingSoonInfo& coming_soon_info();

// Screen functions (game/screens/*.cpp). Each draws and handles one frame.
void screen_home(Rect area);
void screen_settings(Rect area);
void screen_gallery(Rect area);
void screen_coming_soon(Rect area);

// Common pieces
void draw_background(Rect area, bool with_grid);
// Header row with a back button and a title; returns the remaining area.
Rect screen_header(Rect area, const char* title, bool* back_clicked);
Rect screen_margins(Rect area);

// Interface sounds (game/sounds.cpp)
void sounds_init();
void sound_ui(ui::Sound s);
void sound_test();

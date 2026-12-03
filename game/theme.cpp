#include "theme.h"

namespace {

ui::Theme night_track() {
    ui::Theme t;
    t.dark = true;
    t.bg_top = hex(0x0B1020FF);
    t.bg_bottom = hex(0x131C31FF);
    t.grid = hex(0xFFFFFF09);
    t.panel = hex(0x161E33FF);
    t.panel_alt = hex(0x10172AFF);
    t.raised = hex(0x212B46FF);
    t.line = hex(0x2E3A58FF);
    t.line_soft = hex(0x232D48FF);
    t.ink = hex(0xEEF2FAFF);
    t.soft = hex(0xA9B4CCFF);
    t.dim = hex(0x7D89A5FF);
    t.faint = hex(0x56617CFF);
    t.accent = hex(0xB6F23AFF);
    t.accent_ink = hex(0x0F1A02FF);
    t.accent2 = hex(0xFF5D73FF);
    t.good = hex(0x3DDC97FF);
    t.warn = hex(0xFFC247FF);
    t.bad = hex(0xFF5A5AFF);
    t.info = hex(0x4DA3FFFF);
    t.shadow = hex(0x02040AFF);
    return t;
}

ui::Theme paper_pit() {
    ui::Theme t;
    t.dark = false;
    t.bg_top = hex(0xF5F2EBFF);
    t.bg_bottom = hex(0xE8E3D6FF);
    t.grid = hex(0x2A2F4A10);
    t.panel = hex(0xFFFFFFFF);
    t.panel_alt = hex(0xF2EEE5FF);
    t.raised = hex(0xF7F4EDFF);
    t.line = hex(0xD6CFBFFF);
    t.line_soft = hex(0xE5DFD2FF);
    t.ink = hex(0x1B1E27FF);
    t.soft = hex(0x4F566AFF);
    t.dim = hex(0x767D90FF);
    t.faint = hex(0xA3A8B6FF);
    t.accent = hex(0xE3262EFF);
    t.accent_ink = hex(0xFFFFFFFF);
    t.accent2 = hex(0x1F4FD8FF);
    t.good = hex(0x1E9E5AFF);
    t.warn = hex(0xC98A00FF);
    t.bad = hex(0xD7263DFF);
    t.info = hex(0x2563EBFF);
    t.shadow = hex(0x6B5E45FF);
    return t;
}

ui::Theme neon_lap() {
    ui::Theme t;
    t.dark = true;
    t.bg_top = hex(0x0C0A1DFF);
    t.bg_bottom = hex(0x18122FFF);
    t.grid = hex(0xFFFFFF0A);
    t.panel = hex(0x1A1535FF);
    t.panel_alt = hex(0x130F29FF);
    t.raised = hex(0x261F4AFF);
    t.line = hex(0x372E64FF);
    t.line_soft = hex(0x2B2452FF);
    t.ink = hex(0xF1EEFFFF);
    t.soft = hex(0xB3ABD6FF);
    t.dim = hex(0x857DAAFF);
    t.faint = hex(0x5D567FFF);
    t.accent = hex(0x22E4D3FF);
    t.accent_ink = hex(0x032220FF);
    t.accent2 = hex(0xFF4FD8FF);
    t.good = hex(0x3BE08FFF);
    t.warn = hex(0xFFC85AFF);
    t.bad = hex(0xFF5C7AFF);
    t.info = hex(0x6AA8FFFF);
    t.shadow = hex(0x04020CFF);
    return t;
}

ThemeInfo g_themes[3];
bool g_ready = false;

void ensure() {
    if (g_ready) return;
    g_themes[0] = {"Night Track", night_track()};
    g_themes[1] = {"Paper Pit", paper_pit()};
    g_themes[2] = {"Neon Lap", neon_lap()};
    g_ready = true;
}

}  // namespace

u32 theme_count() { return 3; }

const ThemeInfo& theme_info(u32 index) {
    ensure();
    return g_themes[index < 3 ? index : 0];
}

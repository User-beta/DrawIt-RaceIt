// Xbox-style controllers through XInput (xinput1_4.dll, part of Windows 8 and newer).
#include "win32_internal.h"

#include <xinput.h>

#include "../../engine/input/input.h"
#include "../../engine/math/math.h"

namespace {

typedef DWORD(WINAPI* GetStateFn)(DWORD, XINPUT_STATE*);

struct State {
    bool loaded = false;
    GetStateFn get_state = nullptr;
    bool connected[input::MAX_GAMEPADS] = {};
    f64 next_probe[input::MAX_GAMEPADS] = {};
};

State g;

void load() {
    g.loaded = true;
    HMODULE dll = LoadLibraryW(L"xinput1_4.dll");
    if (!dll) dll = LoadLibraryW(L"xinput9_1_0.dll");
    if (dll) g.get_state = (GetStateFn)(void*)GetProcAddress(dll, "XInputGetState");
}

f32 stick(SHORT v) { return v < 0 ? (f32)v / 32768.0f : (f32)v / 32767.0f; }

void radial_deadzone(f32* x, f32* y, f32 dz) {
    f32 len = sqrtf(*x * *x + *y * *y);
    if (len < dz) {
        *x = *y = 0;
        return;
    }
    f32 scaled = Min(1.0f, (len - dz) / (1.0f - dz));
    *x = *x / len * scaled;
    *y = *y / len * scaled;
}

}  // namespace

namespace win32 {

void gamepad_poll() {
    if (!g.loaded) load();
    if (!g.get_state) return;
    f64 now = plat::now_seconds();
    for (u32 i = 0; i < input::MAX_GAMEPADS; i++) {
        // Asking for a missing controller is slow, so probe empty slots only once a second.
        if (!g.connected[i] && now < g.next_probe[i]) continue;
        XINPUT_STATE xs = {};
        input::GamepadState s;
        if (g.get_state(i, &xs) != ERROR_SUCCESS) {
            g.connected[i] = false;
            g.next_probe[i] = now + 1.0;
            input::set_gamepad(i, s);
            continue;
        }
        g.connected[i] = true;
        const XINPUT_GAMEPAD& p = xs.Gamepad;
        s.connected = true;
        s.lx = stick(p.sThumbLX);
        s.ly = stick(p.sThumbLY);
        s.rx = stick(p.sThumbRX);
        s.ry = stick(p.sThumbRY);
        radial_deadzone(&s.lx, &s.ly, 0.24f);
        radial_deadzone(&s.rx, &s.ry, 0.27f);
        s.lt = p.bLeftTrigger > 30 ? (f32)(p.bLeftTrigger - 30) / 225.0f : 0.0f;
        s.rt = p.bRightTrigger > 30 ? (f32)(p.bRightTrigger - 30) / 225.0f : 0.0f;
        WORD b = p.wButtons;
        u32 out = 0;
        if (b & XINPUT_GAMEPAD_A) out |= input::GP_A;
        if (b & XINPUT_GAMEPAD_B) out |= input::GP_B;
        if (b & XINPUT_GAMEPAD_X) out |= input::GP_X;
        if (b & XINPUT_GAMEPAD_Y) out |= input::GP_Y;
        if (b & XINPUT_GAMEPAD_LEFT_SHOULDER) out |= input::GP_LB;
        if (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) out |= input::GP_RB;
        if (b & XINPUT_GAMEPAD_BACK) out |= input::GP_BACK;
        if (b & XINPUT_GAMEPAD_START) out |= input::GP_START;
        if (b & XINPUT_GAMEPAD_LEFT_THUMB) out |= input::GP_LSTICK;
        if (b & XINPUT_GAMEPAD_RIGHT_THUMB) out |= input::GP_RSTICK;
        if (b & XINPUT_GAMEPAD_DPAD_UP) out |= input::GP_UP;
        if (b & XINPUT_GAMEPAD_DPAD_DOWN) out |= input::GP_DOWN;
        if (b & XINPUT_GAMEPAD_DPAD_LEFT) out |= input::GP_LEFT;
        if (b & XINPUT_GAMEPAD_DPAD_RIGHT) out |= input::GP_RIGHT;
        s.buttons = out;
        input::set_gamepad(i, s);
    }
}

}  // namespace win32

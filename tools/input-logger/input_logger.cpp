// DrawIt-RaceIt input logger (development tool, not part of the game).
//
// Records when driving keys go down and up, with millisecond wall-clock times, so a screen recording
// of another driving game can be lined up with exactly what was pressed. Only the keys listed in
// KEYS are recorded; everything else (typing, passwords, shortcuts) is ignored and never stored.
//
// Output: <Videos>\Captures\input-log-YYYYMMDD-HHMMSS.csv with
//   local_time,ms_since_start,key,event
// Stop with Ctrl+C or by closing the window.
//
// Build: clang++ -std=c++20 -O2 input_logger.cpp -static -fuse-ld=lld -luser32 -lshell32 -lole32 -luuid -o DrawIt-InputLogger.exe
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>

namespace {

struct KeyName {
    DWORD vk;
    const char* name;
};

const KeyName KEYS[] = {
    {'W', "W"}, {'A', "A"}, {'S', "S"}, {'D', "D"}, {'Q', "Q"}, {'E', "E"}, {'R', "R"}, {'C', "C"},
    {'B', "B"}, {'N', "N"}, {'M', "M"}, {'H', "H"},
    {VK_UP, "Up"}, {VK_DOWN, "Down"}, {VK_LEFT, "Left"}, {VK_RIGHT, "Right"},
    {VK_SPACE, "Space"}, {VK_ESCAPE, "Esc"}, {VK_RETURN, "Enter"},
    {VK_LSHIFT, "LShift"}, {VK_RSHIFT, "RShift"}, {VK_LCONTROL, "LCtrl"}, {VK_RCONTROL, "RCtrl"},
    {VK_F9, "F9-marker"},
};

FILE* g_out = nullptr;
bool g_down[256] = {};
LARGE_INTEGER g_freq, g_start;
unsigned g_events = 0;

const char* key_name(DWORD vk) {
    for (const KeyName& k : KEYS)
        if (k.vk == vk) return k.name;
    return nullptr;
}

void write_event(const char* name, bool down) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    double ms = (double)(now.QuadPart - g_start.QuadPart) * 1000.0 / (double)g_freq.QuadPart;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(g_out, "%02u:%02u:%02u.%03u,%.1f,%s,%s\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, ms, name,
            down ? "down" : "up");
    fflush(g_out);
    g_events++;
    char title[96];
    snprintf(title, sizeof(title), "Input logger - recording (%u key events) - Ctrl+C to stop", g_events);
    SetConsoleTitleA(title);
}

LRESULT CALLBACK hook(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)lp;
        const char* name = key_name(k->vkCode);
        if (name && k->vkCode < 256) {
            bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;
            // Held keys repeat their "down"; only changes are recorded.
            if (down != g_down[k->vkCode]) {
                g_down[k->vkCode] = down;
                write_event(name, down);
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

BOOL WINAPI on_close(DWORD) {
    if (g_out) {
        fflush(g_out);
        fclose(g_out);
        g_out = nullptr;
    }
    return FALSE;  // let Windows end the process
}

}  // namespace

int main() {
    wchar_t videos[MAX_PATH] = L".";
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &known))) {
        lstrcpynW(videos, known, MAX_PATH);
        CoTaskMemFree(known);
    }
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    swprintf(dir, MAX_PATH, L"%ls\\Captures", videos);
    CreateDirectoryW(dir, nullptr);
    SYSTEMTIME st;
    GetLocalTime(&st);
    swprintf(path, MAX_PATH, L"%ls\\input-log-%04u%02u%02u-%02u%02u%02u.csv", dir, st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute, st.wSecond);
    g_out = _wfopen(path, L"w");
    if (!g_out) {
        fwprintf(stderr, L"Could not create %ls\n", path);
        Sleep(5000);
        return 1;
    }
    fprintf(g_out, "# DrawIt-RaceIt input logger. Started %04u-%02u-%02u %02u:%02u:%02u.%03u local time.\n", st.wYear,
            st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    fprintf(g_out, "local_time,ms_since_start,key,event\n");
    fflush(g_out);
    QueryPerformanceFrequency(&g_freq);
    QueryPerformanceCounter(&g_start);
    SetConsoleCtrlHandler(on_close, TRUE);

    HHOOK h = SetWindowsHookExW(WH_KEYBOARD_LL, hook, GetModuleHandleW(nullptr), 0);
    if (!h) {
        fwprintf(stderr, L"Could not start the keyboard hook (error %lu)\n", GetLastError());
        Sleep(5000);
        return 1;
    }
    wprintf(L"DrawIt-RaceIt input logger\n\n");
    wprintf(L"Recording driving keys only (WASD, arrows, Space, Q/E, R, C, B, N, M, H, Shift, Ctrl, Esc, Enter, F9).\n");
    wprintf(L"Nothing else you type is recorded.\n\n");
    wprintf(L"Saving to: %ls\n\n", path);
    wprintf(L"Tip: press F9 once right after you start the screen recording, so the two line up exactly.\n");
    wprintf(L"Stop with Ctrl+C or close this window.\n");
    SetConsoleTitleW(L"Input logger - recording (0 key events) - Ctrl+C to stop");

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    UnhookWindowsHookEx(h);
    on_close(0);
    return 0;
}

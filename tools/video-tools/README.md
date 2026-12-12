# Driving measurement tools (development only)

Used to measure another game's driving behaviour (ApexDrawn, as a reference for the feel of our
Standard handling) from a screen recording, without touching that game's files or code. None of
this is part of the game or the installer.

| Tool | What it does |
|---|---|
| `../input-logger/input_logger.cpp` → `DrawIt-InputLogger.exe` | Logs when driving keys go down/up (only driving keys; everything else is ignored) to `Videos\Captures\input-log-*.csv`. F9 = sync marker. |
| `video_frames.cpp` → `video_frames.exe` | Media Foundation + WIC. `info`, `extract` (frames as `f_<ms>.png`, with `--fps`, `--from`, `--to`, `--crop x,y,w,h`, `--scale`), `maketest` (a test video with a counting number). |
| `read_numbers.ps1` | Reads the number in each frame (a cropped speedometer) with the text recognition built into Windows and writes `time_ms,value,raw_text`. Light digits on a dark HUD. |

Build (MSYS2 UCRT64 clang; outputs go to the git-ignored `local/tools/`):

```
clang++ -std=c++20 -O2 tools/input-logger/input_logger.cpp -static -fuse-ld=lld -luser32 -lshell32 -lole32 -luuid -o local/tools/DrawIt-InputLogger.exe
clang++ -std=c++20 -O2 -municode tools/video-tools/video_frames.cpp -static -fuse-ld=lld -lmfplat -lmfreadwrite -lmfuuid -lole32 -lwindowscodecs -lgdi32 -luuid -lshlwapi -lpropsys -o local/tools/video_frames.exe
```

Typical use:

```
video_frames info capture.mp4
video_frames extract capture.mp4 frames-full --fps 1                       # find the speedometer position
video_frames extract capture.mp4 speed --fps 30 --crop 900,620,200,80      # just the speed digits
powershell -ExecutionPolicy Bypass -File tools/video-tools/read_numbers.ps1 -Frames speed -Out speed.csv
```

Tested with `maketest`: 29 of 30 frames read exactly; only a lone "0" at a standstill was missed.

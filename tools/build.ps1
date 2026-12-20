# Builds DrawIt-RaceIt with MSYS2 UCRT64 clang + CMake + Ninja.
#
#   .\tools\build.ps1              -> build\release\DrawIt-RaceIt.exe
#   .\tools\build.ps1 -Debug       -> build\debug\DrawIt-RaceIt.exe (shader hot reload, asserts)
#   .\tools\build.ps1 -Test        build, then run the unit tests and a headless render test
#   .\tools\build.ps1 -Run         build and start the game
#   .\tools\build.ps1 -Clean       delete the build folder first
#   .\tools\build.ps1 -Version 1.2.3   build as another version into build\release-1.2.3 (update test)
param(
    [string]$Version = '',
    [switch]$Debug,
    [switch]$Test,
    [switch]$Run,
    [switch]$Clean,
    [switch]$Warp   # render tests with the software rasteriser (as on CI)
)
$ErrorActionPreference = 'Stop'

$ucrt = @('C:\msys64\ucrt64\bin', (Join-Path $env:LOCALAPPDATA 'msys64\ucrt64\bin')) |
    Where-Object { Test-Path (Join-Path $_ 'clang++.exe') } | Select-Object -First 1
if (-not $ucrt) {
    throw 'MSYS2 UCRT64 clang not found. Install it with: C:\msys64\usr\bin\pacman.exe -S --needed mingw-w64-ucrt-x86_64-clang mingw-w64-ucrt-x86_64-lld mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja'
}
$env:PATH = "$ucrt;$env:PATH"

$root = Split-Path $PSScriptRoot -Parent
$type = if ($Debug) { 'Debug' } else { 'Release' }
$build = Join-Path $root ('build\' + $type.ToLower() + $(if ($Version) { "-$Version" } else { '' }))
if ($Clean -and (Test-Path $build)) { Remove-Item -Recurse -Force $build }

cmake -S $root -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$type" -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_RC_COMPILER=windres "-DDRAWIT_VERSION_OVERRIDE=$Version"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
cmake --build $build
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$exe = Join-Path $build 'DrawIt-RaceIt.exe'
Write-Host "Built $exe"

if ($Test) {
    & (Join-Path $build 'drawit_tests.exe')
    if ($LASTEXITCODE -ne 0) { Write-Host 'Unit tests failed' -ForegroundColor Red; exit $LASTEXITCODE }

    $out = Join-Path $root 'out\render-tests'
    New-Item -ItemType Directory -Force $out | Out-Null
    $userDir = Join-Path $out 'user'
    $cases = @(
        @{ name = 'home-100';       args = @('--screen', 'home', '--size', '1280x720', '--scale', '1') },
        @{ name = 'home-175';       args = @('--screen', 'home', '--size', '2240x1260', '--scale', '1.75') },
        @{ name = 'settings-100';   args = @('--screen', 'settings', '--size', '1280x720', '--scale', '1') },
        @{ name = 'settings-driving-175'; args = @('--screen', 'settings', '--tab', '2', '--size', '2240x1260', '--scale', '1.75') },
        @{ name = 'gallery-light';  args = @('--screen', 'gallery', '--size', '1280x720', '--scale', '1', '--theme', '1') },
        @{ name = 'home-neon-small'; args = @('--screen', 'home', '--size', '960x600', '--scale', '1', '--theme', '2') },
        @{ name = 'circuits-100';   args = @('--screen', 'tracks', '--track', 'montecarlo', '--size', '1280x720', '--scale', '1') },
        @{ name = 'circuits-175';   args = @('--screen', 'tracks', '--track', 'nordschleife', '--size', '2240x1260', '--scale', '1.75') },
        @{ name = 'home-update-175'; args = @('--screen', 'home', '--size', '2240x1260', '--scale', '1.75', '--update-preview', '0.0.4') },
        # What's new popup (as after an update from 0.1.6) and the update log.
        @{ name = 'whats-new-100';  args = @('--screen', 'home', '--size', '1280x720', '--scale', '1', '--whats-new', '0.1.6') },
        @{ name = 'update-log-175'; args = @('--screen', 'updates', '--size', '2240x1260', '--scale', '1.75') },
        @{ name = 'editor-gp-100';  args = @('--screen', 'editor', '--size', '1280x720', '--scale', '1', '--generator', 'gp', '--seed', '3') },
        @{ name = 'editor-rally-175'; args = @('--screen', 'editor', '--size', '2240x1260', '--scale', '1.75', '--generator', 'rally', '--seed', '2') },
        @{ name = 'editor-street-narrow'; args = @('--screen', 'editor', '--size', '960x600', '--scale', '1', '--generator', 'street', '--seed', '5') },
        # Scripted: draws a loop with the mouse, then switches to the Dots tool.
        @{ name = 'editor-draw-100'; args = @('--screen', 'editor', '--size', '1280x720', '--scale', '1', '--input-script', (Join-Path $root 'tests\scripts\editor-draw.txt')) },
        # Driving: the autopilot drives a generated track; the frame is saved after --frames frames (60 per second).
        @{ name = 'drive-chase-100'; args = @('--screen', 'drive', '--generator', 'gp', '--seed', '3', '--autopilot', '--camera', 'chase', '--frames', '840', '--size', '1280x720', '--scale', '1') },
        @{ name = 'drive-cockpit-175'; args = @('--screen', 'drive', '--generator', 'gp', '--seed', '3', '--autopilot', '--camera', 'cockpit', '--frames', '660', '--size', '2240x1260', '--scale', '1.75') },
        @{ name = 'drive-pause-100'; args = @('--screen', 'drive', '--generator', 'gp', '--seed', '3', '--autopilot', '--frames', '2', '--size', '1280x720', '--scale', '1', '--input-script', (Join-Path $root 'tests\scripts\drive-pause.txt')) },
        @{ name = 'drive-rally-100'; args = @('--screen', 'drive', '--generator', 'rally', '--seed', '2', '--autopilot', '--camera', 'tv', '--frames', '780', '--size', '1280x720', '--scale', '1') }
    )
    $failed = 0
    foreach ($c in $cases) {
        $png = Join-Path $out ($c.name + '.png')
        if (Test-Path $png) { Remove-Item $png }
        $a = @('--render-test', $png, '--user-dir', $userDir) + $c.args
        if ($Warp) { $a += '--warp' }
        $p = Start-Process -FilePath $exe -ArgumentList ($a | ForEach-Object { '"' + $_ + '"' }) -Wait -PassThru -NoNewWindow
        if ($p.ExitCode -ne 0 -or -not (Test-Path $png)) {
            Write-Host "Render test $($c.name) failed (exit $($p.ExitCode))" -ForegroundColor Red
            $failed++
        } else {
            Write-Host "Render test $($c.name): $png"
        }
    }
    if ($failed) { exit 1 }

    # Headless drive test: the autopilot drives each case twice through the game's own session code.
    # Every lap (or the rally stage) must be completed, and both runs must end in the same car state
    # hash (the driving is deterministic).
    $dout = Join-Path $root 'out\drive-tests'
    New-Item -ItemType Directory -Force $dout | Out-Null
    $drives = @(
        @{ name = 'gp3-standard'; args = @('--generator', 'gp', '--seed', '3', '--handling', 'standard') },
        @{ name = 'gp3-beta';     args = @('--generator', 'gp', '--seed', '3', '--handling', 'beta') },
        @{ name = 'kart5';        args = @('--generator', 'kart', '--seed', '5') },
        @{ name = 'rally2';       args = @('--generator', 'rally', '--seed', '2') },
        # A figure-8: the crossing must not confuse the track position or the lap count.
        @{ name = 'figure8';      args = @('--track-file', (Join-Path $root 'tests/tracks/figure8.json')) },
        # Real circuits with their real elevation (detail files): Spa's climbs and the Nordschleife.
        @{ name = 'spa';          args = @('--circuit', 'francorchamps') },
        @{ name = 'nordschleife'; args = @('--circuit', 'nordschleife') },
        # Suzuka crosses itself (real bridge) and has underpasses under the track.
        @{ name = 'suzuka';       args = @('--circuit', 'suzuka') },
        # Scripted: backwards over the start line (no lap), the R reset, then the autopilot.
        @{ name = 'gp3-reverse-reset'; args = @('--generator', 'gp', '--seed', '3', '--script', (Join-Path $root 'tests\scripts\drive-reverse-reset.txt'));
           expect = '^lap 1 \S+ invalid, lap 2 \S+ valid$' }
    )
    foreach ($d in $drives) {
        $hashes = @()
        foreach ($pass in 1, 2) {
            $rep = Join-Path $dout "$($d.name)-$pass.txt"
            if (Test-Path $rep) { Remove-Item $rep }
            $a = @('--drive-test', $rep, '--user-dir', $userDir) + $d.args
            $p = Start-Process -FilePath $exe -ArgumentList ($a | ForEach-Object { '"' + $_ + '"' }) -Wait -PassThru -NoNewWindow
            if ($p.ExitCode -ne 0 -or -not (Test-Path $rep)) {
                Write-Host "Drive test $($d.name) run $pass failed (exit $($p.ExitCode))" -ForegroundColor Red
                $failed++
                continue
            }
            $hashes += ((Get-Content $rep) | Where-Object { $_ -like 'hash *' })
            $laps = ((Get-Content $rep) | Where-Object { $_ -like 'lap *' }) -join ', '
        }
        if ($hashes.Count -eq 2 -and $hashes[0] -ne $hashes[1]) {
            Write-Host "Drive test $($d.name): runs differ ($($hashes[0]) / $($hashes[1]))" -ForegroundColor Red
            $failed++
        } elseif ($d.expect -and $laps -notmatch $d.expect) {
            Write-Host "Drive test $($d.name): unexpected laps ($laps)" -ForegroundColor Red
            $failed++
        } elseif ($hashes.Count -eq 2) {
            Write-Host "Drive test $($d.name): $laps; $($hashes[0]) (same twice)"
        }
    }
    if ($failed) { exit 1 }
}

if ($Run) { Start-Process $exe }
exit 0

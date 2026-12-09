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
        @{ name = 'gallery-light';  args = @('--screen', 'gallery', '--size', '1280x720', '--scale', '1', '--theme', '1') },
        @{ name = 'home-neon-small'; args = @('--screen', 'home', '--size', '960x600', '--scale', '1', '--theme', '2') },
        @{ name = 'circuits-100';   args = @('--screen', 'tracks', '--track', 'montecarlo', '--size', '1280x720', '--scale', '1') },
        @{ name = 'circuits-175';   args = @('--screen', 'tracks', '--track', 'nordschleife', '--size', '2240x1260', '--scale', '1.75') },
        @{ name = 'home-update-175'; args = @('--screen', 'home', '--size', '2240x1260', '--scale', '1.75', '--update-preview', '0.0.4') },
        @{ name = 'editor-gp-100';  args = @('--screen', 'editor', '--size', '1280x720', '--scale', '1', '--generator', 'gp', '--seed', '3') },
        @{ name = 'editor-rally-175'; args = @('--screen', 'editor', '--size', '2240x1260', '--scale', '1.75', '--generator', 'rally', '--seed', '2') },
        @{ name = 'editor-street-narrow'; args = @('--screen', 'editor', '--size', '960x600', '--scale', '1', '--generator', 'street', '--seed', '5') },
        # Scripted: draws a loop with the mouse, then switches to the Dots tool.
        @{ name = 'editor-draw-100'; args = @('--screen', 'editor', '--size', '1280x720', '--scale', '1', '--input-script', (Join-Path $root 'tests\scripts\editor-draw.txt')) }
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
}

if ($Run) { Start-Process $exe }
exit 0

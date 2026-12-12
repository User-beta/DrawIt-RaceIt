# End-to-end test of the in-game updater, all on this PC:
#   1. packages two test versions (0.9.0 and 0.9.1) into a temporary folder
#   2. signs an update.json for 0.9.1 that points at a local web server (127.0.0.1)
#   3. installs 0.9.0 silently into a temporary folder
#   4. checks that 0.9.0 refuses a tampered update.json
#   5. lets 0.9.0 update itself: check, verify, download, run Setup, which relaunches the game
#   6. checks that the relaunched game is 0.9.1, installed in the same folder, then uninstalls
#
#   .\tools\test-update.ps1          (needs the signing key on this PC; see make-signing-key.ps1)
#   .\tools\test-update.ps1 -NoBuild reuse the two test packages from the last run
param([switch]$NoBuild, [switch]$Warp)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent

$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\NWorks.DrawItRaceIt'
if (Test-Path $key) { throw 'DrawIt-RaceIt is installed on this PC; the update test would change that copy, so it does not run.' }

$old = '0.9.0'
$new = '0.9.1'
$dist = Join-Path $root 'build\update-test'
$tmp = Join-Path $env:TEMP ('DrawItRaceIt-UpdateTest-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
$web = Join-Path $tmp 'web'
$game = Join-Path $tmp 'game'
$user = Join-Path $tmp 'user'
New-Item -ItemType Directory -Force $dist, $web, $user | Out-Null

function Step($text) { Write-Host "-- $text" -ForegroundColor Cyan }

if (-not $NoBuild -or -not (Test-Path (Join-Path $dist "DrawIt-RaceIt-Setup-$new.exe"))) {
    foreach ($v in @($old, $new)) {
        Step "Packaging test version $v"
        $pa = @{ Version = $v; OutDir = $dist }
        if ($Warp) { $pa.Warp = $true }
        & (Join-Path $PSScriptRoot 'package.ps1') @pa | Select-Object -Last 2
    }
}
$oldSetup = Join-Path $dist "DrawIt-RaceIt-Setup-$old.exe"
$newSetup = Join-Path $dist "DrawIt-RaceIt-Setup-$new.exe"
Copy-Item $newSetup $web

# A free port for the local server.
$listener = [System.Net.Sockets.TcpListener]::new([System.Net.IPAddress]::Loopback, 0)
$listener.Start(); $port = $listener.LocalEndpoint.Port; $listener.Stop()
$base = "http://127.0.0.1:$port"

Step 'Signing update.json'
& (Join-Path $PSScriptRoot 'make-update-json.ps1') -Setup $newSetup -Version $new -Url "$base/DrawIt-RaceIt-Setup-$new.exe" -OutDir $web | Out-Null
# A tampered copy: same signature, one changed byte.
$bad = Join-Path $web 'bad'
New-Item -ItemType Directory -Force $bad | Out-Null
$json = [IO.File]::ReadAllText((Join-Path $web 'update.json'))
[IO.File]::WriteAllText((Join-Path $bad 'update.json'), $json.Replace("`"$new`"", '"9.9.9"'))
Copy-Item (Join-Path $web 'update.json.sig') $bad

$server = Start-Process -FilePath 'python' -ArgumentList @('-m', 'http.server', $port, '--bind', '127.0.0.1', '--directory', "`"$web`"") -WindowStyle Hidden -PassThru
$exe = Join-Path $game 'DrawIt-RaceIt.exe'
try {
    for ($i = 0; $i -lt 50; $i++) {
        try { Invoke-WebRequest "$base/update.json" -UseBasicParsing -TimeoutSec 2 | Out-Null; break } catch { Start-Sleep -Milliseconds 200 }
    }

    Step "Installing $old"
    $p = Start-Process -FilePath $oldSetup -ArgumentList @('/S', '/CURRENTUSER', "`"/D=$game`"", '/NOSTARTMENU', '/NODESKTOP') -Wait -PassThru
    if ($p.ExitCode -ne 0) { throw "Silent install failed (exit $($p.ExitCode))" }
    if ((Get-ItemProperty $key).DisplayVersion -ne $old) { throw 'The old version is not registered' }

    Step 'A tampered update.json must be refused'
    $report = Join-Path $tmp 'report.txt'
    $a = @('--update-test', "$base/bad/update.json", '--report', "`"$report`"", '--user-dir', "`"$user`"")
    $g = Start-Process -FilePath $exe -ArgumentList $a -Wait -PassThru
    if ($g.ExitCode -eq 0) { throw 'The game accepted a tampered update.json' }
    $log = Get-Content (Join-Path $user 'log-headless.txt') -Raw
    if ($log -notmatch 'signature missing or wrong') { throw "Refused for another reason:`n$log" }
    Write-Host 'Refused.'

    Step "Updating $old to $new"
    $a = @('--update-test', "$base/update.json", '--report', "`"$report`"", '--user-dir', "`"$user`"")
    $g = Start-Process -FilePath $exe -ArgumentList $a -Wait -PassThru
    if ($g.ExitCode -ne 0) { throw "The update did not start (exit $($g.ExitCode)); see $user\log-headless.txt" }
    for ($i = 0; $i -lt 120 -and -not (Test-Path $report); $i++) { Start-Sleep -Milliseconds 500 }
    if (-not (Test-Path $report)) { throw "The new version did not start within a minute; see $env:TEMP\DrawItRaceIt-Setup.log" }
    $got = (Get-Content $report -Raw).Trim()
    if ($got -ne $new) { throw "The relaunched game is version '$got', expected $new" }
    $reg = (Get-ItemProperty $key).DisplayVersion
    if ($reg -ne $new) { throw "The registry says $reg after the update" }
    if (-not (Test-Path $exe)) { throw 'The game moved to another folder' }
    $downloaded = Join-Path $user "updates\DrawIt-RaceIt-Setup-$new.exe"
    if ((Get-FileHash $downloaded).Hash -ne (Get-FileHash $newSetup).Hash) { throw 'The downloaded Setup differs from the published one' }
    Write-Host "Relaunched as $got, registry $reg, same folder."
}
finally {
    if ($server -and -not $server.HasExited) { Stop-Process -Id $server.Id -Force }
    if (Test-Path (Join-Path $game 'Uninstall.exe')) {
        Step 'Uninstalling'
        Start-Sleep -Seconds 2   # let the relaunched game exit
        $u = Start-Process -FilePath (Join-Path $game 'Uninstall.exe') -ArgumentList '/S' -Wait -PassThru
        if ($u.ExitCode -ne 0) { Write-Host "Silent uninstall failed (exit $($u.ExitCode))" -ForegroundColor Red }
    }
}
Start-Sleep -Seconds 8
if (Test-Path $key) { throw 'Uninstall: the registry entry is still there' }
if (Test-Path $exe) { throw 'Uninstall: the game is still there' }
Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
Write-Host 'Update test passed: the old version refused a tampered update, updated itself, relaunched as the new version, and uninstalled cleanly.' -ForegroundColor Green

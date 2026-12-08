# Writes update.json for a release and signs it (update.json.sig), so installed games can trust it.
#
#   .\tools\make-update-json.ps1 -Setup dist\DrawIt-RaceIt-Setup-0.0.3.exe
#
# The key is read from the UPDATE_SIGNING_KEY environment variable (the release job) or from
# %USERPROFILE%\.drawit-raceit\update-signing-key.json (this PC); see tools\make-signing-key.ps1.
# -Url sets where the game downloads Setup from (default: this version's GitHub release).
param(
    [Parameter(Mandatory = $true)][string]$Setup,
    [string]$Version = '',
    [string]$Url = '',
    [string]$OutDir = '',
    [string]$KeyFile = (Join-Path $env:USERPROFILE '.drawit-raceit\update-signing-key.json')
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$repo = 'User-beta/DrawIt-RaceIt'

if (-not $Version) { $Version = (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw).Trim() }
if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw "Version must look like 1.2.3 (found '$Version')" }
$setupItem = Get-Item -LiteralPath $Setup
if (-not $Url) { $Url = "https://github.com/$repo/releases/download/v$Version/$($setupItem.Name)" }
if (-not $OutDir) { $OutDir = $setupItem.DirectoryName }

# "What's new": the newest section of RELEASE_NOTES.md, as plain lines.
$notes = @()
$inside = $false
foreach ($l in (Get-Content -LiteralPath (Join-Path $root 'RELEASE_NOTES.md') -Encoding UTF8)) {
    if ($l -match '^## ') { if ($inside) { break }; $inside = $true; continue }
    if ($inside -and $l.Trim()) { $notes += ($l.Trim() -replace '^[-*]\s+', '') }
}

$sha = (Get-FileHash -LiteralPath $setupItem.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
$doc = [ordered]@{
    format    = 'drawit-update'
    version   = $Version
    published = (Get-Date).ToUniversalTime().ToString('yyyy-MM-dd')
    notes     = $notes
    windows   = [ordered]@{ url = $Url; size = $setupItem.Length; sha256 = $sha }
}
$text = ($doc | ConvertTo-Json -Depth 5) -replace "`r`n", "`n"
$bytes = (New-Object System.Text.UTF8Encoding($false)).GetBytes($text + "`n")

# Sign the exact bytes (ECDSA P-256 with SHA-256; signature as r||s, hex).
$keyText = if ($env:UPDATE_SIGNING_KEY) { $env:UPDATE_SIGNING_KEY } elseif (Test-Path -LiteralPath $KeyFile) { Get-Content -LiteralPath $KeyFile -Raw } else { $null }
if (-not $keyText) { throw "No signing key: set UPDATE_SIGNING_KEY or create one with tools\make-signing-key.ps1" }
$k = $keyText | ConvertFrom-Json
$p = New-Object System.Security.Cryptography.ECParameters
$p.Curve = [System.Security.Cryptography.ECCurve+NamedCurves]::nistP256
$p.D = [Convert]::FromBase64String($k.d)
$q = New-Object System.Security.Cryptography.ECPoint
$q.X = [Convert]::FromBase64String($k.x)
$q.Y = [Convert]::FromBase64String($k.y)
$p.Q = $q
$ec = [System.Security.Cryptography.ECDsa]::Create($p)
$sig = $ec.SignData($bytes, [System.Security.Cryptography.HashAlgorithmName]::SHA256)
if ($sig.Length -ne 64) { throw "Unexpected signature size $($sig.Length)" }

New-Item -ItemType Directory -Force $OutDir | Out-Null
[System.IO.File]::WriteAllBytes((Join-Path $OutDir 'update.json'), $bytes)
[System.IO.File]::WriteAllText((Join-Path $OutDir 'update.json.sig'), ((($sig | ForEach-Object { $_.ToString('x2') }) -join '') + "`n"))
Write-Host "Wrote $(Join-Path $OutDir 'update.json') and update.json.sig for $Version ($($setupItem.Name), $sha)"

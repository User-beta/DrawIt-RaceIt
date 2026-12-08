# Creates the key that signs update.json (ECDSA P-256), once per project.
#
#   .\tools\make-signing-key.ps1
#
# The private key goes to %USERPROFILE%\.drawit-raceit\update-signing-key.json (never into the repo).
# Back that file up: without it, installed copies cannot verify new updates any more. Its contents go
# into the GitHub repository secret UPDATE_SIGNING_KEY for the release job (see docs\RELEASING.md).
# The public key is printed; it belongs in game\update_key.h.
param([string]$KeyFile = (Join-Path $env:USERPROFILE '.drawit-raceit\update-signing-key.json'))
$ErrorActionPreference = 'Stop'

if (Test-Path -LiteralPath $KeyFile) { throw "A key already exists at $KeyFile. Delete it only if you really want a new one." }
New-Item -ItemType Directory -Force (Split-Path $KeyFile -Parent) | Out-Null

$ec = [System.Security.Cryptography.ECDsa]::Create([System.Security.Cryptography.ECCurve+NamedCurves]::nistP256)
$p = $ec.ExportParameters($true)
$json = [ordered]@{
    curve = 'P-256'
    d     = [Convert]::ToBase64String($p.D)
    x     = [Convert]::ToBase64String($p.Q.X)
    y     = [Convert]::ToBase64String($p.Q.Y)
} | ConvertTo-Json -Compress
[System.IO.File]::WriteAllText($KeyFile, $json, (New-Object System.Text.UTF8Encoding($false)))

$pub = (($p.Q.X + $p.Q.Y) | ForEach-Object { $_.ToString('x2') }) -join ''
Write-Host "Private key written to $KeyFile"
Write-Host "Public key (X||Y, hex) for game\update_key.h:"
Write-Host $pub

# Reads the number shown in each frame PNG (for example a cropped speedometer) with the text
# recognition built into Windows (Windows.Media.Ocr), and writes time_ms,value,raw_text as CSV.
# Frames come from video_frames.exe extract (file names f_<milliseconds>.png).
#
#   powershell -ExecutionPolicy Bypass -File read_numbers.ps1 -Frames <dir> -Out <file.csv> [-Upscale 3] [-Contrast 10] [-Pivot 0.85]
# Expects light digits on a darker background (a typical racing HUD).
#
# Development tool only; not part of the game.
param(
    [Parameter(Mandatory = $true)][string]$Frames,
    [Parameter(Mandatory = $true)][string]$Out,
    [int]$Upscale = 3,
    [double]$Contrast = 10.0,  # how hard brightness around the pivot is pushed to black/white
    [double]$Pivot = 0.85      # brightness (0-1) between the digits (brighter) and the background
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Runtime.WindowsRuntime
Add-Type -AssemblyName System.Drawing
$null = [Windows.Media.Ocr.OcrEngine, Windows.Foundation, ContentType = WindowsRuntime]
$null = [Windows.Graphics.Imaging.BitmapDecoder, Windows.Foundation, ContentType = WindowsRuntime]
$null = [Windows.Storage.StorageFile, Windows.Storage, ContentType = WindowsRuntime]

$asTask = [System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
    $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1'
} | Select-Object -First 1
function Wait-Op($op, [Type]$type) {
    $t = $asTask.MakeGenericMethod($type).Invoke($null, @($op))
    $t.Wait() | Out-Null
    return $t.Result
}

$engine = [Windows.Media.Ocr.OcrEngine]::TryCreateFromUserProfileLanguages()
if (-not $engine) { throw 'Windows text recognition is not available for your language' }

$tmp = Join-Path $env:TEMP ('drawit-ocr-' + [guid]::NewGuid().ToString('N') + '.png')
$rows = New-Object System.Collections.Generic.List[string]
$rows.Add('time_ms,value,raw_text')
$files = Get-ChildItem -Path $Frames -Filter 'f_*.png' | Sort-Object Name
foreach ($f in $files) {
    # Small digits read better when enlarged first.
    # Then made high-contrast dark-on-white with a margin, which the recogniser reads far more reliably
    # than light digits on a dark HUD (short numbers such as "10" were otherwise missed).
    $src = [System.Drawing.Image]::FromFile($f.FullName)
    $pad = 24 * $Upscale
    $lead = [int]($src.Height * $Upscale * 1.6)  # room for the context word
    $big = New-Object System.Drawing.Bitmap ($src.Width * $Upscale + 2 * $pad + $lead), ($src.Height * $Upscale + 2 * $pad)
    $g = [System.Drawing.Graphics]::FromImage($big)
    $g.Clear([System.Drawing.Color]::White)
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    # Grey, inverted and contrast-stretched in one colour matrix: light HUD digits become dark on white.
    # out = 0.5 - Contrast * (brightness - Pivot): digits brighter than the pivot turn black.
    $k = -$Contrast / 3.0
    $off = 0.5 + $Contrast * $Pivot
    $cm = New-Object System.Drawing.Imaging.ColorMatrix (,[single[][]]@(
        [single[]]@($k, $k, $k, 0, 0), [single[]]@($k, $k, $k, 0, 0), [single[]]@($k, $k, $k, 0, 0),
        [single[]]@(0, 0, 0, 1, 0), [single[]]@($off, $off, $off, 0, 1)))
    $ia = New-Object System.Drawing.Imaging.ImageAttributes
    $ia.SetColorMatrix($cm)
    $dst = New-Object System.Drawing.Rectangle ($pad + $lead), $pad, ($src.Width * $Upscale), ($src.Height * $Upscale)
    $g.DrawImage($src, $dst, 0, 0, $src.Width, $src.Height, [System.Drawing.GraphicsUnit]::Pixel, $ia)
    # A word in front gives the recogniser a whole line to read; it tends to skip a lone short number.
    $label = New-Object System.Drawing.Font 'Segoe UI', ([single]($src.Height * $Upscale * 0.45)), ([System.Drawing.FontStyle]::Bold), ([System.Drawing.GraphicsUnit]::Pixel)
    $g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAlias
    $g.DrawString('Speed', $label, [System.Drawing.Brushes]::Black, [single]2, [single]($pad + $src.Height * $Upscale * 0.3))
    $label.Dispose()
    $g.Dispose(); $src.Dispose(); $ia.Dispose()
    $big.Save($tmp, [System.Drawing.Imaging.ImageFormat]::Png); $big.Dispose()

    $file = Wait-Op ([Windows.Storage.StorageFile]::GetFileFromPathAsync($tmp)) ([Windows.Storage.StorageFile])
    $stream = Wait-Op ($file.OpenAsync([Windows.Storage.FileAccessMode]::Read)) ([Windows.Storage.Streams.IRandomAccessStream])
    $decoder = Wait-Op ([Windows.Graphics.Imaging.BitmapDecoder]::CreateAsync($stream)) ([Windows.Graphics.Imaging.BitmapDecoder])
    $bitmap = Wait-Op ($decoder.GetSoftwareBitmapAsync()) ([Windows.Graphics.Imaging.SoftwareBitmap])
    $result = Wait-Op ($engine.RecognizeAsync($bitmap)) ([Windows.Media.Ocr.OcrResult])
    $stream.Dispose()

    $text = ($result.Text -replace '[\r\n,]', ' ').Trim()
    # The number is the last word (the first is the context word). Common OCR slips on digital
    # readouts are fixed only inside that word.
    $words = @($text -split '\s+' | Where-Object { $_ })
    $last = if ($words.Count -ge 2) { $words[$words.Count - 1] } else { '' }
    $fixed = $last -replace '[Oo]', '0' -replace '[Il|]', '1' -replace 'S', '5' -replace 'B', '8'
    $num = [regex]::Match($fixed, '\d+').Value
    $ms = [int]($f.BaseName -replace '^f_', '')
    $rows.Add("$ms,$num,`"$text`"")
}
Remove-Item $tmp -ErrorAction SilentlyContinue
$rows | Set-Content -Path $Out -Encoding utf8
"{0} frames read, {1} with a number -> {2}" -f $files.Count, (($rows | Select-Object -Skip 1) | Where-Object { $_ -match '^\d+,\d' }).Count, $Out

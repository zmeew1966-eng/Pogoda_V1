# regenerate_fonts_nocompress.ps1
# Regenerate 20 fonts with --no-compress (bitmap_format=0)
# Source: C:\Users\zmeew\Desktop\Pogoda\fonts_build\
# Output: C:\Pogoda_V1\components\ui\fonts\

$ErrorActionPreference = 'Stop'

$root     = "C:\Pogoda_V1"
$fontsOut = "$root\components\ui\fonts"
$srcDir   = "C:\Users\zmeew\Desktop\Pogoda\fonts_build"
$bakDir   = "$fontsOut\_bak_compressed"

[Environment]::CurrentDirectory = $root
Set-Location $root

Write-Host "== Regenerate fonts (no-compress) ==" -ForegroundColor Cyan

$faOtf    = "$srcDir\Font Awesome 6 Free-Solid-900.otf"
$montReg  = "$srcDir\Montserrat-Regular.ttf"
$montBold = "$srcDir\Montserrat-Bold.ttf"
$monoReg  = "$srcDir\JetBrainsMono-Regular.ttf"
foreach ($f in @($faOtf,$montReg,$montBold,$monoReg)) {
    if (-not (Test-Path $f)) { throw "Missing source: $f" }
}

if (-not (Test-Path $bakDir)) { New-Item -ItemType Directory -Path $bakDir | Out-Null }
Get-ChildItem "$fontsOut\*.c" | ForEach-Object {
    Copy-Item $_.FullName "$bakDir\$($_.Name)" -Force
}
Write-Host "Backup -> $bakDir" -ForegroundColor Green

$faSymbols = @(
    "0xF185","0xF186",
    "0xF6C4","0xF6C3",
    "0xF0C2",
    "0xF73D","0xF743","0xF73C",
    "0xF76C",
    "0xF2DC",
    "0xF75F","0xF72E",
    "0xF2C9",
    "0xF043",
    "0xF66E",
    "0xF06E",
    "0xF3C5",
    "0xF1EB",
    "0xF519",
    "0xF023",
    "0xF00D","0xF060","0xF054","0xF00C",
    "0xF6A9","0xF026","0xF027","0xF028"
) -join ","

$textRanges = "0x20-0x7F,0xA0,0xB0,0x400-0x4FF,0x2013-0x2014,0x2018-0x2019,0x201C-0x201D,0x2026"

function Run-LFC {
    param([string[]]$LfcArgs)
    & lv_font_conv @LfcArgs
    if ($LASTEXITCODE -ne 0) { throw "lv_font_conv failed: $($LfcArgs -join ' ')" }
}

foreach ($s in @(16,24,28,40,48)) {
    Write-Host "  fa_solid_$s"
    Run-LFC @(
        "--font", $faOtf, "--size", "$s", "--bpp", "4",
        "--format", "lvgl", "--no-compress", "--force-fast-kern-format",
        "--symbols", $faSymbols,
        "-o", "$fontsOut\fa_solid_$s.c"
    )
}

foreach ($s in @(12,14,16,18,20,24,28,32,40,48)) {
    Write-Host "  montserrat_$s"
    Run-LFC @(
        "--font", $montReg, "--size", "$s", "--bpp", "4",
        "--format", "lvgl", "--no-compress", "--force-fast-kern-format",
        "--range", $textRanges,
        "-o", "$fontsOut\montserrat_$s.c"
    )
}

foreach ($s in @(48,80)) {
    Write-Host "  montserrat_bold_$s"
    Run-LFC @(
        "--font", $montBold, "--size", "$s", "--bpp", "4",
        "--format", "lvgl", "--no-compress", "--force-fast-kern-format",
        "--range", $textRanges,
        "-o", "$fontsOut\montserrat_bold_$s.c"
    )
}

foreach ($s in @(14,18,24)) {
    Write-Host "  jetbrains_mono_$s"
    Run-LFC @(
        "--font", $monoReg, "--size", "$s", "--bpp", "4",
        "--format", "lvgl", "--no-compress", "--force-fast-kern-format",
        "--range", $textRanges,
        "-o", "$fontsOut\jetbrains_mono_$s.c"
    )
}

Write-Host "`n== Fix includes ==" -ForegroundColor Cyan
$fixed = 0
Get-ChildItem "$fontsOut\*.c" | Where-Object { $_.Name -notlike '_*' } | ForEach-Object {
    $raw = Get-Content $_.FullName -Raw
    if ($raw -match 'lvgl/lvgl\.h') {
        $new = $raw -replace '#include\s+"lvgl/lvgl\.h"', '#include "lvgl.h"'
        [System.IO.File]::WriteAllText($_.FullName, $new)
        $fixed++
    }
}
Write-Host "  fixed: $fixed" -ForegroundColor Green

Write-Host "`n== Verify bitmap_format ==" -ForegroundColor Cyan
$bad = @()
Get-ChildItem "$fontsOut\*.c" | Where-Object { $_.Name -notlike '_*' } | ForEach-Object {
    $m = Select-String -Path $_.FullName -Pattern '\.bitmap_format\s*=\s*(\d+)' | Select-Object -First 1
    if ($m) {
        $val = [int]$m.Matches[0].Groups[1].Value
        $tag   = if ($val -eq 0) { "OK " } else { "BAD" }
        $color = if ($val -eq 0) { 'Green' } else { 'Red' }
        Write-Host ("  {0} {1}  fmt={2}" -f $tag, $_.Name, $val) -ForegroundColor $color
        if ($val -ne 0) { $bad += $_.Name }
    } else {
        Write-Host ("  ??? {0}  bitmap_format not found" -f $_.Name) -ForegroundColor Yellow
    }
}
if ($bad.Count -gt 0) {
    Write-Host "`n$($bad.Count) files still COMPRESSED!" -ForegroundColor Red
    exit 1
}

Write-Host "`nDone. All 20 fonts uncompressed." -ForegroundColor Green
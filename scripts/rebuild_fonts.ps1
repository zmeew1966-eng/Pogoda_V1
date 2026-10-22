$ErrorActionPreference = "Stop"

$FontsOutDir = "C:\Pogoda_V1\components\ui\fonts"
$BackupDir   = "C:\Pogoda_V1\components\ui\fonts\_backup_old"
$otfFA       = Join-Path (Join-Path $FontsOutDir "_sources") "Font Awesome 6 Free-Solid-900.otf"

# Vse 27 ikonok, kotorye realno est v Free-Solid-900 (bez 0xF66E)
$faRange = "0xF185,0xF186,0xF6C4,0xF6C3,0xF0C2,0xF73D,0xF743,0xF73C,0xF76C,0xF2DC,0xF75F,0xF72E,0xF2C9,0xF043,0xF06E,0xF3C5,0xF1EB,0xF519,0xF023,0xF00D,0xF060,0xF054,0xF00C,0xF6A9,0xF026,0xF027,0xF028"

if (-not (Test-Path $FontsOutDir)) { throw "Net papki: $FontsOutDir" }
if (-not (Test-Path $otfFA))       { throw "Net OTF: $otfFA" }
Write-Host "OTF found: $otfFA" -ForegroundColor Green

if (-not (Test-Path $BackupDir)) {
    New-Item -ItemType Directory -Path $BackupDir | Out-Null
}
Get-ChildItem $FontsOutDir -Filter "fa_solid_*.c" | ForEach-Object {
    Copy-Item $_.FullName (Join-Path $BackupDir $_.Name) -Force
}

$lvfc = Get-Command lv_font_conv -ErrorAction SilentlyContinue
if ($null -eq $lvfc) { throw "lv_font_conv not in PATH" }
Write-Host "lv_font_conv: $($lvfc.Source)" -ForegroundColor Green

function Build-Font {
    param(
        [string] $FontFile,
        [int]    $Size,
        [string] $OutName,
        [string] $Payload
    )
    $out = Join-Path $FontsOutDir $OutName
    Write-Host ("  -> {0} ({1}px) ..." -f $OutName, $Size) -NoNewline

    $a = @("--font", $FontFile, "--size", "$Size", "--bpp", "4", "--format", "lvgl", "--force-fast-kern-format", "--range", $Payload, "-o", $out)

    try {
        & lv_font_conv @a | Out-Null
        if (Test-Path $out) {
            $kb = [math]::Round((Get-Item $out).Length / 1KB)
            Write-Host (" OK ({0} KB)" -f $kb) -ForegroundColor Green
        } else {
            Write-Host " NET FAJLA" -ForegroundColor Red
        }
    } catch {
        Write-Host " FAIL" -ForegroundColor Red
        Write-Host "    $_" -ForegroundColor DarkRed
    }
}

Write-Host ""
Write-Host "=== Font Awesome 6 Free-Solid ===" -ForegroundColor Cyan
foreach ($s in 16,24,28,40,48) {
    Build-Font -FontFile $otfFA -Size $s -OutName "fa_solid_$s.c" -Payload $faRange
}

$fa48 = Join-Path $FontsOutDir "fa_solid_48.c"
Write-Host ""
Write-Host "============================================" -ForegroundColor Cyan
Write-Host " VERIFIKACIYA fa_solid_48.c" -ForegroundColor Cyan
Write-Host "============================================" -ForegroundColor Cyan

if (Test-Path $fa48) {
    Write-Host ""
    Write-Host "-- Kommentarii glifov (pervye 8):" -ForegroundColor Yellow
    Select-String -Path $fa48 -Pattern '/\* U\+' | Select-Object -First 8 | ForEach-Object { Write-Host "   $($_.Line.Trim())" }

    Write-Host ""
    Write-Host "-- cmaps range_start:" -ForegroundColor Yellow
    Select-String -Path $fa48 -Pattern 'range_start\s*=\s*\d+' | Select-Object -First 1 | ForEach-Object { Write-Host "   $($_.Line.Trim())" }

    Write-Host ""
    Write-Host "-- list_length:" -ForegroundColor Yellow
    Select-String -Path $fa48 -Pattern 'list_length\s*=\s*\d+' | Select-Object -First 1 | ForEach-Object { Write-Host "   $($_.Line.Trim())" }

    Write-Host ""
    Write-Host "-- cmap_num:" -ForegroundColor Yellow
    Select-String -Path $fa48 -Pattern 'cmap_num\s*=\s*\d+' | Select-Object -First 1 | ForEach-Object { Write-Host "   $($_.Line.Trim())" }

    Write-Host ""
    $kb = [math]::Round((Get-Item $fa48).Length / 1KB)
    Write-Host "-- Razmer faila: $kb KB"
}

Write-Host ""
Write-Host "Gotovo. Backup: $BackupDir" -ForegroundColor Green
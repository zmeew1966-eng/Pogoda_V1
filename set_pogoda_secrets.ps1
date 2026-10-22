# ============================================================
#  set_pogoda_secrets.ps1
#  - Writes POGODA_* values directly into sdkconfig
#  - Ensures CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y in sdkconfig
#  EDIT the two lines marked <-- before running.
# ============================================================

$ErrorActionPreference = "Stop"
$Root = "C:\Pogoda_V1"
$Cfg  = Join-Path $Root "sdkconfig"

# ------- EDIT THESE TWO LINES -------
$WIFI_SSID     = "Tochka X"        # <-- замени (только латиница)
$WIFI_PASSWORD = "9032449928"    # <-- замени
# ------------------------------------

$OWM_API_KEY = "638452244913a98e65764d5b59c6547d"
$OWM_CITY    = "Moscow"
$OWM_LANG    = "ru"

if (-not (Test-Path $Cfg)) { throw "sdkconfig not found: $Cfg" }

if ($WIFI_SSID -eq "YOUR_WIFI_NAME" -or $WIFI_PASSWORD -eq "YOUR_WIFI_PASSWORD") {
    Write-Host "ERROR: edit SSID and password at the top of this script first!" -ForegroundColor Red
    exit 1
}

$stamp = Get-Date -Format "yyyyMMdd_HHmmss"
Copy-Item $Cfg "$Cfg.$stamp.bak" -Force
Write-Host "Backup: $Cfg.$stamp.bak" -ForegroundColor Cyan

$replacements = @{
    'CONFIG_POGODA_WIFI_SSID'           = "CONFIG_POGODA_WIFI_SSID=`"$WIFI_SSID`""
    'CONFIG_POGODA_WIFI_PASSWORD'       = "CONFIG_POGODA_WIFI_PASSWORD=`"$WIFI_PASSWORD`""
    'CONFIG_POGODA_OWM_API_KEY'         = "CONFIG_POGODA_OWM_API_KEY=`"$OWM_API_KEY`""
    'CONFIG_POGODA_OWM_CITY'            = "CONFIG_POGODA_OWM_CITY=`"$OWM_CITY`""
    'CONFIG_POGODA_OWM_LANG'            = "CONFIG_POGODA_OWM_LANG=`"$OWM_LANG`""
    'CONFIG_MBEDTLS_CERTIFICATE_BUNDLE' = "CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y"
}

$lines = Get-Content $Cfg -Encoding UTF8
$out   = @()
$seen  = @{}

foreach ($line in $lines) {
    $matched = $false
    foreach ($key in $replacements.Keys) {
        if ($line -match ("^\s*" + [regex]::Escape($key) + "=") -or
            $line -match ("^\s*#\s*" + [regex]::Escape($key) + "\s+is\s+not\s+set")) {
            $out += $replacements[$key]
            $seen[$key] = $true
            $matched = $true
            break
        }
    }
    if (-not $matched) { $out += $line }
}

foreach ($key in $replacements.Keys) {
    if (-not $seen[$key]) { $out += $replacements[$key] }
}

[System.IO.File]::WriteAllLines($Cfg, $out, [System.Text.UTF8Encoding]::new($false))

Write-Host ""
Write-Host "=== Verification ===" -ForegroundColor Cyan
Select-String -Path $Cfg -Pattern "POGODA_WIFI_SSID|POGODA_OWM_CITY|POGODA_OWM_LANG|MBEDTLS_CERTIFICATE_BUNDLE" | ForEach-Object { Write-Host $_.Line }
Write-Host "(password and API key hidden above)" -ForegroundColor DarkGray
<#
.SYNOPSIS
    Builds (if needed) and launches VitaFin.vpk in Vita3K.
.EXAMPLE
    .\run_vita3k.ps1
    .\run_vita3k.ps1 -Rebuild
    .\run_vita3k.ps1 -ServerUrl "http://192.168.1.100:8096" -Username "user" -Password "pass"
#>
param(
    [switch]$Rebuild,
    [string]$ServerUrl,
    [string]$Username,
    [string]$Password,
    [string]$Vita3KDir = "C:\Users\Public\VitaSDK-Env\tools\vita3k"
)²

$ErrorActionPreference = "Stop"

if ($Rebuild -or -not (Test-Path "$PSScriptRoot\build\VitaFin.vpk")) {
    & "$PSScriptRoot\build.ps1"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

$cfgDir  = Join-Path $env:APPDATA "Vita3K\Vita3K\ux0\data\VitaFin"
$cfgPath = Join-Path $cfgDir "config.json"
if ($ServerUrl -or $Username -or $Password) {
    New-Item -ItemType Directory -Force -Path $cfgDir | Out-Null
    $cfg = if (Test-Path $cfgPath) { Get-Content $cfgPath -Raw | ConvertFrom-Json } else {
        [PSCustomObject]@{
            server_url         = "http://192.168.1.100:8096"
            username           = ""
            password           = ""
            access_token       = ""
            user_id            = ""
            device_id          = "psvita-vitafin-001"
            language           = "en"
            max_video_bitrate  = 4000000
            theme_mode         = 0
            prefer_direct_play = $true
            enable_xmb_sounds  = $true
            first_boot_done    = $false
        }
    }
    if ($ServerUrl) { $cfg.server_url = $ServerUrl; $cfg.access_token = ""; $cfg.user_id = "" }
    if ($Username)  { $cfg.username   = $Username;  $cfg.access_token = ""; $cfg.user_id = "" }
    if ($Password)  { $cfg.password   = $Password;  $cfg.access_token = ""; $cfg.user_id = "" }
    [System.IO.File]::WriteAllText($cfgPath, ($cfg | ConvertTo-Json -Depth 4), (New-Object System.Text.UTF8Encoding($false)))
    Write-Host "Updated Vita3K config: $cfgPath"
}

$vpk = Join-Path $PSScriptRoot "build\VitaFin.vpk"
$appDir = Join-Path $env:APPDATA "Vita3K\Vita3K\ux0\app\VFIN00001"
$sevenZip = "C:\Users\Public\VitaSDK-Env\tools\7z\x64\7za.exe"
if ((Test-Path $appDir) -and (Test-Path $sevenZip)) {
    Write-Host "Updating installed Vita3K app ($appDir)..."
    & $sevenZip x -y "-o$appDir" "$vpk" | Out-Null
}
Write-Host "Launching VitaFin in Vita3K..."
Write-Host "Vita3K controls: Arrows = D-Pad | X = Cross | C = Circle | S = Square | D = Triangle | Enter = Start"
Start-Process -FilePath "$Vita3KDir\Vita3K.exe" -ArgumentList "--frontend", "sdl", "`"$vpk`"" -WorkingDirectory $Vita3KDir

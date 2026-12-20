param(
    [string]$Msys2Root = $(if ($env:MSYS2_ROOT) { $env:MSYS2_ROOT } else { "C:\msys64" })
)

$ErrorActionPreference = 'Stop'
$env:MSYSTEM = 'UCRT64'
$env:CHERE_INVOKING = '1'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$dst  = Join-Path $root 'dist\JellyXMB-PC-1080p'
$ucrt = Join-Path $Msys2Root 'ucrt64\bin'
$bash = Join-Path $Msys2Root 'usr\bin\bash.exe'
if (-not (Test-Path $bash)) { throw "MSYS2 bash not found at $bash. Set MSYS2_ROOT or pass -Msys2Root." }
if (-not (Test-Path $dst)) { New-Item -ItemType Directory -Path $dst -Force | Out-Null }

Set-Location $root
& $bash -lc 'gcc -O3 -flto -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter -Iplatforms/pc-linux/src -Ithird_party/cjson platforms/pc-linux/src/jellyxmb_pc.c third_party/cjson/cJSON.c -o dist/JellyXMB-PC-1080p/JellyXMB-PC-1080p.exe -I/ucrt64/include/SDL2 -Dmain=SDL_main -lmingw32 -lSDL2main -lSDL2 -lSDL2_image -lSDL2_ttf -lSDL2_mixer -lcurl -lm -mwindows -Wl,--gc-sections'
if ($LASTEXITCODE -ne 0) { throw "GCC failed with exit code $LASTEXITCODE" }

Copy-Item "$ucrt\mpv.exe" "$dst\mpv.exe" -Force
Copy-Item "$ucrt\ffplay.exe" "$dst\ffplay.exe" -Force
$raw = & $bash -lc 'ldd dist/JellyXMB-PC-1080p/JellyXMB-PC-1080p.exe /ucrt64/bin/mpv.exe /ucrt64/bin/ffplay.exe'
$names = @()
foreach ($line in $raw) {
    if ($line -match '/ucrt64/bin/([^\s]+\.dll)') { $names += $Matches[1] }
}
foreach ($n in ($names | Sort-Object -Unique)) {
    if (Test-Path "$ucrt\$n") { Copy-Item "$ucrt\$n" "$dst\$n" -Force }
}
Copy-Item (Join-Path $root 'assets') $dst -Recurse -Force
Write-Host "Built $dst\JellyXMB-PC-1080p.exe with bundled mpv.exe, ffplay.exe and DLLs."

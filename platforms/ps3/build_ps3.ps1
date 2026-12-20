$ErrorActionPreference = 'Stop'
$ps3dev  = 'D:\VitaFin-Env\ps3dev\ps3dev'
$psl1ght = 'D:\VitaFin-Env\ps3dev\psl1ght'
$ppuBin  = "$ps3dev\ppu\bin"
$root    = (Resolve-Path "$PSScriptRoot\..\..").Path
$ps3Dir  = "$root\platforms\ps3"
$build   = "$ps3Dir\build"
$pkgDir  = "$build\pkg"

New-Item -ItemType Directory -Force -Path $build, "$pkgDir\USRDIR\assets\icons\xmb", "$pkgDir\USRDIR\assets\icons\ui", "$pkgDir\USRDIR\assets\visualizers", "$pkgDir\USRDIR\assets\sounds", "$pkgDir\USRDIR\assets\fonts", "$root\dist" | Out-Null

$env:PATH = "$ppuBin;$ps3dev\bin;D:\VitaFin-Env\ps3dev\MinGW\bin;$env:PATH"
$env:PS3DEV = $ps3dev
$env:PSL1GHT = $psl1ght

$incs = @(
    "-I$psl1ght\ppu\include",
    "-I$ps3dev\portlibs\ppu\include",
    "-I$ps3dev\portlibs\ppu\include\freetype",
    "-I$root\third_party\cjson"
)
$libDirs = @(
    "-L$psl1ght\ppu\lib",
    "-L$ps3dev\portlibs\ppu\lib"
)
$libs = @(
    '-ltiny3d', '-lfont', '-lspu_sound', '-lcurl', '-lpng', '-lfreetype', '-lz',
    '-lio', '-laudio', '-lrsx', '-lgcm_sys', '-lnet', '-lnetctl', '-lsysutil', '-lsysmodule', '-lrt', '-llv2', '-lm'
)

Write-Host '[1/4] Compiling JellyXMB PS3 1080p ELF...'
& "$ppuBin\ppu-gcc.exe" -O2 -std=gnu99 -Wall -Wno-unused-parameter @incs -c "$ps3Dir\src\main_ps3.c" -o "$build\main_ps3.o"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& "$ppuBin\ppu-gcc.exe" -O2 @incs -c "$root\third_party\cjson\cJSON.c" -o "$build\cJSON.o"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& "$ppuBin\ppu-gcc.exe" -B"$psl1ght\ppu\lib" -mcpu=cell "$build\main_ps3.o" "$build\cJSON.o" @libDirs @libs -o "$build\jellyxmb_ps3.elf"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$pyExe = 'D:\VitaFin-Env\ps3dev\MinGW\Python27\python.exe'

Write-Host '[2/4] Signing EBOOT.BIN...'
& "$ps3dev\bin\sprxlinker.exe" "$build\jellyxmb_ps3.elf"
& "$ps3dev\bin\scetool.exe" -0 SELF -1 TRUE -s FALSE -2 04 -3 1070000052000001 -4 01000002 -5 NPDRM -6 0003004000000000 -A 0001000000000000 -b FREE -c FREE -d "UP0001-VFIN00001_00-0000111122223333" -e "$build\jellyxmb_ps3.elf" "$pkgDir\USRDIR\EBOOT.BIN"
if ($LASTEXITCODE -ne 0 -or -not (Test-Path "$pkgDir\USRDIR\EBOOT.BIN")) {
    & $pyExe "$ps3dev\bin\fself.py" -n "$build\jellyxmb_ps3.elf" "$pkgDir\USRDIR\EBOOT.BIN"
}
if (-not (Test-Path "$pkgDir\USRDIR\EBOOT.BIN")) { exit 1 }

Write-Host '[3/4] Generating PARAM.SFO, ICON0.PNG, PIC1.PNG, and copying PS3 assets...'
$sfoXml = @"
<?xml version="1.0" ?>
<sfo>
	<value name="APP_VER" type="string">01.00</value>
	<value name="ATTRIBUTE" type="integer">0</value>
	<value name="BOOTABLE" type="integer">1</value>
	<value name="CATEGORY" type="string">HG</value>
	<value name="LICENSE" type="string">JellyXMB PS3 1080p Jellyfin Client</value>
	<value name="PARENTAL_LEVEL" type="integer">0</value>
	<value name="PS3_SYSTEM_VER" type="string">03.4000</value>
	<value name="RESOLUTION" type="integer">63</value>
	<value name="SOUND_FORMAT" type="integer">279</value>
	<value name="TITLE" type="string">JellyXMB 1080p</value>
	<value name="TITLE_ID" type="string">VFIN00001</value>
	<value name="VERSION" type="string">01.00</value>
</sfo>
"@
[System.IO.File]::WriteAllText("$build\sfo.xml", $sfoXml, (New-Object System.Text.UTF8Encoding($false)))

$pyExe = Get-ChildItem 'D:\VitaFin-Env\ps3dev\MinGW' -Recurse -Filter 'python.exe' -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty FullName
if (-not $pyExe) { $pyExe = 'D:\VitaFin-Env\msys2\msys64\usr\bin\python.exe' }

Add-Type -AssemblyName System.Drawing
$bg = [System.Drawing.Image]::FromFile("$root\sce_sys\pic0.png")
$logo = [System.Drawing.Image]::FromFile("$root\assets\icons\ui\gameboot_logo.png")
$i0 = New-Object System.Drawing.Bitmap(320, 176)
$g = [System.Drawing.Graphics]::FromImage($i0)
$g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$g.DrawImage($bg, 0, 0, 320, 176)
$g.DrawImage($logo, 18, 56, 284, 62)
$i0.Save("$pkgDir\ICON0.PNG", [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $i0.Dispose()

$p1 = New-Object System.Drawing.Bitmap(1920, 1080)
$g2 = [System.Drawing.Graphics]::FromImage($p1)
$g2.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$g2.DrawImage($bg, 0, 0, 1920, 1080)
$p1.Save("$pkgDir\PIC1.PNG", [System.Drawing.Imaging.ImageFormat]::Png)
$g2.Dispose(); $p1.Dispose(); $bg.Dispose(); $logo.Dispose()

Copy-Item "$root\assets\icons\xmb\*.png" "$pkgDir\USRDIR\assets\icons\xmb\" -Force
Copy-Item "$root\assets\icons\ui\*.png" "$pkgDir\USRDIR\assets\icons\ui\" -Force
Copy-Item "$root\assets\visualizers\*.png" "$pkgDir\USRDIR\assets\visualizers\" -Force
Copy-Item "$root\assets\sounds\*.wav" "$pkgDir\USRDIR\assets\sounds\" -Force
Copy-Item "$root\assets\fonts\xmb_regular.ttf" "$pkgDir\USRDIR\assets\fonts\" -Force

if ($pyExe -and (Test-Path $pyExe)) {
    & $pyExe "$ps3dev\bin\sfo.py" --title "JellyXMB 1080p" --appid "VFIN00001" -f "$build\sfo.xml" "$pkgDir\PARAM.SFO"
    Write-Host '[4/4] Packaging JellyXMB-PS3-1080p.pkg...'
    Push-Location $build
    & $pyExe "$ps3dev\bin\pkg.py" --contentid "UP0001-VFIN00001_00-0000111122223333" "pkg/" "$root\dist\JellyXMB-PS3-1080p.pkg"
    Pop-Location
    if (Test-Path "$ps3dev\bin\package_finalize.exe") {
        & "$ps3dev\bin\package_finalize.exe" "$root\dist\JellyXMB-PS3-1080p.pkg"
    }
}
Get-Item "$pkgDir\USRDIR\EBOOT.BIN", "$root\dist\JellyXMB-PS3-1080p.pkg" -ErrorAction SilentlyContinue | Select-Object FullName, @{N='KB';E={[math]::Round($_.Length/1KB,1)}} | Format-Table -AutoSize

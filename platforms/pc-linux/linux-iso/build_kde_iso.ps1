$ErrorActionPreference = 'Continue'
$root   = (Resolve-Path "$PSScriptRoot\..\..\..").Path
$isoDir = 'D:\VitaFin-Env\iso'
$ov     = "$isoDir\overlay"
$bash   = 'D:\VitaFin-Env\msys2\msys64\usr\bin\bash.exe'

if (Test-Path $ov) { Remove-Item -Recurse -Force $ov }
New-Item -ItemType Directory -Force -Path `
    "$ov\usr\local\bin", `
    "$ov\usr\local\sbin", `
    "$ov\usr\local\share\jellyxmb\assets\icons\xmb", `
    "$ov\usr\local\share\jellyxmb\assets\icons\ui", `
    "$ov\usr\local\share\jellyxmb\assets\visualizers", `
    "$ov\usr\local\share\jellyxmb\assets\sounds", `
    "$ov\usr\local\share\jellyxmb\assets\fonts", `
    "$ov\usr\local\share\fonts\jellyxmb", `
    "$ov\usr\share\pixmaps", `
    "$ov\usr\share\applications", `
    "$ov\etc\xdg\autostart", `
    "$ov\etc\skel\Desktop", `
    "$ov\usr\lib\python3\dist-packages\gi", `
    "$root\dist" | Out-Null

$giCairo = "$isoDir\debs\ext\usr\lib\python3\dist-packages\gi\_gi_cairo.cpython-313-x86_64-linux-gnu.so"
if (Test-Path $giCairo) {
    Copy-Item $giCairo "$ov\usr\lib\python3\dist-packages\gi\" -Force
}

$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
$vfPy = ([System.IO.File]::ReadAllText("$root\platforms\pc-linux\linux-iso\jellyxmb.py", $utf8NoBom)) -replace "`r`n", "`n"
[System.IO.File]::WriteAllText("$ov\usr\local\share\jellyxmb\jellyxmb.py", $vfPy, $utf8NoBom)
$instPy = ([System.IO.File]::ReadAllText("$root\platforms\pc-linux\linux-iso\jellyxmb-installer.py", $utf8NoBom)) -replace "`r`n", "`n"
[System.IO.File]::WriteAllText("$ov\usr\local\bin\jellyxmb-installer", $instPy, $utf8NoBom)
$instSh = ([System.IO.File]::ReadAllText("$root\platforms\pc-linux\linux-iso\jellyxmb-install-disk.sh", $utf8NoBom)) -replace "`r`n", "`n"
[System.IO.File]::WriteAllText("$ov\usr\local\sbin\jellyxmb-install-disk", $instSh, $utf8NoBom)
Copy-Item "$root\assets\icons\xmb\*.png" "$ov\usr\local\share\jellyxmb\assets\icons\xmb\" -Force
Copy-Item "$root\assets\icons\ui\*.png"  "$ov\usr\local\share\jellyxmb\assets\icons\ui\" -Force
Copy-Item "$root\assets\visualizers\*.png" "$ov\usr\local\share\jellyxmb\assets\visualizers\" -Force
Copy-Item "$root\assets\sounds\*.wav"    "$ov\usr\local\share\jellyxmb\assets\sounds\" -Force
Copy-Item "$root\assets\fonts\*.ttf"     "$ov\usr\local\share\jellyxmb\assets\fonts\" -Force
Copy-Item "$root\assets\fonts\*.ttf"     "$ov\usr\local\share\fonts\jellyxmb\" -Force
Copy-Item "$root\sce_sys\icon0.png"      "$ov\usr\share\pixmaps\jellyxmb.png" -Force

$launcherSh = "#!/bin/sh`nexec python3 /usr/local/share/jellyxmb/jellyxmb.py `"`$@`" 2>/tmp/jellyxmb.log`n"
[System.IO.File]::WriteAllText("$ov\usr\local\bin\jellyxmb", $launcherSh, $utf8NoBom)

$desktopEntry = @"
[Desktop Entry]
Type=Application
Name=JellyXMB 1080p
Comment=PS3 XMB Jellyfin Media Client
Exec=sh -c 'sleep 2 && exec /usr/local/bin/jellyxmb --fullscreen'
Icon=/usr/share/pixmaps/jellyxmb.png
Terminal=false
Categories=AudioVideo;Video;Player;
StartupNotify=false
"@
$desktopEntry = $desktopEntry -replace "`r`n", "`n"
[System.IO.File]::WriteAllText("$ov\usr\share\applications\jellyxmb.desktop", $desktopEntry, (New-Object System.Text.UTF8Encoding($false)))
[System.IO.File]::WriteAllText("$ov\etc\skel\Desktop\JellyXMB.desktop", $desktopEntry, (New-Object System.Text.UTF8Encoding($false)))

$autostartEntry = @"
[Desktop Entry]
Type=Application
Name=JellyXMB Autostart
Exec=sh -c 'sleep 2 && exec /usr/local/bin/jellyxmb --fullscreen'
Icon=/usr/share/pixmaps/jellyxmb.png
Terminal=false
X-GNOME-Autostart-enabled=true
X-KDE-autostart-after=panel
"@
$autostartEntry = $autostartEntry -replace "`r`n", "`n"
[System.IO.File]::WriteAllText("$ov\etc\xdg\autostart\jellyxmb.desktop", $autostartEntry, (New-Object System.Text.UTF8Encoding($false)))

$instDesktop = @"
[Desktop Entry]
Type=Application
Name=Install JellyXMBOS (5 Go + Data)
Comment=Install JellyXMBOS to SSD / NVMe / SD / USB (1 Go EFI + 4 Go OS + User Partition)
Exec=/usr/local/bin/jellyxmb-installer
Icon=/usr/share/pixmaps/jellyxmb.png
Terminal=false
Categories=System;Settings;
StartupNotify=true
"@
$instDesktop = $instDesktop -replace "`r`n", "`n"
[System.IO.File]::WriteAllText("$ov\usr\share\applications\jellyxmb-installer.desktop", $instDesktop, (New-Object System.Text.UTF8Encoding($false)))
[System.IO.File]::WriteAllText("$ov\etc\skel\Desktop\Install-JellyXMBOS.desktop", $instDesktop, (New-Object System.Text.UTF8Encoding($false)))

$dataDesktop = @"
[Desktop Entry]
Type=Application
Name=JellyXMB Data (Films & Apps)
Comment=Open writable user storage folder (Movies, TVShows, Music, Apps)
Exec=sh -c 'mkdir -p "$HOME/JellyXMBData/Movies" "$HOME/JellyXMBData/TVShows" "$HOME/JellyXMBData/Music" "$HOME/JellyXMBData/Apps" "$HOME/JellyXMBData/Downloads" && xdg-open "$HOME/JellyXMBData"'
Icon=folder-videos
Terminal=false
Categories=Utility;
"@
$dataDesktop = $dataDesktop -replace "`r`n", "`n"
[System.IO.File]::WriteAllText("$ov\etc\skel\Desktop\JellyXMB-Data.desktop", $dataDesktop, (New-Object System.Text.UTF8Encoding($false)))

Write-Host '[1/2] Building 99-jellyxmb.squashfs overlay...'
& $bash -lc 'chmod 755 /d/VitaFin-Env/iso/overlay/usr/local/bin/jellyxmb /d/VitaFin-Env/iso/overlay/usr/local/bin/jellyxmb-installer /d/VitaFin-Env/iso/overlay/usr/local/sbin/jellyxmb-install-disk /d/VitaFin-Env/iso/overlay/usr/local/share/jellyxmb/jellyxmb.py /d/VitaFin-Env/iso/overlay/etc/skel/Desktop/*.desktop && rm -f /d/VitaFin-Env/iso/99-jellyxmb.squashfs && mksquashfs /d/VitaFin-Env/iso/overlay /d/VitaFin-Env/iso/99-jellyxmb.squashfs -comp gzip -all-root -noappend' 2>&1 | Select-Object -Last 10
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host '[2/2] Repacking bootable hybrid UEFI+BIOS KDE ISO (JellyXMBOS-KDE-1080p.iso)...'
$outIso = "$isoDir\JellyXMBOS-KDE-1080p.iso"
if (Test-Path $outIso) { Remove-Item -Force $outIso }
& $bash -lc 'xorriso -indev /d/VitaFin-Env/iso/debian-live-kde.iso -outdev /d/VitaFin-Env/iso/JellyXMBOS-KDE-1080p.iso -boot_image any replay -volid JELLYXMB_KDE_1080P -map /d/VitaFin-Env/iso/99-jellyxmb.squashfs /live/99-jellyxmb.squashfs' 2>&1 | Select-Object -Last 12
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Get-Item "$isoDir\99-jellyxmb.squashfs", $outIso | Select-Object FullName, @{N='MB';E={[math]::Round($_.Length/1MB,1)}} | Format-Table -AutoSize

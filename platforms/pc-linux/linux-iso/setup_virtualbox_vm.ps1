$ErrorActionPreference = 'Stop'
$vboxMgr = 'C:\Program Files\Oracle\VirtualBox\VBoxManage.exe'
$installer = 'D:\VitaFin-Env\downloads\VirtualBox-7.2.24-175303-Win.exe'
$iso = 'D:\VitaFin-Env\iso\JellyXMBOS-KDE-1080p.iso'
$vmName = 'JellyXMBOS-KDE-1080p'

if (-not (Test-Path $vboxMgr)) {
    Write-Host "VirtualBox n'est pas encore installe."
    if (Test-Path $installer) {
        Write-Host "Lancement de l'installeur officiel VirtualBox 7.2.24 ($installer)..."
        Write-Host "Accepte l'elevation administrateur (UAC), termine l'installation, puis relance ce script."
        Start-Process -FilePath $installer -Verb RunAs
    } else {
        Write-Host "Installe VirtualBox depuis https://www.virtualbox.org puis relance ce script."
    }
    exit 0
}

if (-not (Test-Path $iso)) {
    Write-Host "ISO introuvable : $iso"
    exit 1
}

$existing = & $vboxMgr list vms | Select-String "`"$vmName`""
if ($existing) {
    Write-Host "Suppression de l'ancienne VM $vmName..."
    & $vboxMgr controlvm $vmName poweroff 2>$null | Out-Null
    Start-Sleep -Seconds 1
    & $vboxMgr unregistervm $vmName --delete 2>$null | Out-Null
}

Write-Host "Creation de la VM VirtualBox '$vmName' (4 Go RAM, 4 CPU, 1080p, VT-x + SSD virtuel 10 Go)..."
$vdi = 'D:\VitaFin-Env\iso\JellyXMBOS-TestSSD.vdi'
if (Test-Path $vdi) { Remove-Item -Force $vdi }
& $vboxMgr createmedium disk --filename $vdi --size 10240 --format VDI
& $vboxMgr createvm --name $vmName --ostype Debian_64 --register
& $vboxMgr modifyvm $vmName --memory 4096 --cpus 4 --vram 128 --graphicscontroller vmsvga --accelerate3d off --firmware efi --audio-driver dsound --audio-out on --nic1 nat --boot1 dvd --boot2 disk --boot3 none --boot4 none
& $vboxMgr setextradata $vmName "GUI/LastGuestSizeHint" "1920,1080"
& $vboxMgr storagectl $vmName --name "SATA" --add sata --controller IntelAhci
& $vboxMgr storageattach $vmName --storagectl "SATA" --port 0 --device 0 --type hdd --medium $vdi --nonrotational on
& $vboxMgr storagectl $vmName --name "IDE" --add ide
& $vboxMgr storageattach $vmName --storagectl "IDE" --port 0 --device 0 --type dvddrive --medium $iso

Write-Host "Demarrage de $vmName dans VirtualBox..."
& $vboxMgr startvm $vmName --type gui

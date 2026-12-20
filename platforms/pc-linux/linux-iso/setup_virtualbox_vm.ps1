param(
    [string]$IsoPath = $(Join-Path $PSScriptRoot "out\JellyXMBOS-KDE-1080p.iso"),
    [string]$VdiPath = $(Join-Path $PSScriptRoot "out\JellyXMBOS-TestSSD.vdi")
)

$ErrorActionPreference = 'Stop'
$vboxMgr = 'C:\Program Files\Oracle\VirtualBox\VBoxManage.exe'
$vmName = 'JellyXMBOS-KDE-1080p'

if (-not (Test-Path $vboxMgr)) {
    Write-Host "VirtualBox is not installed. Download it from https://www.virtualbox.org and re-run this script."
    exit 1
}

if (-not (Test-Path $IsoPath)) {
    Write-Host "ISO not found: $IsoPath"
    exit 1
}

$existing = & $vboxMgr list vms | Select-String "`"$vmName`""
if ($existing) {
    & $vboxMgr controlvm $vmName poweroff 2>$null | Out-Null
    Start-Sleep -Seconds 1
    & $vboxMgr unregistervm $vmName --delete 2>$null | Out-Null
}

if (Test-Path $VdiPath) { Remove-Item -Force $VdiPath }
& $vboxMgr createmedium disk --filename $VdiPath --size 10240 --format VDI
& $vboxMgr createvm --name $vmName --ostype Debian_64 --register
& $vboxMgr modifyvm $vmName --memory 4096 --cpus 4 --vram 128 --graphicscontroller vmsvga --accelerate3d off --firmware efi --audio-driver dsound --audio-out on --nic1 nat --boot1 dvd --boot2 disk --boot3 none --boot4 none
& $vboxMgr setextradata $vmName "GUI/LastGuestSizeHint" "1920,1080"
& $vboxMgr storagectl $vmName --name "SATA" --add sata --controller IntelAhci
& $vboxMgr storageattach $vmName --storagectl "SATA" --port 0 --device 0 --type hdd --medium $VdiPath --nonrotational on
& $vboxMgr storagectl $vmName --name "IDE" --add ide
& $vboxMgr storageattach $vmName --storagectl "IDE" --port 0 --device 0 --type dvddrive --medium $IsoPath

& $vboxMgr startvm $vmName --type gui

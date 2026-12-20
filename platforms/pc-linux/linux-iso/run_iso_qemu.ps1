$ucrt = 'D:\VitaFin-Env\msys2\msys64\ucrt64\bin'
$ovmf = 'D:\VitaFin-Env\msys2\msys64\ucrt64\share\qemu\edk2-x86_64-code.fd'
$env:PATH = "$ucrt;$env:PATH"
$iso = 'D:\VitaFin-Env\iso\VitaFinOS-KDE-1080p.iso'
Write-Host "Demarrage UEFI de $iso dans QEMU (plus lent sans VT-x ; pour 60 FPS utilise setup_virtualbox_vm.ps1)..."
Start-Process -FilePath "$ucrt\qemu-system-x86_64.exe" -WorkingDirectory $ucrt -ArgumentList `
    '-machine','q35','-drive',"if=pflash,format=raw,readonly=on,file=$ovmf",'-cpu','max','-m','3072','-smp','4', `
    '-cdrom',$iso,'-boot','d','-vga','std','-display','sdl'

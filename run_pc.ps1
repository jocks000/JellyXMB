$dst = Join-Path $PSScriptRoot "dist\VitaFin-PC-1080p"
Start-Process -FilePath (Join-Path $dst "VitaFin-PC-1080p.exe") -WorkingDirectory $dst

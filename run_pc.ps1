$dst = Join-Path $PSScriptRoot "dist\JellyXMB-PC-1080p"
Start-Process -FilePath (Join-Path $dst "JellyXMB-PC-1080p.exe") -WorkingDirectory $dst

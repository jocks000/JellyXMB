$ErrorActionPreference = 'Continue'
Write-Host '=== VitaScale Tailscale Bridge for PS Vita ==='
$ips = Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue |
  Where-Object { $_.IPAddress -notmatch '^127\.|^169\.254\.' } |
  Select-Object InterfaceAlias, IPAddress
$ips | Format-Table -AutoSize

try {
  $null = New-NetFirewallRule -DisplayName 'VitaScale SOCKS5 1055' -Direction Inbound -Protocol TCP -LocalPort 1055 -Action Allow -ErrorAction SilentlyContinue
  $null = New-NetFirewallRule -DisplayName 'VitaScale API 10551' -Direction Inbound -Protocol TCP -LocalPort 10551 -Action Allow -ErrorAction SilentlyContinue
  $null = New-NetFirewallRule -DisplayName 'VitaScale Discover 10550' -Direction Inbound -Protocol UDP -LocalPort 10550 -Action Allow -ErrorAction SilentlyContinue
} catch {}

Write-Host 'Starting VitaScale SOCKS5 + Auto-Discovery Bridge (keep this window open)...'
python "$PSScriptRoot\vitascale_bridge.py"

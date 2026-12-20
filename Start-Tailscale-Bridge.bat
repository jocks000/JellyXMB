@echo off
powershell -ExecutionPolicy Bypass -File "%~dp0platforms\vitavpn\bridge\start_tailscale_bridge.ps1"
pause

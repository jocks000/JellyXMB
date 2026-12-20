<#
.SYNOPSIS
    Compile VitaFin.vpk nativement sous Windows avec VitaSDK + CMake + Ninja.
.EXAMPLE
    .\build.ps1
    .\build.ps1 -Clean
#>
param(
    [switch]$Clean,
    [string]$EnvRoot = "C:\Users\Public\VitaSDK-Env"
)

$ErrorActionPreference = "Stop"

$vitasdk = Join-Path $EnvRoot "vitasdk"
$cmakeDir = Get-ChildItem (Join-Path $EnvRoot "tools\cmake") -Directory | Select-Object -First 1
$ninjaDir = Join-Path $EnvRoot "tools\ninja"

if (-not (Test-Path "$vitasdk\bin\arm-vita-eabi-gcc.exe")) {
    throw "VitaSDK introuvable dans $vitasdk"
}

$env:VITASDK = ($vitasdk -replace '\\', '/')
$env:PATH = "$vitasdk\bin;$($cmakeDir.FullName)\bin;$ninjaDir;$env:PATH"

$buildDir = Join-Path $PSScriptRoot "build"
if ($Clean -and (Test-Path $buildDir)) {
    Remove-Item -Recurse -Force $buildDir
}

if (-not (Test-Path "$buildDir\build.ninja")) {
    Write-Host "[1/2] Configuration CMake (Ninja + VitaSDK)..."
    cmake -S $PSScriptRoot -B $buildDir -G Ninja
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

Write-Host "[2/2] Compilation de VitaFin.vpk..."
cmake --build $buildDir
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$vpk = Get-Item (Join-Path $buildDir "VitaFin.vpk")
Write-Host ("Succes ! {0} ({1:N1} Ko)" -f $vpk.FullName, ($vpk.Length / 1KB))

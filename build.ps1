param(
    [switch]$Clean,
    [string]$VitaSdk = $env:VITASDK
)

$ErrorActionPreference = "Stop"

if (-not $VitaSdk -or -not (Test-Path "$VitaSdk\bin\arm-vita-eabi-gcc.exe")) {
    throw "VITASDK introuvable. Definissez la variable d'environnement VITASDK ou passez -VitaSdk <chemin>."
}

$env:VITASDK = ($VitaSdk -replace '\\', '/')
$env:PATH = "$VitaSdk\bin;$env:PATH"

$buildDir = Join-Path $PSScriptRoot "build"
if ($Clean -and (Test-Path $buildDir)) {
    Remove-Item -Recurse -Force $buildDir
}

if (-not (Test-Path "$buildDir\build.ninja")) {
    Write-Host "[1/2] Configuration CMake (Ninja + VitaSDK)..."
    cmake -S $PSScriptRoot -B $buildDir -G Ninja
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

Write-Host "[2/2] Compilation de JellyXMB.vpk..."
cmake --build $buildDir
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$vpk = Get-Item (Join-Path $buildDir "JellyXMB.vpk")
Write-Host ("Succes ! {0} ({1:N1} Ko)" -f $vpk.FullName, ($vpk.Length / 1KB))

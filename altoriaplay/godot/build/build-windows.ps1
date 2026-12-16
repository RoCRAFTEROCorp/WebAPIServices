param(
    [string]$Godot = "godot",
    [string]$Project = (Join-Path $PSScriptRoot ".."),
    [switch]$BuildLuauExtension
)
$ErrorActionPreference = "Stop"
$Project = (Resolve-Path $Project).Path
$Output = Join-Path $Project "build\windows"
New-Item -ItemType Directory -Force -Path $Output | Out-Null
if ($BuildLuauExtension) {
    $Extension = Join-Path $Project "extensions\luau_runtime"
    cmake -S $Extension -B (Join-Path $Extension "build") -A x64
    cmake --build (Join-Path $Extension "build") --config Release --parallel
    if ($LASTEXITCODE -ne 0) { throw "Luau GDExtension build failed" }
    $Dll = Get-ChildItem (Join-Path $Extension "build") -Filter "altoria_luau.dll" -Recurse | Select-Object -First 1
    if (-not $Dll) { throw "Built Luau extension DLL was not found" }
    $Bin = Join-Path $Project "bin\windows"
    New-Item -ItemType Directory -Force -Path $Bin | Out-Null
    Copy-Item $Dll.FullName (Join-Path $Bin "altoria_luau.dll") -Force
}
& $Godot --headless --path $Project --editor --quit
if ($LASTEXITCODE -ne 0) { throw "Godot project import/check failed" }
& $Godot --headless --path $Project --export-release "Windows Player" (Join-Path $Output "AltoriaPlayPlayer.exe")
if ($LASTEXITCODE -ne 0) { throw "Windows Player export failed. Install Godot 4.8 export templates." }
& $Godot --headless --path $Project --export-release "Windows Studio" (Join-Path $Output "AltoriaPlayStudio.exe")
if ($LASTEXITCODE -ne 0) { throw "Windows Studio export failed. Install Godot 4.8 export templates." }
& $Godot --headless --path $Project --export-release "Windows Dedicated Server" (Join-Path $Output "AltoriaPlayServer.exe")
if ($LASTEXITCODE -ne 0) { throw "Windows server export failed. Install Godot 4.8 export templates." }
Write-Host "Exports written to $Output"
Write-Host 'Run server: $env:ALTORIAPLAY_GAME_SERVER_KEY="..."; .\AltoriaPlayServer.exe --headless -- --game-id=1 --port=7777 --host=PUBLIC_HOST'

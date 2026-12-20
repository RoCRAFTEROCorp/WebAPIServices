[CmdletBinding()]
param(
    [switch]$Export,
    [string]$GodotExe = ""
)

$ErrorActionPreference = 'Stop'
$ProjectDir = $PSScriptRoot
$ProjectFile = Join-Path $ProjectDir 'AltoriaPlayCSharp.csproj'
$GodotProject = Join-Path $ProjectDir 'project.godot'

if (-not (Test-Path -LiteralPath $ProjectFile)) {
    throw "No se encuentra el proyecto .NET de Godot: $ProjectFile"
}
if (-not (Test-Path -LiteralPath $GodotProject)) {
    throw "No se encuentra project.godot en: $ProjectDir"
}

Write-Host "Compilando el proyecto Godot 4.8 .NET independiente:" -ForegroundColor Cyan
Write-Host "  $ProjectFile"
Write-Host "No se utiliza el AltoriaPlayCSharp.csproj de la carpeta superior."

Push-Location $ProjectDir
try {
    # Limpia solamente los artefactos temporales del proyecto Godot_v2.
    & dotnet clean $ProjectFile --configuration Debug
    if ($LASTEXITCODE -ne 0) {
        throw "dotnet clean terminó con código $LASTEXITCODE"
    }

    $TempObj = Join-Path $ProjectDir '.godot\mono\temp\obj'
    if (Test-Path -LiteralPath $TempObj) {
        Remove-Item -LiteralPath $TempObj -Recurse -Force
    }

    & dotnet build $ProjectFile --configuration Debug
    if ($LASTEXITCODE -ne 0) {
        throw "La compilación de Godot_v2 falló con código $LASTEXITCODE"
    }

    Write-Host "Compilación C# completada correctamente." -ForegroundColor Green

    if ($Export) {
        if ([string]::IsNullOrWhiteSpace($GodotExe)) {
            throw "Para exportar indica -GodotExe con la ruta del ejecutable Godot 4.8 .NET."
        }
        if (-not (Test-Path -LiteralPath $GodotExe)) {
            throw "No se encuentra el ejecutable Godot: $GodotExe"
        }

        $OutputDir = Join-Path (Split-Path (Split-Path $ProjectDir -Parent) -Parent) 'AltoriaPlayGodotRelease\Windows_x64'
        New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
        $OutputExe = Join-Path $OutputDir 'AltoriaPlayCSharp_windows_x64.exe'
        & $GodotExe --headless --path $ProjectDir --export-release 'Windows Desktop' $OutputExe
        if ($LASTEXITCODE -ne 0) {
            throw "La exportación de Godot falló con código $LASTEXITCODE"
        }
        Write-Host "Exportación completada: $OutputExe" -ForegroundColor Green
    }
}
finally {
    Pop-Location
}

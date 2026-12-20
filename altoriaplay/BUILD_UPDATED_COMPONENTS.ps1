[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',
    [string]$GodotExe = '',
    [switch]$ExportWindows
)

$ErrorActionPreference = 'Stop'
$BackendDir = $PSScriptRoot
$GodotDir = Join-Path $BackendDir 'godot_v2'
$GodotProject = Join-Path $GodotDir 'AltoriaPlayCSharp.csproj'
$OutputDir = Join-Path $BackendDir 'build'

$GoCommand = Get-Command 'go' -ErrorAction Stop
$DotnetCommand = Get-Command 'dotnet' -ErrorAction Stop
if (-not (Test-Path -LiteralPath (Join-Path $BackendDir 'go.mod'))) {
    throw "No se encuentra go.mod en $BackendDir"
}
if (-not (Test-Path -LiteralPath $GodotProject)) {
    throw "No se encuentra el proyecto C# de Godot: $GodotProject"
}
if (-not (Test-Path -LiteralPath (Join-Path $GodotDir 'project.godot'))) {
    throw "No se encuentra project.godot en $GodotDir"
}

New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null

Write-Host '== 1/2: tests y compilacion del backend Go ==' -ForegroundColor Cyan
Push-Location $BackendDir
try {
    # -mod=mod permite descargar las dependencias y generar go.sum cuando haga falta.
    & $GoCommand.Source test -mod=mod ./...
    if ($LASTEXITCODE -ne 0) {
        throw "Los tests Go han fallado (codigo $LASTEXITCODE). No se continua con la compilacion."
    }

    $ServerExe = Join-Path $OutputDir 'altoriaplay-server.exe'
    & $GoCommand.Source build -mod=mod -o $ServerExe ./cmd/server
    if ($LASTEXITCODE -ne 0) {
        throw "La compilacion del servidor Go ha fallado (codigo $LASTEXITCODE)."
    }
    Write-Host "Servidor Go compilado: $ServerExe" -ForegroundColor Green
}
finally {
    Pop-Location
}

Write-Host '== 2/2: compilacion del cliente Godot C# ==' -ForegroundColor Cyan
Push-Location $GodotDir
try {
    & $DotnetCommand.Source restore $GodotProject
    if ($LASTEXITCODE -ne 0) {
        throw "dotnet restore ha fallado (codigo $LASTEXITCODE)."
    }

    & $DotnetCommand.Source build $GodotProject --configuration $Configuration --no-restore
    if ($LASTEXITCODE -ne 0) {
        throw "La compilacion de Godot_v2 ha fallado (codigo $LASTEXITCODE)."
    }
    Write-Host "Cliente Godot C# compilado ($Configuration)." -ForegroundColor Green

    if ($ExportWindows) {
        if ([string]::IsNullOrWhiteSpace($GodotExe)) {
            throw 'Para exportar indica -GodotExe con la ruta de Godot 4.8 .NET.'
        }
        if (-not (Test-Path -LiteralPath $GodotExe)) {
            throw "No se encuentra Godot: $GodotExe"
        }
        $ExportDir = Join-Path $OutputDir 'AltoriaPlayGodotRelease'
        New-Item -ItemType Directory -Force -Path $ExportDir | Out-Null
        $ClientExe = Join-Path $ExportDir 'AltoriaPlayCSharp_windows_x64.exe'
        & $GodotExe --headless --path $GodotDir --export-release 'Windows Desktop' $ClientExe
        if ($LASTEXITCODE -ne 0) {
            throw "La exportacion Windows de Godot ha fallado (codigo $LASTEXITCODE)."
        }
        Write-Host "Cliente Godot exportado: $ClientExe" -ForegroundColor Green
    }
}
finally {
    Pop-Location
}

Write-Host 'Backend y cliente compilados correctamente.' -ForegroundColor Green

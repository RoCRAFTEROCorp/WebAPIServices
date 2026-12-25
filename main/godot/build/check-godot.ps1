param([string]$Godot = "godot", [string]$Project = (Join-Path $PSScriptRoot ".."))
$ErrorActionPreference = "Stop"
$Project = (Resolve-Path $Project).Path
& $Godot --headless --path $Project --script res://tests/format_codec_smoke.gd
if ($LASTEXITCODE -ne 0) { throw "Format codec smoke tests failed" }
& $Godot --headless --path $Project --editor --quit
if ($LASTEXITCODE -ne 0) { throw "Godot editor import/script validation failed" }
Write-Host "Godot 4.8 import and format smoke checks passed."

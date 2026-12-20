@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0BUILD_GODOT_V2_X64.ps1"
if errorlevel 1 (
  echo.
  echo La compilacion ha fallado. Revisa los errores anteriores.
  pause
  exit /b 1
)
echo.
echo Compilacion completada.
pause

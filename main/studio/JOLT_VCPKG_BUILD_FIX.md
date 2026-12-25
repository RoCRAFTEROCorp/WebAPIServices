# AltoriaPlay: corrección de detección de Jolt en Windows

## Causa confirmada

`BUILD-WINDOWS.bat` no pasaba `CMAKE_TOOLCHAIN_FILE` a CMake. Aunque se hubiera
instalado `joltphysics:x64-windows` con vcpkg, `find_package(Jolt CONFIG QUIET)`
se ejecutaba sin el prefijo `installed/x64-windows` de vcpkg y AltoriaPlay seguía
mostrando el fallback de física integrada.

La documentación de uso del port `joltphysics` de vcpkg especifica:

```cmake
find_package(Jolt CONFIG REQUIRED)
target_link_libraries(main PRIVATE Jolt::Jolt)
```

## Cambios realizados

- `BUILD-WINDOWS.bat` detecta `VCPKG_ROOT` desde el entorno, `C:\vcpkg` (también admite `C:\dev\vcpkg`) o
  `%USERPROFILE%\vcpkg`.
- Comprueba que existen `vcpkg.exe` y `scripts/buildsystems/vcpkg.cmake`.
- Ejecuta `vcpkg install joltphysics:x64-windows` para asegurar que el paquete
  está instalado en el triplet correcto.
- Pasa `CMAKE_TOOLCHAIN_FILE` y `VCPKG_TARGET_TRIPLET=x64-windows` a la primera
  configuración CMake.
- Utiliza `%LOCALAPPDATA%\AltoriaPlayStudioBuild-vcpkg` como árbol de build nuevo
  para evitar reutilizar un `CMakeCache.txt` creado sin el toolchain.
- `CMakeLists.txt` añade `ALTORIA_REQUIRE_JOLT`. El BAT lo habilita, de modo que
  CMake detiene la configuración con un diagnóstico claro si no se encuentra
  el paquete/target `Jolt::Jolt`; ya no continúa silenciosamente con la física
  integrada.

## Cómo utilizarlo

1. Asegúrate de que vcpkg está en `C:\vcpkg` (también admite `C:\dev\vcpkg`) o establece la variable de
   entorno `VCPKG_ROOT` a la carpeta raíz de tu instalación.
2. Desde `altoriaplay\studio`, ejecuta `BUILD-WINDOWS.bat`.
3. El script instala/valida Jolt, configura con el toolchain y compila Studio,
   Player, CLI y Dedicated Server.

También se puede comprobar manualmente:

```powershell
$env:VCPKG_ROOT = 'C:\dev\vcpkg'
Test-Path "$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake"
& "$env:VCPKG_ROOT\vcpkg.exe" install joltphysics:x64-windows
cmake -S . -B "$env:LOCALAPPDATA\AltoriaPlayStudioBuild-vcpkg" `
  -G 'Visual Studio 17 2022' -A x64 `
  "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  -DVCPKG_TARGET_TRIPLET=x64-windows `
  -DALTORIA_REQUIRE_JOLT=ON
```

## Verificación realizada en este entorno

- CMake sin paquete Jolt y `ALTORIA_REQUIRE_JOLT=ON`: falla con el mensaje
  intencional que indica cómo proporcionar el toolchain y el target requerido.
- CMake con un paquete de prueba que exporta el target `Jolt::Jolt`: reconoce
  el paquete y emite `Altoria: Jolt Physics found, enabling Jolt backend`.
- Compilación headless del proyecto sin Jolt: correcta.
- CTest: 4/4 pruebas pasadas.

**Límite:** no se ejecutó el `.bat` en Windows ni se compiló el backend contra la
biblioteca Jolt real en este entorno Linux. La prueba con el target simulado
verifica la detección CMake, no la compatibilidad ABI/API ni la compilación de
`jolt-backend.cpp` con la versión instalada de Jolt.

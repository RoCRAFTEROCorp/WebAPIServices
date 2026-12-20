# Compilar AltoriaPlay Luau con SCons

Desde `altoriaplay/godot/extensions/luau_runtime`:

```powershell
py -m pip install scons
scons platform=windows target=template_debug arch=x86_64 -j8
```

Para una compilación release:

```powershell
scons platform=windows target=template_release arch=x86_64 -j8
```

Requisitos: Python 3, SCons, Git, CMake y Visual Studio 2022 con la carga
"Desarrollo para el escritorio con C++". Ejecuta los comandos desde
"Developer PowerShell for VS 2022" para que MSVC esté en el PATH.

El primer build clona `godot-cpp` y Luau en `build_deps/`, compila ambas
dependencias y después enlaza `src/luau_runtime.cpp`. Las bibliotecas se
colocan en `godot/bin/windows/altoria_luau.dll` (o en `bin/linux` /
`bin/macos` para esas plataformas), que coincide con las rutas del archivo
`altoria_luau.gdextension`.

Por defecto se conserva el pin existente `godot-4.4-stable` para godot-cpp
y `0.675` para Luau. Se pueden cambiar con `godot_cpp_tag=...` y `luau_tag=...`.
Este script no demuestra compatibilidad binaria con Godot 4.8: después de
compilar, hay que probar la extensión cargándola en la versión exacta del
editor/proyecto.

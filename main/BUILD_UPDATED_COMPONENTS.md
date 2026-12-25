# Compilación del backend y del cliente actualizado

Desde PowerShell, abre la carpeta `altoriaplay` y ejecuta:

```powershell
.\BUILD_UPDATED_COMPONENTS.ps1
```

El script ejecuta `go test ./...`, compila `cmd/server` a `build\altoriaplay-server.exe`, restaura NuGet y compila el cliente de `godot_v2` con la configuración `Release`. La primera ejecución necesita conexión a Internet para descargar módulos Go y paquetes NuGet.

Para generar también el ejecutable Windows del cliente (necesitas Godot 4.8 .NET instalado):

```powershell
.\BUILD_UPDATED_COMPONENTS.ps1 -ExportWindows -GodotExe 'C:\Godot\Godot_v4.8-stable_mono_win64.exe'
```

La exportación usa el preset `Windows Desktop` x86_64. El proyecto C# que se compila es `godot_v2\AltoriaPlayCSharp.csproj`, junto al `project.godot`; no se debe compilar el proyecto C# duplicado de otra carpeta.

El ZIP contiene el código fuente integrado, no un binario recompilado: esta entrega se generó en un entorno sin `dotnet` ni Godot, por lo que la compilación real debe ejecutarse en el equipo de desarrollo.

# AltoriaPlay Godot 4.8 .NET — corrección de compilación

## Qué provoca el error

El registro que acompaña a esta revisión muestra que se está publicando el archivo:

`C:\Users\ALAINIKER\Desktop\Documents\altoria-play-c-sharp\AltoriaPlayCSharp.csproj`

Ese proyecto superior incorpora por globbing los archivos C# que están en la raíz y vuelve a incorporar los de `WebAPIServices\altoriaplay\godot_v2`. También estaba incorporando los dos archivos del directorio extraído `altoriaplay_settings_purchase_fix`. Esto genera `CS0101`, `CS0102` y `CS0111` por tipos, propiedades y métodos duplicados.

Además, al compilar ese proyecto superior se incluye `godot_v2\DedicatedServer\Program.cs` como parte del cliente Godot, lo que produce errores de tipos como `Task`, `HttpMethod` y `CancellationToken` fuera de su proyecto previsto.

## Aplicar el paquete

1. Cierra Godot y Visual Studio/Rider.
2. Extrae el ZIP de correcciones en la carpeta que contiene `WebAPIServices` (por ejemplo, `C:\Users\ALAINIKER\Desktop\Documents\altoria-play-c-sharp`). Acepta combinar y reemplazar los archivos.
3. Elimina la carpeta antigua `altoriaplay_settings_purchase_fix` de esa carpeta superior si todavía existe. Los cambios de esa carpeta ya están incorporados en `WebAPIServices\altoriaplay`.
4. Abre en Godot **este** proyecto: `WebAPIServices\altoriaplay\godot_v2\project.godot`. No abras el proyecto superior `altoria-play-c-sharp` para compilar esta versión.
5. Ejecuta `BUILD_GODOT_V2_X64.bat` dentro de `WebAPIServices\altoriaplay\godot_v2`, o ejecuta el script PowerShell desde esa carpeta.

El archivo `AltoriaPlayCSharp.csproj` de `godot_v2` ya excluye `DedicatedServer/**/*.cs`. El servidor dedicado conserva su proyecto independiente `DedicatedServer\AltoriaPlayDedicatedServer.csproj`.

## Exportar Windows x64

El preset `Windows Desktop` queda configurado como `x86_64` y escribe en `AltoriaPlayGodotRelease\Windows_x64`.

Para compilar y exportar desde PowerShell:

```powershell
.\BUILD_GODOT_V2_X64.ps1 -Export -GodotExe "C:\ruta\Godot_v4.8-stable_mono_win64.exe"
```

Sustituye la ruta por la ubicación real del ejecutable Godot 4.8 .NET. También puedes abrir el proyecto `godot_v2` en el editor y elegir el preset `Windows Desktop`.

## Importante

- Este paquete no modifica ni borra tu proyecto superior ni la carpeta antigua automáticamente.
- La compilación se debe ejecutar desde el proyecto `godot_v2` incluido en `WebAPIServices`.
- `DedicatedServer` se compila por separado cuando necesites construir el servidor dedicado.
- Los ajustes de cuenta y la protección de compras están incluidos en los archivos Go/C# actualizados del paquete.

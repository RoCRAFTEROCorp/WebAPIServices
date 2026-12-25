# AltoriaPlay Godot 4.8 .NET — apertura y compilación desde el editor

## Abrir el proyecto correcto

Desde el Project Manager de Godot 4.8 .NET, usa **Importar** y selecciona el
archivo `project.godot` de esta misma carpeta (`godot_v2`). No abras el proyecto
C# que pueda existir en la raíz de la solución superior.

La estructura correcta es:

```text
WebAPIServices/
└── altoriaplay/
    └── godot_v2/
        ├── project.godot
        ├── AltoriaPlayCSharp.csproj
        ├── AltoriaPlayCSharp.sln
        ├── Main.cs
        ├── Main.API.cs
        ├── Main.Avatar.cs
        ├── Main.Pages.cs
        ├── Main.Player.cs
        ├── Main.Studio.cs
        ├── Main.ThreeD.cs
        ├── LuauRuntime.cs
        ├── CoreGuiRuntime.cs
        └── DedicatedServer/
            └── AltoriaPlayDedicatedServer.csproj
```

Godot usa el `AltoriaPlayCSharp.csproj` situado junto al `project.godot`.

## Por qué aparecían las definiciones duplicadas

El registro de compilación proporcionado muestra que se estaba publicando un
`AltoriaPlayCSharp.csproj` de la carpeta superior. Ese proyecto incorporaba por
globbing los archivos `.cs` de su raíz y volvía a incorporar los de
`WebAPIServices/altoriaplay/godot_v2`. También incorporaba fuentes de la carpeta
extraída `altoriaplay_settings_purchase_fix`. Esto provocaba errores como
`CS0101`, `CS0102` y `CS0111`.

El proyecto correcto es el de `godot_v2`. Su archivo `.csproj` excluye de forma
explícita `DedicatedServer/**/*.cs`, de modo que el programa del servidor no se
compila como parte del cliente Godot.

## Compilar y exportar desde Godot

1. Abre `godot_v2/project.godot` desde el Project Manager.
2. Espera a que Godot complete la importación y la restauración de NuGet.
3. Pulsa **Build** (icono de martillo) en la barra superior del editor.
4. Para ejecutar el cliente, pulsa **Play**.
5. Para exportar, abre **Proyecto > Exportar**, elige **Windows Desktop** y usa
   **Exportar proyecto**.

El preset Windows Desktop ya tiene `binary_format/architecture="x86_64"`.
No selecciones `win-arm64` para un equipo Windows Intel/AMD.

## Servidor dedicado

`DedicatedServer/AltoriaPlayDedicatedServer.csproj` permanece independiente.
No se debe agregar al proyecto cliente ni abrirlo para compilar el cliente.

## Limitación de validación

Este paquete se ha preparado para abrirse y compilarse desde Godot 4.8 .NET,
pero no se pudo ejecutar el editor Godot ni una compilación .NET completa en el
entorno donde se generó. La validación final debe hacerse desde el editor local.

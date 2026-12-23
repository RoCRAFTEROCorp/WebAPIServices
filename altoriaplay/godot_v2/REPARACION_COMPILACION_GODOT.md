# Reparación de compilación — AltoriaPlay Godot 4.8 .NET

## Causa confirmada por el registro

El comando de compilación apunta correctamente a:

`altoriaplay/godot_v2/AltoriaPlayCSharp.csproj`

El problema era la inclusión automática recursiva de archivos C# del SDK de
.NET. Dentro de esa carpeta del proyecto también hay subcarpetas `altoriaplay/`
y `godot_v2/` con copias anidadas del repositorio/proyectos. La configuración
anterior excluía `godot_v2/**/*.cs`, pero no `altoriaplay/**/*.cs`.

Por eso el mismo build mezclaba:

- Las fuentes del cliente Godot V2 de la raíz.
- Otras fuentes del cliente en `altoriaplay/godot/`.
- Copias anidadas de `Main.cs`, `LuauRuntime.cs` y `DedicatedServer/Program.cs`.

Esto provocaba los errores `CS0101`, `CS0111`, `CS0102` y errores secundarios
`CS0246`. No se deben ocultar esos errores ni editar las clases para cambiarles
el nombre: se debe impedir que el proyecto compile las copias ajenas.

## Corrección aplicada

`AltoriaPlayCSharp.csproj` ahora excluye del cliente:

- `DedicatedServer/**/*.cs` — el servidor tiene su propio `.csproj`.
- `altoriaplay/**/*.cs` — copias de otros proyectos anidadas bajo esa carpeta.
- `godot_v2/**/*.cs` — copias anidadas del cliente Godot V2.

El cliente sigue compilando sus archivos C# de la raíz y los importadores de
`Formats/`.

## Abrir y compilar

1. Extrae el ZIP en una carpeta nueva (no encima de la extracción con errores).
2. En Godot **4.8 .NET**, importa el `project.godot` de `altoriaplay/godot_v2/`.
3. Espera a que termine la importación y la restauración de NuGet.
4. Pulsa **Build** en el editor. Después pulsa **Play**.

Si Godot conserva resultados de la compilación anterior, cierra el editor,
elimina la carpeta `altoriaplay/godot_v2/.godot/` y vuelve a abrir el proyecto.
Godot regenerará esa caché; no elimines los archivos `.cs`, `.tscn` ni el
`project.godot`.

## Servidor dedicado

El servidor es independiente y se compila desde:

`altoriaplay/godot_v2/DedicatedServer/AltoriaPlayDedicatedServer.csproj`

No se debe agregar `DedicatedServer/Program.cs` al ensamblado del cliente.

## Alcance de la verificación

La corrección se basa en los errores y la lista de fuentes del registro aportado:
las declaraciones duplicadas y los `CS0246` procedían de las carpetas anidadas
que ahora se excluyen. Este entorno no dispone de Godot 4.8 .NET ni del SDK
.NET 10 para ejecutar aquí la compilación de Windows; por tanto, el resultado
final debe confirmarse con **Build** en el editor local.

# Reparación de compilación Godot 4.8 .NET — segunda pasada

Esta actualización corrige los tres errores concretos del registro de compilación del 23/12/2026.

## Cambios

1. `Formats/AltoriaModelImporter.cs`: se añadió `using System.Linq;` para resolver `parts.Select(...)` (CS1061).
2. `Main.Player.cs`: se cambiaron los manejadores `CharacterAdded` y `CharacterRemoving` a lambdas con cuerpo. El parámetro `_` anterior representaba el `CharacterBody3D` y el código intentaba asignarle el `Task` devuelto por `RunClientScriptsAsync` (CS0029). Ahora el parámetro se llama `_character` y la tarea se descarta explícitamente dentro del cuerpo.

## Resultado esperado

Los tres errores reportados (CS1061 y dos CS0029) quedan corregidos en el código fuente. No se han suprimido diagnósticos ni se han desactivado comprobaciones.

Las advertencias de nulabilidad CS8604 y CS8602 del registro anterior no impedían compilar y se mantienen para una revisión separada.

## Validación

El entorno de modificación no dispone de Godot 4.8 .NET ni del SDK .NET 10 de Windows, así que esta entrega no afirma que se haya ejecutado una compilación nativa. Debe confirmarse en el entorno Godot Windows con `dotnet build AltoriaPlayCSharp.csproj -c Debug`.

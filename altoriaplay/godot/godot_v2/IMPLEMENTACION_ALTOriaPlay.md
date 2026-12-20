# Estado de implementación — AltoriaPlay C# / Godot 4.8 Mono

Este proyecto es la aplicación cliente C# de Godot. No es el proyecto nativo Altoria Studio C++20 que aparece en el README del backend.

## Cambios de esta entrega

### API / Studio
- Se limpió `Main.API.cs`: el archivo de entrada recibido mezclaba una línea de compilador, una copia de `Main.cs` y el código real de API. Se conservó únicamente el archivo C# API.
- Se corrigió `PUT /games/{id}/assets` para enviar `{"assets":[{"asset_id":...,"required":true}]}`
- Se añadió descarga directa `GET /assets/{id}/download`.
- `POST /games/{id}/join` solicita el transporte `tcp`.
- Se retiraron del cliente Godot las funciones de control interno de servidores. Las rutas `/internal/game-servers/*` requieren `X-AltoriaPlay-Server-Key` y solo están en el proceso dedicado.
- La navegación secundaria de Studio permanece en todas las pestañas.
- La subida de desarrollo usa `POST /assets/uploads`, `PUT /assets/uploads/{upload_id}/chunks/{index}`, `GET` de estado, `POST` de finalización y `DELETE` de cancelación; envía SHA-256 por sesión.
- La interfaz permite listar, consultar, descargar, editar metadatos, crear versiones, subir una nueva versión de archivo y eliminar assets; permite asociar y descargar dependencias de juego.
- Las subidas de assets utilizan sesiones: SHA-256, bloques binarios, consulta del estado, cancelación y finalización con validación en servidor. Cada asset admite como máximo 50 MiB según el límite documentado (el servidor puede configurarlo por debajo).

### Editor de avatar
- Vista previa 3D de cuerpo base con seis regiones de color: `head`, `torso`, `left_arm`, `right_arm`, `left_leg`, `right_leg`.
- Los colores se guardan mediante `PUT /users/me/avatar/body-colors`, con el body `{"colors":{...}}`.
- Los artículos del inventario se equipan y retiran a través de los endpoints de avatar. El editor también permite comprar artículos publicados desde el catálogo.
- La vista previa descarga los blobs de artículos equipados mediante el endpoint de avatar e importa geometría GLB/glTF con el importador nativo de Godot. Los blobs ATPM/ATXM y prendas basadas en texturas todavía necesitan sus importadores/renderizadores específicos; cuando no se reconoce un formato, el editor conserva el cuerpo base y muestra el estado.

### Player C# y servidor dedicado de referencia
- Player solicita matchmaking, obtiene un ticket de un solo uso, descarga la versión ATPF inmutable, comprueba SHA-256, conecta al host TCP anunciado y envía el ticket. El token Bearer del usuario nunca se reenvía al servidor de juego.
- Inicia/termina la sesión de presencia del juego con los endpoints de presencia.
- Se añadió `DedicatedServer/AltoriaPlayDedicatedServer.csproj`, un proceso .NET separado que registra el servidor, renueva heartbeat, canjea tickets y se desregistra al cerrar.
- El Player y ese servidor C# usan un protocolo de referencia local: prefijo de longitud de 4 bytes little-endian + JSON UTF-8. Primer mensaje `{"type":"join","ticket":"..."}`; después admite `leave` y `ping`.

**Compatibilidad:** este protocolo C# de referencia no implementa el sobre ATN2 descrito para el motor C++ nativo. No es interoperable con el Game Server C++ hasta implementar el mismo protocolo de transporte. La conexión de juego no cifra los mensajes; no debe exponerse a redes no confiables en producción.

### CoreGUI y Luau
- `CoreGuiRuntime` añade HUD y consola de desarrollo dentro de la vista del Player. Es una capa UI propia de Godot, no paridad con la API CoreGui de Roblox.
- `LuauRuntime` detecta y ejecuta el CLI externo `luau`, configurable con `ALTORIAPLAY_LUAU_EXECUTABLE` o PATH. El binario no está incluido en el ZIP y no existe un runtime Luau embebido en esta entrega.
- El puente externo no implementa un sandbox de sistema operativo. Ejecutar solo scripts locales confiables.

## Qué sigue siendo necesario para un motor de juego completo

Este ZIP todavía no incluye:
- Simulación autoritativa del servidor (física, colisiones y reglas del juego).
- Replicación de DataModel, snapshots/deltas, predicción y reconciliación.
- Runtime Luau embebido con contextos separados cliente/servidor, remoting y límites de ejecución.
- ATN2, canales, negociación de capacidades, compresión y transporte cifrado.
- Importador específico ATPM/ATXM y soporte OBJ, además del renderizado de prendas clásicas/texturas. En esta versión solo se importan mallas GLB/glTF; los demás blobs todavía no se convierten en geometría.
- Integración completa de CoreGUI con servicios replicados y ciclo de vida de scripts.

## Compilación

El cliente requiere Godot 4.8 Mono y .NET 10, según `AltoriaPlayCSharp.csproj`.

El servidor dedicado es independiente:
```bash
dotnet run --project DedicatedServer/AltoriaPlayDedicatedServer.csproj
```
Requiere variables de entorno:
- `ALTORIA_API_URL`
- `ALTORIAPLAY_GAME_SERVER_KEY`
- `ALTORIAPLAY_GAME_ID`
- `ALTORIAPLAY_GAME_VERSION`
- `ALTORIAPLAY_HOST`
- Opcional: `ALTORIAPLAY_BIND`, `ALTORIAPLAY_PORT`, `ALTORIAPLAY_MAX_PLAYERS`, `ALTORIAPLAY_PLACE`

`ALTORIAPLAY_GAME_VERSION` es el número de la última versión publicada, no su ID de versión. Usa `0` para juegos legado sin historial de versiones. La clave debe ser el mismo secreto aleatorio configurado en el proceso Go del backend, no debe añadirse al cliente, al repositorio ni al ATPF.

La compilación de Godot y del servidor dedicado no se ha podido ejecutar en este entorno porque no están instalados Godot Mono ni el SDK .NET. Recompila ambos proyectos en tu equipo antes de usarlo con usuarios.

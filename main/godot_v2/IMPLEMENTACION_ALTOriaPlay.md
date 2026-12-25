# Estado de implementación — AltoriaPlay C# / Godot 4.8 Mono

Este proyecto es la aplicación cliente C# de Godot. No es el proyecto nativo Altoria Studio C++20 que aparece en el README del backend.

## Cambios de esta entrega

### API / Studio
- Se limpió `Main.API.cs`: el archivo de entrada recibido mezclaba una línea de compilador, una copia de `Main.cs` y el código real de API. Se conservó únicamente el archivo C# API.
- Se corrigió `PUT /games/{id}/assets` para enviar `{"assets":[{"asset_id":...,"required":true}]}`
- Se añadió descarga directa `GET /assets/{id}/download`.
- `POST /games/{id}/join` anuncia TCP y UDP y elige una instancia compatible.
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
- Player solicita matchmaking anunciando TCP y UDP, obtiene un ticket de un solo uso, descarga la versión ATPF inmutable, comprueba SHA-256 y conecta usando el transporte devuelto por el backend. El token Bearer del usuario nunca se reenvía al servidor de juego.
- Al aceptar el ticket, el cliente instancia un `AltoriaPlayer` y un `CharacterBody3D` real dentro del `Workspace` del DataModel activo. El personaje incluye colisión física, malla/cabeza y `Humanoid`; la cámara lo sigue y WASD/Espacio controla su movimiento.
- El cliente crea un DataModel Godot-backed (`game`, `Workspace`, `Players`, `ReplicatedStorage`, `ServerStorage`, `ServerScriptService` y servicios adicionales). Las acciones de creación/cambio/parentado/destrucción del puente Luau se aplican como nodos Godot reales.
- Cliente y servidor procesan `PlayerAdded`, `CharacterAdded`, `CharacterRemoving` y `PlayerRemoving`; el servidor publica estados de jugador, recibe movimiento secuenciado, valida velocidad declarada y transmite `player_left`.
- `DedicatedServer/AltoriaPlayDedicatedServer.csproj` es un proceso .NET separado que registra el servidor, renueva heartbeat y canjea tickets. `ALTORIAPLAY_TRANSPORT=tcp|udp` selecciona el transporte por proceso. Para ofrecer ambos, ejecuta una instancia TCP y otra UDP para la misma versión del juego.
- El protocolo TCP de referencia usa un prefijo de longitud de 4 bytes little-endian + JSON UTF-8. UDP usa datagramas JSON con token de sesión, validación de secuencia de movimiento, reintento de saludo y expiración por inactividad. El backend Go admite matchmaking TCP/UDP y filtra por las capacidades anunciadas por el Player.
- La física del avatar se ejecuta en el cliente; el servidor conserva posiciones y limita velocidad/altura declaradas, pero no es todavía una simulación física autoritativa. UDP no implementa fiabilidad/orden general ni DTLS. Este protocolo C# tampoco equivale al sobre ATN2 del motor C++ nativo.

### CoreGUI y Luau
- `CoreGuiRuntime` añade HUD y consola de desarrollo dentro de la vista del Player. Es una capa UI propia de Godot, no paridad con la API CoreGui de Roblox.
- `LuauRuntime` ejecuta el CLI oficial externo `luau`, configurable con `ALTORIAPLAY_LUAU_EXECUTABLE` o PATH. El binario no está incluido en el ZIP y no existe un VM embebido en esta entrega.
- El adaptador de scripts expone un subconjunto DataModel (`game:GetService`, objetos, jerarquía, `Instance.new`, señales, `Vector3`, `Color3`, `CFrame` básico, `Humanoid`, `RemoteEvent`, `ModuleScript.Source` y `require`). Los scripts pueden crear/cambiar/parentar/destruir objetos; las acciones de servidor se conservan en el contexto lógico y se replican a nodos Godot reales en los clientes.
- Los procesos Luau son independientes por callback: variables y conexiones no persisten entre callbacks; `task.spawn/defer/delay` son síncronos, `task.wait` no suspende y `Signal:Wait` no está implementado. No es paridad completa Roblox.
- El puente externo no implementa un sandbox de sistema operativo. Ejecuta solo scripts locales/confiables y aplica límites de tamaño/salida/tiempo.

## Qué sigue siendo necesario para un motor de juego completo

Este ZIP todavía no incluye:
- Simulación autoritativa del servidor (física, colisiones y reglas del juego).
- Runtime Luau persistente/embebido con scheduler, estado entre callbacks y paridad completa de API.
- Física autoritativa del mundo en servidor, predicción/reconciliación avanzada y propiedad de red.
- ATN2, canales, compresión y transporte cifrado/DTLS; el UDP añadido es una base datagrama sin fiabilidad general.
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

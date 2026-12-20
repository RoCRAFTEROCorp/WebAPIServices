# AltoriaPlay Dedicated Server — TCP reference host

Este proyecto es un proceso separado del cliente Godot. Mantiene una instancia registrada en
AltoriaPlay, renueva el heartbeat, acepta conexiones TCP y canjea tickets de matchmaking con
`X-AltoriaPlay-Server-Key`.

## Configuración

Configura las variables en el entorno del proceso. No pases la clave como argumento de consola.

- `ALTORIA_API_URL`: origen HTTP(S), por ejemplo `https://api.example.com`. HTTP solo se permite para localhost.
- `ALTORIAPLAY_GAME_SERVER_KEY`: mismo secreto aleatorio (mínimo 32 caracteres) configurado en el backend.
- `ALTORIAPLAY_GAME_ID`: ID del juego.
- `ALTORIAPLAY_GAME_VERSION`: número de versión publicada exacta (no el `game_version_id`; usa `0` para legado sin historial).
- `ALTORIAPLAY_HOST`: host/IP pública que devuelve el matchmaking al Player.
- `ALTORIAPLAY_BIND`: dirección local de escucha (por defecto `0.0.0.0`).
- `ALTORIAPLAY_PORT`: puerto TCP (por defecto `27015`).
- `ALTORIAPLAY_MAX_PLAYERS`: capacidad (por defecto `32`).
- `ALTORIAPLAY_BUILD_VERSION`: etiqueta de build opcional.
- `ALTORIAPLAY_PLACE`: opcional, comprueba la cabecera ATPF v1 y lee el documento de instancias.

En Windows PowerShell, por ejemplo:

```powershell
$env:ALTORIA_API_URL = "http://127.0.0.1:8080"
$env:ALTORIAPLAY_GAME_SERVER_KEY = "<same-64-hex-character-secret>"
$env:ALTORIAPLAY_GAME_ID = "123"
$env:ALTORIAPLAY_GAME_VERSION = "1"
$env:ALTORIAPLAY_HOST = "127.0.0.1"
$env:ALTORIAPLAY_PORT = "27015"
dotnet run --project .\DedicatedServer\AltoriaPlayDedicatedServer.csproj
```

Abre el puerto TCP anunciado por el host. El servidor se registra en el arranque, envía
heartbeats periódicos y se desregistra al cerrar con Ctrl+C.

## Protocolo C# de referencia

El Player C# incluido en esta entrega y este servidor usan TCP con prefijo de longitud de 4 bytes
little-endian seguido de un JSON UTF-8. Primer mensaje: `{"type":"join","ticket":"..."}`.
El servidor canjea el ticket con el backend y responde `{"type":"join_result","accepted":true,...}`.
Después reconoce `leave` y `ping`.

Este es un protocolo de referencia local de esta implementación C#; no equivale al sobre ATN2
documentado para el motor C++ nativo. Tampoco implementa todavía simulación autoritativa,
replicación de DataModel, movimiento validado, chat de juego, scripting Luau del lado servidor,
Jolt ni ENet. Solo resuelve registro, heartbeat, admisión de jugadores y ciclo de conexión.

La conexión del juego no tiene cifrado a nivel de aplicación en este backend. No expongas
tickets sobre redes no confiables en producción; añade TLS/DTLS o una capa de transporte cifrada
antes de un despliegue público.

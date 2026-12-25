# Godot V2: Player, DataModel, Luau y UDP

Este documento describe la integración añadida al proyecto `altoriaplay/godot_v2` y complementa `DedicatedServer/README.md`.

## Matriz de implementación

| Área | Integración |
|---|---|
| Player spawning | El botón Play solicita matchmaking, obtiene y valida ATPF, conecta al servidor y crea un `AltoriaPlayer` y un `CharacterBody3D` real dentro de `game.Workspace`. El avatar tiene cápsula de colisión, malla, cabeza y `Humanoid`; cámara y controles WASD/Espacio quedan activos. |
| DataModel | `AltoriaDataModel` es un `Node` real de Godot. `game` contiene el `Workspace` real (`Node3D`) y los servicios principales solicitados. |
| Luau | `LuauRuntime` ejecuta el CLI Luau oficial mediante un puente de contexto JSON/acciones. Incluye instancias, jerarquía, señales, tipos básicos, módulos (`require` sobre `ModuleScript`) y DataModel. |
| Ciclo de vida | Se producen `PlayerAdded`, `CharacterAdded`, `CharacterRemoving` y `PlayerRemoving` en cliente y servidor. |
| Remoting | Cliente y servidor ejecutan roles separados; `RemoteEvent` admite FireServer/FireClient/FireAllClients y señales. |
| Godot | Las acciones replicadas de DataModel se aplican como nodos Godot (`Node3D`, `MeshInstance3D`, `AltoriaRemoteEvent`, etc.) parentados en la escena activa, no solo como tablas Luau. |
| Transporte | TCP mantiene el protocolo de frames JSON; UDP usa datagramas JSON y token de sesión. El backend Go admite registros y asignaciones `tcp`, `enet` y `udp`, filtrando por las capacidades anunciadas por el cliente. |

## Flujo al pulsar Play

1. El cliente solicita matchmaking anunciando `tcp` y `udp`.
2. Descarga la versión ATPF publicada y valida el SHA-256 devuelto por el backend.
3. Conecta usando el transporte devuelto por matchmaking y canjea el ticket de un solo uso en el proceso dedicado.
4. Carga la escena ATPF bajo `game.Workspace`, crea el jugador local y su personaje físico, y coloca la cámara.
5. Inicia el receptor de red. Recibe posiciones de jugadores existentes, nuevos estados, acciones DataModel, eventos remotos y retiradas.
6. Envía movimiento secuenciado y ping. El servidor mantiene posiciones y replica los estados; al salir elimina la sesión y notifica a los demás clientes.

## Ejecución de Luau

Instala el CLI oficial `luau` de Roblox y haz que esté disponible en `PATH`, o define `ALTORIAPLAY_LUAU_EXECUTABLE` con la ruta completa. El ZIP no incluye ni redistribuye ese binario.

Los scripts ATPF se seleccionan por `context`/`role` (`client` o `server`); si no se define, se infiere la extensión `.client.luau`/`.server.luau`. El servidor también carga archivos `*.server.luau` desde `ALTORIAPLAY_SERVER_SCRIPTS_DIR`.

El adaptador proporciona un subconjunto DataModel y reejecuta cada script en un proceso Luau independiente por callback. No hay estado de VM persistente entre callbacks. El código de servidor debe usar los eventos de ciclo de vida/remotos y módulos que estén incluidos en el snapshot de ese callback. La ejecución de `task` es síncrona y `Signal:Wait` no está implementado.

## TCP y UDP

El proceso dedicado escucha un único transporte por instancia (`ALTORIAPLAY_TRANSPORT=tcp|udp`). Para ofrecer los dos, ejecuta dos procesos registrados para el mismo juego/versión; pueden compartir el número de puerto usando protocolos distintos. Matchmaking solo asigna un servidor cuyo transporte esté en la capacidad declarada por el cliente.

UDP tiene token de sesión, verificación constante del token, secuencia creciente para movimiento, reintentos del saludo y cierre de sesiones inactivas. No tiene cifrado, DTLS ni fiabilidad/orden general y no debe considerarse un transporte de producción seguro.

## Verificación realizada / pendiente

- Revisado estáticamente el flujo de matchmaking, ticket, spawn, vida del jugador, replicación, acciones de DataModel y transporte.
- `gofmt` aplicado a los cambios Go.
- No fue posible compilar el proyecto Godot/.NET ni ejecutar el CLI Luau en el entorno de trabajo: aquí no están instalados Godot 4.8 Mono, el SDK .NET 10 ni `luau`.
- Los tests Go añadidos existen, pero `go test` no pudo resolver dependencias porque el entorno no tiene conectividad DNS hacia `proxy.golang.org`; se debe ejecutar en un entorno con dependencias descargables.

No se debe interpretar esta integración como paridad completa con Roblox ni como un motor de física autoritativo. Es una base funcional de conexión, avatar, DataModel vinculado a Godot, callbacks Luau mediante CLI y transporte TCP/UDP con las limitaciones indicadas.

## Límite de seguridad del ATPF

La versión ATPF se descarga completa en el cliente para importar la escena. Aunque el DataModel visible de cliente filtra `ServerStorage` y `ServerScriptService`, eso **no protege el contenido original del archivo**: un usuario técnicamente avanzado podría extraer del ATPF scripts o datos que estén serializados allí. No guardes secretos, claves ni lógica sensible en esos servicios dentro del mismo ATPF público. Para producción, el backend debe entregar una compilación cliente saneada y mantener las fuentes privadas únicamente en almacenamiento del servidor.

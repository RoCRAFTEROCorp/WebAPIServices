# AltoriaPlay Dedicated Server (TCP / UDP)

Servidor de juego .NET separado del cliente Godot 4.8 Mono. Se registra en el backend, renueva el heartbeat, canjea tickets de matchmaking de un solo uso, administra sesiones de jugador y recibe movimiento/eventos remotos. El transporte se elige por proceso mediante `ALTORIAPLAY_TRANSPORT`.

## Configuración

Variables de entorno:

- `ALTORIA_API_URL`: origen HTTPS del backend (HTTP solo para `localhost`).
- `ALTORIAPLAY_GAME_SERVER_KEY`: secreto compartido con el backend, mínimo 32 caracteres. No lo incluyas en el cliente ni en ATPF.
- `ALTORIAPLAY_GAME_ID`: ID del juego.
- `ALTORIAPLAY_GAME_VERSION`: número de la última versión publicada, no su ID interno; `0` para legado sin historial.
- `ALTORIAPLAY_HOST`: IP/nombre público anunciado al Player.
- `ALTORIAPLAY_BIND`: dirección local de escucha, por defecto `0.0.0.0`.
- `ALTORIAPLAY_PORT`: puerto del transporte elegido, por defecto `27015`.
- `ALTORIAPLAY_TRANSPORT`: `tcp` (predeterminado) o `udp`.
- `ALTORIAPLAY_MAX_PLAYERS`: capacidad de sesiones, 1–256.
- `ALTORIAPLAY_BUILD_VERSION`: etiqueta de build opcional.
- `ALTORIAPLAY_PLACE`: archivo ATPF publicado/local; carga spawn, instancias iniciales y scripts `server`.
- `ALTORIAPLAY_SERVER_SCRIPTS_DIR`: directorio opcional de archivos `*.server.luau`.
- `ALTORIAPLAY_LUAU_EXECUTABLE`: ruta absoluta del ejecutable oficial `luau`; si no se define se busca `luau`/`luau.exe` en `PATH`.

Ejemplo PowerShell (TCP):

```powershell
$env:ALTORIA_API_URL = "http://127.0.0.1:8080"
$env:ALTORIAPLAY_GAME_SERVER_KEY = "<same-64-hex-character-secret>"
$env:ALTORIAPLAY_GAME_ID = "123"
$env:ALTORIAPLAY_GAME_VERSION = "1"
$env:ALTORIAPLAY_HOST = "127.0.0.1"
$env:ALTORIAPLAY_PORT = "27015"
$env:ALTORIAPLAY_TRANSPORT = "tcp"
dotnet run --project .\DedicatedServer\AltoriaPlayDedicatedServer.csproj
```

Para UDP, usa otra instancia/proceso con `ALTORIAPLAY_TRANSPORT="udp"`. Puede compartir el mismo número de puerto que TCP porque TCP y UDP son protocolos diferentes; abre en el firewall el protocolo IP correspondiente. Cada proceso se registra por separado en matchmaking. Para ofrecer ambos transportes simultáneamente, ejecuta una instancia TCP y otra UDP para el mismo juego/versión.

## Flujo de conexión y protocolos

**TCP:** el cliente envía un JSON UTF-8 precedido por cuatro bytes little-endian con su longitud. El primer mensaje es `{"type":"join","ticket":"..."}`. Después el servidor admite `move`, `ping`, `leave` y `remote_fire`.

**UDP:** cada datagrama contiene un JSON UTF-8 sin prefijo. El `join` lleva el ticket de un solo uso. La respuesta aceptada devuelve un `session_token`; los datagramas posteriores deben incluirlo. El cliente reintenta el saludo cuando se pierde la respuesta. El servidor descarta tokens incorrectos y números de secuencia de movimiento repetidos, y cierra sesiones UDP inactivas.

El transporte UDP es deliberadamente sencillo: no implementa fiabilidad/orden general, fragmentación de mensajes grandes, DTLS ni cifrado. Los datagramas de aplicación se limitan a 60 KiB (el límite IP real suele ser menor para evitar fragmentación). Usa TCP para tráfico que requiera entrega fiable y no expongas UDP/TCP sin una capa cifrada y controles antiabuso adecuados en producción.

## DataModel y Luau

El cliente Godot mantiene un `AltoriaDataModel` real en el árbol de escena: el nodo `game` contiene `Workspace` (un `Node3D` real) y servicios como `Players`, `ReplicatedStorage`, `ServerStorage`, `ServerScriptService`, `StarterPlayer`, `StarterGui`, `Lighting`, `RunService`, `Teams`, `SoundService`, `TweenService`, `HttpService` y `CollectionService`. Los objetos `Part`/`Model` creados mediante las acciones soportadas se convierten en nodos Godot y se insertan en el padre solicitado.

Al entrar por Play, el cliente descarga y valida el ATPF, negocia TCP/UDP con matchmaking, canjea el ticket en el servidor y crea un `AltoriaPlayer` más un `CharacterBody3D` (cápsula física, malla/cabeza y nodo `Humanoid`) dentro del `Workspace` activo. La cámara sigue al personaje y WASD/Espacio lo mueve. El servidor conserva la posición de cada sesión, limita la velocidad declarada y replica estados a otros clientes. Al salir, se disparan los eventos de retirada y se elimina el personaje.

El host Luau es una integración mediante el **CLI oficial externo `luau`**, no un VM embebido. Cada callback ejecuta los scripts en un proceso Luau nuevo con un snapshot de contexto. El subconjunto del host incluye:

- `game:GetService`, `workspace`, servicios DataModel, objetos/jerarquía, `Instance.new`, `Parent`, búsqueda de hijos y atributos.
- `Vector3`, `Color3`, `CFrame` básico, `Humanoid` y `RemoteEvent`.
- `Players:GetPlayers`, `GetPlayerByUserId`, `GetPlayerFromCharacter`, `LocalPlayer`, `PlayerAdded`, `PlayerRemoving`, `CharacterAdded` y `CharacterRemoving`.
- `RemoteEvent.OnServerEvent`, `OnClientEvent`, `FireServer`, `FireClient` y `FireAllClients`.
- `ModuleScript.Source` y `require(ModuleScript)` dentro de la ejecución actual.
- Acciones de creación, cambio de propiedades, parentado, atributos y destrucción sincronizadas con nodos Godot en los clientes conectados. Los objetos creados por scripts servidor se conservan en el contexto lógico del servidor y se reproducen al cliente nuevo.

Ejemplo de Script de servidor (`context: "server"` o `Script.server.luau`):

```lua
local Players = game:GetService("Players")
local ReplicatedStorage = game:GetService("ReplicatedStorage")

local signal = ReplicatedStorage:FindFirstChild("Saludo")
if not signal then
    signal = Instance.new("RemoteEvent")
    signal.Name = "Saludo"
    signal.Parent = ReplicatedStorage
end

Players.PlayerAdded:Connect(function(player)
    print("Entró", player.Name, player.UserId)
    signal:FireClient(player, { message = "¡Bienvenido!" })
end)

signal.OnServerEvent:Connect(function(player, data)
    print("Mensaje de", player.Name, data.message)
end)
```

Ejemplo de Script de cliente (`context: "client"` o `Script.client.luau`):

```lua
local Players = game:GetService("Players")
local ReplicatedStorage = game:GetService("ReplicatedStorage")
local signal = ReplicatedStorage:WaitForChild("Saludo")

signal.OnClientEvent:Connect(function(data)
    print("Servidor:", data.message)
end)

print("Jugador local:", Players.LocalPlayer.DisplayName)
```

## Límites deliberados de esta integración

- El host Luau arranca un proceso independiente por callback. Las variables locales, conexiones y caché de módulos viven solo durante esa ejecución; no es un scheduler persistente ni un VM de Roblox. `task.spawn/defer/delay` se ejecutan sincrónicamente en este adaptador, `task.wait` no suspende y `Signal:Wait` no está implementado.
- La API DataModel es un subconjunto compatible, no la implementación completa de Roblox. `CFrame` solo soporta operaciones básicas; `HttpService.JSONDecode`, animaciones, física Humanoid completa, CollectionService funcional, permisos granulares y todos los tipos/propiedades Roblox no están implementados.
- El servidor dedicado es un proceso .NET headless y mantiene un DataModel lógico para los scripts y la replicación de acciones. **No ejecuta una escena Godot headless ni simula física autoritativa/colisiones del mundo.** La física del personaje corre en el cliente; el servidor valida límites de velocidad/posición, pero no sustituye un motor autoritativo.
- UDP no ofrece fiabilidad general, orden garantizado ni cifrado. No se debe tratar el token de sesión como sustituto de DTLS/TLS.
- El CLI Luau no se distribuye con este repositorio. Sin `luau` instalado, la conexión y el spawn siguen funcionando, pero los scripts muestran una advertencia y no se ejecutan.
- El protocolo C# es específico de esta integración y no equivale al sobre ATN2 del motor nativo C++.

## Compilación

Cliente: Godot 4.8 Mono y .NET 10 (`AltoriaPlayCSharp.csproj`). Servidor: .NET 10.

```bash
dotnet build AltoriaPlayCSharp.csproj
dotnet build DedicatedServer/AltoriaPlayDedicatedServer.csproj
```

### Nota de seguridad de contenido ATPF

El cliente descarga el ATPF publicado para reconstruir la escena. La separación de `ServerStorage` y `ServerScriptService` aplicada por el DataModel y el snapshot Luau evita que esos servicios aparezcan en la API de cliente, pero no oculta bytes ya presentes en el archivo descargado. No almacenes secretos ni scripts sensibles dentro del ATPF público. Una puesta en producción debe generar y servir una compilación cliente saneada, manteniendo el ATPF completo y las fuentes privadas solo en el servidor.

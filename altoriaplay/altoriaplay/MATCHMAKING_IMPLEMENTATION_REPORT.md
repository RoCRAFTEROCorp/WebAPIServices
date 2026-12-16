# AltoriaPlay: publicación → matchmaking → Player → servidor dedicado

## Resultado de esta entrega

Se implementó el flujo de admisión con un plano de control Go y cambios coordinados en
el servidor dedicado y Player. El objetivo es que el usuario seleccione un juego
publicado y pulse **Play**, sin introducir IP, puerto ni un token de servidor.

## Flujo completo

1. **Publicación.** `POST /altoriaplay-service/games/{id}/publish` valida el ATPF, crea
   un registro inmutable en `game_versions`, calcula SHA-256 y devuelve `version`.
2. **Registro del dedicado.** `altoria-game-server` carga el ATPF y se registra con
   `POST /altoriaplay-service/internal/game-servers/register`, incluyendo game ID,
   número de versión, host/puerto anunciados, transporte TCP/ENet y capacidad. El API
   solo acepta la última versión publicada para ese juego.
3. **Heartbeat.** El dedicado renueva cada 10 segundos el lease del servidor e informa
   del número de jugadores. El API considera elegible una instancia con heartbeat de
   menos de 35 segundos y capacidad libre.
4. **Matchmaking.** Player llama a `POST /altoriaplay-service/games/{id}/join` con el
   bearer del usuario y los transportes compilados en el ejecutable. El API comprueba
   login, publicación y visibilidad, filtra los servidores por transporte, elige una
   instancia de la versión más reciente y reserva una plaza.
5. **Descarga fijada.** La respuesta incluye el ID de la versión, SHA-256, endpoint,
   transporte y ticket. Player descarga exactamente esa versión mediante
   `GET /altoriaplay-service/games/{id}/versions/{version_id}/download`, verifica el
   digest y valida el ATPF antes de abrir la sesión.
6. **Conexión y autenticación.** Player se conecta usando automáticamente el host,
   puerto y transporte devueltos; al recibir `hello`, envía `authenticate` con el
   ticket opaco.
7. **Canje.** El servidor dedicado llama a
   `POST /altoriaplay-service/internal/game-servers/{server_id}/tickets/redeem` con su
   clave de servicio. El API devuelve la identidad de cuenta/juego y consume el ticket
   de forma atómica; el servidor crea la sesión y envía `welcome`. Player inicia la
   presencia de juego después de recibir `welcome`.

## Endpoints añadidos

### Usuario autenticado

- `POST /altoriaplay-service/games/{id}/join` (el JSON puede especificar
  `{"transports":["tcp","enet"]}`; Player solo anuncia transportes compilados)

### Servidor dedicado (solo control-plane)

- `POST /altoriaplay-service/internal/game-servers/register`
- `PUT /altoriaplay-service/internal/game-servers/{server_id}/heartbeat`
- `POST /altoriaplay-service/internal/game-servers/{server_id}/tickets/redeem`
- `DELETE /altoriaplay-service/internal/game-servers/{server_id}`

Las rutas internas exigen `X-AltoriaPlay-Server-Key`, configurada en el proceso Go y en
el proceso dedicado mediante `ALTORIAPLAY_GAME_SERVER_KEY`. Se requiere una clave de
al menos 32 caracteres; se recomienda generar 32 bytes aleatorios (`openssl rand -hex
32`) y compartir el valor únicamente mediante un gestor de secretos.

## Contrato de matchmaking

`POST /games/{id}/join` devuelve un objeto `{ "ok": true, "data": ... }` con:

- `game_id`, `game_name`
- `server.server_id`, `server.host`, `server.port`, `server.transport`
- `ticket`, `expires_at`
- `game_version_id`, `game_version`
- `sha256`, `bytes`

El ticket tiene 256 bits de entropía, TTL de 5 minutos, se almacena solo como SHA-256,
y está ligado a un único juego y servidor. El canje es de un solo uso mediante una
actualización condicional dentro de una transacción. Las reservas caducadas liberan
capacidad; la baja de un servidor invalida sus tickets pendientes.

Los servidores solo se anuncian si el juego está publicado y el número de versión
coincide con la última publicación. Para un juego antiguo sin historial de versiones
se usa la versión `0`; en publicaciones nuevas, se debe usar el campo `version` que
retorna el endpoint de publicación.

## Ejemplo operativo

```bash
# Publicar con el token del creador (en Studio/CLI, no en el dedicado).
export ALTORIA_TOKEN="<creator-account-token>"
./altoria-studio-cli --publish https://api.example.com 123 ./MyPlace.atpf
# Leer el campo "version" de la respuesta JSON y actualizar GAME_VERSION.
GAME_VERSION=4

# En el proceso API y en cada dedicado: mismo valor secreto, configurado fuera del
# repositorio y no pasado como argumento de línea de comandos.
export ALTORIAPLAY_GAME_SERVER_KEY="<same-64-hex-character-secret>"

# En el servidor dedicado:
export ALTORIA_API_URL="https://api.example.com"
./altoria-game-server --place ./MyPlace.atpf --bind 0.0.0.0 --port 27015 \
  --api-url https://api.example.com --game-id 123 --game-version "$GAME_VERSION" \
  --advertise game.example.net --max-players 32
```

Abrir el puerto anunciado en el firewall: TCP cuando el binario usa TCP o UDP cuando
usa ENet. El servidor detecta el backend compilado y lo publica; Player selecciona el
mismo transporte automáticamente.

## Seguridad y límites conocidos

- El bearer token de AltoriaPlay del usuario **no** se envía al servidor de juego.
- La clave de servicio solo vive en API/dedicado; no se incluye en Player ni Studio.
- Se validan longitud/forma del ticket, server ID, expiración, juego, servidor, estado
  del lease, capacidad y replay.
- El plano de control usa HTTPS y valida el certificado TLS. HTTP solo se permite para
  localhost en desarrollo.
- La conexión de juego TCP/ENet todavía no cifra el ticket a nivel de aplicación. El
  ticket es corto y de un solo uso, pero sigue siendo un bearer credential mientras
  viaja por la red. Antes de un despliegue público debe añadirse TLS/DTLS o transporte
  autenticado equivalente, además de rate limiting y controles perimetrales.
- El matchmaking escoge servidores dedicados que ya están ejecutándose y registrados;
  no aprovisiona máquinas ni inicia instancias automáticamente. Si no hay servidor
  con la versión publicada y capacidad libre, la API responde HTTP 503 para reintentar.
- Tras publicar una nueva versión, los dedicados de la versión anterior dejan de ser
  seleccionables. Hay que desplegar/reiniciar el dedicado con el nuevo ATPF y
  `--game-version` correspondiente.

## Pruebas y estado de validación

- CMake recompiló `altoria_studio_core`, `altoria-studio`, `altoria-studio-cli` y
  `altoria-game-server` correctamente en Linux headless.
- CTest: 4/4 aprobadas (`format-roundtrip`, `engine-smoke`, `roadmap-features`,
  `network-protocol`).
- Se añadieron pruebas Go para vínculo al servidor, consumo único/replay, servidores
  offline/sin capacidad, expiración de reservas, pin de versión y descarga pública de
  la versión fijada, autenticación de la clave interna, rechazo de builds obsoletos y
  filtrado por los transportes que anuncia Player.
- No se pudieron ejecutar esas pruebas Go en este entorno porque faltan las entradas
  `go.sum` y los módulos `mysql`, `pgx`, `modernc/sqlite` y `x/crypto` no están en la
  caché local; el entorno no permitió descargarlos. `gofmt` sí se ejecutó sobre los
  archivos Go modificados.
- Qt 6 no está instalado en este entorno, así que el binario Player y la UI Qt no se
  pudieron compilar aquí. ENet, Jolt, Vulkan y Luau tampoco estaban disponibles para
  validación de sus respectivos backends. La ruta TCP/headless sí compila.
- No se ejecutó una prueba de integración contra una instancia real de AltoriaPlay ni
  una conexión real de cliente/servidor: hacen falta desplegar el API, configurar la
  misma clave de servicio y abrir el puerto correspondiente.

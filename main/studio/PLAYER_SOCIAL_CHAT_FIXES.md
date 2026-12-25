# AltoriaPlay Player: correcciones de identidad, chat y solicitudes de amistad

## Cambios realizados (solo cliente C++)

- `PlatformClient::sendFriendRequest` ahora envía `Content-Type: application/json` explícito, conservando el cuerpo `{ "to_user_id": <id> }`.
- El Player muestra el mensaje JSON de error del servicio (`error`, `message` o `detail`) en vez de ocultarlo detrás del texto genérico de Qt. Esto permite distinguir el motivo real de un HTTP 409.
- La lista de solicitudes entrantes utiliza `from_username`, campo que devuelve el endpoint, en vez de mostrar siempre un identificador numérico.
- Los nombres de los amigos se guardan en una caché local de sesión.
- El historial de chat resuelve los nombres de remitentes mediante el endpoint de perfil público cuando el mensaje solo contiene `sender_id`; guarda el resultado en caché. Si el perfil no está disponible, mantiene un fallback `User #ID`.
- El nombre del usuario autenticado se guarda en la misma caché a partir de `/auth/me`.

## Contrato verificado en el código incluido

El handler de amistades devuelve HTTP 409 cuando:
- ya existe una amistad entre las cuentas; o
- ya existe una solicitud pendiente en cualquiera de las dos direcciones.

Por ello, un 409 no demuestra por sí solo un fallo de JSON ni un defecto del servidor. Ahora el Player muestra el texto explicativo del servidor para que el usuario pueda saber cuál de esos conflictos ocurrió.

El handler de mensajes de chat devuelve `id`, `sender_id`, `body` y `created_at`; no devuelve `username`. Por tanto, el Player no debe esperar que `username` venga en cada mensaje. La corrección obtiene el nombre mediante el endpoint de perfil.

El método `PlatformClient::createGroupChat` ya construía correctamente `{ "name": ..., "members": [...] }` a partir del array de IDs; se ha conservado ese contrato y no se ha cambiado innecesariamente.

## Límites de validación

No se modificó ningún archivo del backend. Se revisó estáticamente el contrato de los handlers incluido en el ZIP y se aplicaron cambios al Player. No se ha ejecutado una compilación MSVC/Qt en Windows ni una prueba contra el servidor en ejecución. La resolución de nombres depende de que el endpoint de perfil permita consultar el perfil del remitente.

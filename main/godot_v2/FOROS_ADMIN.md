# Administración de foros en Godot 4.8

## Implementado en el cliente

- El cliente consulta `GET /altoriaplay-service/auth/me` al entrar en Foros y actualiza el perfil de sesión.
- La visibilidad de los controles administrativos se confirma con `GET /altoriaplay-service/admin/admins` (endpoint protegido por el backend). No se confía únicamente en un `role` editable/cacheado en el cliente.
- Crear foro: `POST /altoriaplay-service/forums`, JSON `{ "name": "...", "description": "..." }`.
  - `name`: obligatorio, máximo 80 bytes UTF-8.
  - `description`: máximo 2000 bytes UTF-8.
- Configurar foro: `PATCH /altoriaplay-service/forums/{id}/settings`, JSON:
  `{ "settings_json": { "locked": false, "allow_replies": true } }`.
- Los botones administrativos solo se muestran tras verificar los permisos. El backend vuelve a comprobar `requireAdmin`, por lo que ocultar los controles no es la única barrera de seguridad.

## Categorías: limitación del backend actual

La versión del backend consultada no define categorías de foro como recurso independiente. En `cmd/server/main.go` solo se registran estas rutas para foros:

- `GET /altoriaplay-service/forums`
- `POST /altoriaplay-service/forums`
- `GET /altoriaplay-service/forums/{id}/posts`
- `POST /altoriaplay-service/forums/{id}/posts`
- `POST /altoriaplay-service/posts/{id}/replies`
- `PATCH /altoriaplay-service/forums/{id}/settings`

El handler `CreateForum` inserta una fila en `forums` con `name`, `description` y `settings_json`; no acepta `category_id`, y `UpdateForumSettings` solo admite las claves booleanas `locked` y `allow_replies`. No hay endpoint ni almacenamiento de categorías, así que el cliente no puede crear categorías persistentes sin una ampliación coordinada del backend Go. La interfaz informa de esta limitación en la sección de administración en vez de enviar una ruta inventada que fallaría.

## Archivos modificados

- `Main.API.cs`: hidrata `User` desde la respuesta directa de `/auth/me`; el handler Go devuelve el objeto de usuario bajo `data`, no necesariamente bajo `data.user`.
- `Main.Pages.cs`: comprueba permisos administrativos, crea foros y muestra el diálogo de ajustes `locked` / `allow_replies`.

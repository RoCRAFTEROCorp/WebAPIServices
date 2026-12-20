# Perfiles públicos, inventarios y ajustes en Godot 4.8 C#

Esta implementación modifica únicamente el cliente Godot C#; no modifica ningún archivo `.go`.

## Rutas existentes utilizadas

- `GET /altoriaplay-service/presence`: el cliente filtra localmente los IDs y nombres devueltos para buscar por username. El backend actual no expone una ruta independiente `GET /users/search`.
- `GET /altoriaplay-service/users/{id}/profile`: ficha pública extendida (username, display_name, bio, avatar_url, profile_banner_url, website, created_at, presence cuando sea visible, friends/friends_count y groups cuando las reglas de privacidad lo permiten).
- `GET /altoriaplay-service/users/{id}/inventory?category=...`: inventario de otro usuario; el backend aplica `inventory_visibility` y puede responder 404 cuando no es visible.
- `PATCH /altoriaplay-service/users/me/profile` (alias Go de `UpdateMe`): edición de display_name, bio, avatar_url, profile_banner_url y website.
- `GET/PATCH /altoriaplay-service/users/me/settings`: lectura y guardado de preferencias de privacidad, presencia, invitaciones, tema e idioma.

## Límites del backend actual

No se ha añadido una ruta de búsqueda. Para búsqueda por username el cliente reutiliza el listado de `GET /presence` y hace el filtrado local; para búsquedas robustas y respeto de `profile_search_visibility` del lado servidor haría falta una ruta de búsqueda en Go, que queda fuera de este cambio por petición expresa. La búsqueda por ID no depende del listado.

La ficha y el inventario delegan sus permisos al backend. El cliente no intenta eludir la privacidad: muestra el error recibido cuando el servidor deniega el acceso. El email no se presenta en perfiles públicos, ya que el backend lo excluye de `publicUser`; solo se muestra en el perfil propio a partir de `/auth/me`.

## Ajustes

Los ajustes continúan enviándose como un objeto JSON parcial a `PATCH /users/me/settings`. La UI usa selectores y toggles, y ahora muestra el resultado legible del servidor y los principales valores que este devuelve en vez de imprimir el JSON.

## Copias del proyecto Godot

El repositorio contiene dos carpetas de proyecto Godot sincronizadas (`godot_v2/` y `godot_v2/godot_v2/`). Se mantienen iguales los archivos C# de cliente. El `.csproj` del nivel superior excluye los `.cs` de la carpeta anidada para no compilar dos veces las clases parciales cuando se abre el proyecto superior; el `.csproj` anidado compila su propia copia.

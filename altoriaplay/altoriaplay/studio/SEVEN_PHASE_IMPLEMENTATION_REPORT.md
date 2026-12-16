# AltoriaPlay Studio — implementación de las siete fases

Este informe describe el estado real de esta entrega. “Implementado” significa que existe código en el repositorio; no implica que todos los backends opcionales hayan sido compilados o validados en este entorno.

## Resumen

| Fase | Entrega incluida | Estado y límites |
|---|---|---|
| 1. AltoriaPlay Player | Nuevo ejecutable Qt `altoria-player`, autenticación, biblioteca, descarga/validación ATPF, lanzamiento de sesiones, controles, vista 3D básica, presencia y almacenamiento seguro de credenciales separado de Studio. | Base funcional implementada en código. No se pudo compilar aquí por falta de Qt 6. |
| 2. Runtime cliente/servidor | Contextos Luau separados; servidor ejecuta `Script`, Player ejecuta `LocalScript`; eventos `RunService.Stepped`, `Heartbeat` y `RenderStepped`. | Integración condicionada a compilar/obtener Luau. No es todavía un runtime Roblox completo: faltan el puente de API completo, replicación de instancias/eventos y permisos por servicio. |
| 3. Red y ENet | Sobre ATN2 versionado (16 bytes), cinco canales lógicos, secuencias, validación de tamaño, comprobación anti-replay, framing TCP endurecido y backend ENet con canales reales y fiabilidad por tipo. | TCP forma parte de la compilación probada. ENet es opcional y no estaba instalado; requiere prueba entre procesos y plataformas. El protocolo todavía no tiene negociación/cambio de versión ni cifrado propio. |
| 4. Jolt y movimiento | Acumulación de tiempo fijo y limitada, validaciones de cuerpos, damping, escala de gravedad y cápsulas en Jolt; controlador de personaje con aceleración, sprint, salto, buffer/coyote time y resolución conservadora contra AABB. | Backend Jolt no pudo compilarse aquí. La colisión del personaje contra el mundo usa una aproximación AABB conservadora; no sustituye un controlador cinemático completo ni resuelve todos los casos de rampas/escaleras. |
| 5. Vulkan | Dispositivo y cola gráficos reales, command pool/buffer, fence, imagen RGBA8, render pass, framebuffer y limpieza/redimensionamiento del render target off-screen. | Es un backend off-screen, no un renderizador de viewport terminado. Faltan surface/swapchain, presentación Qt, pipelines de malla, shaders/materiales, profundidad, sombras y lectura de píxeles. Studio todavía presenta su viewport por Qt/OpenGL. Vulkan SDK no estaba instalado para validar la compilación. |
| 6. Studio | Mejoras de navegación de cámara/viewport, foco y controles de edición, parser JSON/ATPF estricto (números, claves duplicadas, Unicode/surrogates, profundidad y finitud), y serialización numérica precisa. | La edición y parser tienen pruebas headless. No es una reescritura total de todos los subsistemas ni una garantía de paridad con Roblox Studio. |
| 7. Social y plataforma | Cliente REST Qt para perfil, amigos/solicitudes, chats directos y grupales, mensajes, presencia, juegos, versiones, assets y publicación; Player incluye vistas de Friends/Chat y chat dentro del juego por canal fiable. | Se reutilizan las rutas y campos documentados en el servicio Go. El README no define un endpoint de join-ticket: Player solicita un token de acceso del servidor por separado; no reutiliza el bearer de la cuenta. |

## Decisiones de seguridad y compatibilidad

- Las credenciales de Player se guardan mediante el almacén seguro del sistema operativo cuando está disponible y no comparten el token local de Studio.
- El token de cuenta de AltoriaPlay se usa contra la API REST; no se envía al servidor dedicado como credencial de juego.
- El servidor recibe intenciones de movimiento y calcula la simulación autoritativa. No acepta una transformación de personaje como estado definitivo.
- Los mensajes de chat del juego tienen un límite de tamaño y se transportan por el canal Chat.
- El decodificador TCP puede aceptar frames legacy para compatibilidad; los nuevos mensajes usan el sobre ATN2.

## Compilación

### Configuración completa (requiere dependencias instaladas y acceso a FetchContent para Luau)

```bash
cmake -S altoriaplay/studio -B build -G Ninja \
  -DALTORIA_BUILD_GUI=ON \
  -DALTORIA_BUILD_PLAYER=ON \
  -DALTORIA_ENABLE_LUAU=ON \
  -DALTORIA_USE_VULKAN=ON \
  -DALTORIA_USE_OPENGL=ON \
  -DALTORIA_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Dependencias opcionales/GUI: Qt 6 (Widgets, Network, OpenGL y OpenGLWidgets), Vulkan SDK/loader, ENet (paquete CMake o pkg-config), Jolt Physics y acceso de CMake FetchContent al repositorio/tag de Luau configurado en `CMakeLists.txt`.

### Compilación mínima headless

```bash
cmake -S altoriaplay/studio -B build-headless -G Ninja \
  -DALTORIA_BUILD_GUI=OFF \
  -DALTORIA_BUILD_PLAYER=OFF \
  -DALTORIA_ENABLE_LUAU=OFF \
  -DALTORIA_USE_VULKAN=OFF \
  -DALTORIA_USE_OPENGL=OFF \
  -DALTORIA_BUILD_TESTS=ON
cmake --build build-headless
ctest --test-dir build-headless --output-on-failure
```

Con `ALTORIA_ENABLE_LUAU=OFF`, el servidor y Player no ejecutan scripts Luau. Los backends no encontrados quedan deshabilitados y se utiliza la implementación disponible.

## Verificación realizada en esta entrega

- Configuración y compilación CMake/Ninja headless en Linux: correcta.
- CTest: **4/4 pruebas aprobadas** (`format-roundtrip`, `engine-smoke`, `roadmap-features`, `network-protocol`).
- No se pudo compilar/ejecutar Qt Player/Studio porque faltan los paquetes de desarrollo Qt 6.
- No se pudo compilar/ejecutar el backend ENet porque ENet no está instalado.
- No se pudo compilar/ejecutar Jolt porque Jolt no está instalado.
- No se pudo compilar/ejecutar Vulkan porque faltan el SDK/headers/loader de Vulkan.
- La validación de Luau se desactivó en el build reproducible headless para evitar depender de una descarga externa no disponible en el entorno.
- `go test ./...` no pudo ejecutarse por dependencias Go sin entradas en `go.sum` (`mysql`, `pgx`, `sqlite` y `x/crypto`). No se modificó el servicio Go en esta entrega.

## Trabajo pendiente antes de producción

1. Compilar Player/Studio en Windows, Linux y macOS con Qt 6 y comprobar el flujo REST con una instancia AltoriaPlay real.
2. Definir en el servicio Go un flujo firmado de matchmaking/join-ticket, expiración y autorización de servidor; no inferirlo desde una API inexistente.
3. Completar la replicación de DataModel, propiedad de red, predicción/reconciliación avanzada, compresión y pruebas de pérdida/latencia.
4. Probar ENet con redes reales y añadir autenticación de transporte, cifrado mediante TLS/DTLS o un mecanismo equivalente y límites por IP/usuario.
5. Reemplazar la colisión aproximada de personaje con un controlador Jolt robusto, con rampas, escalones, pendientes, suelo y estados de caída.
6. Integrar Vulkan con una ventana/surface Qt, swapchain y pipeline de mallas para que el viewport de Studio realmente lo utilice.
7. Ampliar el puente Luau y los servicios del motor, con sandbox, cuotas, manejo de errores y pruebas de compatibilidad de place.

Esta entrega implementa bases concretas de las siete fases, pero no debe considerarse aún una reescritura completa ni una versión de producción.


## Addendum: flujo de publicación y acceso directo

La entrega posterior `../MATCHMAKING_IMPLEMENTATION_REPORT.md` amplía la fase 7 y
completa el flujo de admisión con endpoints Go de registro, heartbeat, matchmaking y
canje de tickets de acceso; Player solicita un servidor, descarga la versión inmutable
y se conecta automáticamente. Este addendum sustituye la nota anterior de que el
endpoint de ticket aún no estaba definido. El transporte anuncia y filtra capacidades
TCP/ENet, y el ticket es de un solo uso, ligado a servidor/juego y con expiración de
cinco minutos. El reporte posterior especifica las limitaciones de seguridad y las
pruebas no ejecutables en este entorno.

# Informe: detección de Vulkan y ENet

## Cambios realizados

- Mejorada la detección Vulkan: primero `find_package(Vulkan)`, después búsqueda
  explícita de `vulkan/vulkan.h` y la biblioteca del loader dentro de
  `VULKAN_SDK`, `VK_SDK_PATH` y `VULKAN_SDK` de CMake.
- Añadidas las opciones `ALTORIA_REQUIRE_VULKAN` y `ALTORIA_REQUIRE_ENET` para
  convertir dependencias ausentes en errores explícitos en builds estrictos.
- Mejorada la detección ENet: targets CMake (incluido vcpkg), pkg-config,
  búsqueda manual de headers/biblioteca y FetchContent upstream fijado a v1.3.18.
- Añadidos mensajes CMake que indican si el renderer Vulkan está habilitado o
  desactivado y si el binario quedará usando TCP solamente.
- `BUILD-WINDOWS.bat` y el preset Windows ahora exigen Qt 6, Vulkan y ENet; el
  script habilita la descarga de ENet cuando no hay instalación local.
- Añadidos `DEPENDENCIES_SETUP.md` y guía Windows actualizada.

## Verificación realizada

- Configuración CMake Linux con Vulkan/ENet opcionales: correcta.
- Compilación Release headless de los objetivos CLI, Studio fallback y servidor:
  correcta.
- CTest: 4/4 pruebas pasadas.
- La configuración estricta de Vulkan falla con un mensaje intencional y útil
  porque en este entorno no hay headers ni loader Vulkan.
- La descarga automática de ENet se intentó, pero el entorno de verificación no
  puede resolver `github.com`; no se pudo descargar ni compilar ENet aquí.

## Limitaciones

No se ha podido probar la compilación real de `vulkan_backend.cpp` ni
`enet_backend.hpp` en esta máquina porque no están instalados el SDK/loader de
Vulkan ni ENet, y el entorno de verificación no puede descargar ENet. Por tanto,
esta revisión confirma el camino de build sin dependencias y la detección
configurable, pero no afirma que el backend Vulkan/ENet esté compilado en los
binarios de esta sesión. Para ello, instala el SDK Vulkan y permite que CMake
encuentre o descargue ENet, después realiza una compilación limpia.

## Corrección adicional: Jolt en BUILD-WINDOWS.bat

- Causa: el script anterior no pasaba `CMAKE_TOOLCHAIN_FILE` a CMake, así que
  `find_package(Jolt CONFIG QUIET)` no podía ver el paquete instalado en vcpkg.
- Ahora detecta `VCPKG_ROOT` (o ubicaciones habituales), valida el toolchain e
  instala/valida `joltphysics:x64-windows` antes de configurar.
- El script configura un directorio de compilación nuevo para evitar un
  `CMakeCache.txt` creado sin el toolchain.
- CMake incorpora `ALTORIA_REQUIRE_JOLT`; el script lo activa para que la
  compilación falle con un mensaje explícito si no aparece `Jolt::Jolt`.
- Verificación de este parche: revisión estática del flujo de CMake y del BAT.
  No se ejecutó el BAT de Windows ni se compiló Jolt en este entorno Linux.

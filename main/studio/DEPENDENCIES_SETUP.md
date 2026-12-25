# Dependencias de Vulkan y ENet para AltoriaPlay Studio / Player / Dedicated Server

Este proyecto puede compilar sin Vulkan y sin ENet si se dejan las opciones opcionales activadas en su modo no estricto, pero el resultado usará un renderer alternativo y transporte TCP. Para una compilación que garantice ambos backends se deben instalar Vulkan y habilitar ENet.

## Windows (Visual Studio 2022 x64)

### 1. Vulkan SDK

1. Instala el **LunarG Vulkan SDK** desde <https://vulkan.lunarg.com/sdk/home>.
2. Mantén seleccionados los componentes de desarrollo (headers, loader y herramientas).
3. Cierra y vuelve a abrir PowerShell, CMD o Visual Studio después de instalarlo.
4. Comprueba la variable:

   ```bat
   echo %VULKAN_SDK%
   ```

   Debe apuntar a la carpeta de versión, por ejemplo `C:\VulkanSDK\<version>` (no a `C:\VulkanSDK` sin la versión).

El instalador oficial configura `VULKAN_SDK` y añade la carpeta `Bin` al `PATH`. Si el terminal estaba abierto durante la instalación, puede no haber recibido las nuevas variables.

Si CMake sigue sin encontrar Vulkan, configura explícitamente las rutas (ajusta la versión instalada):

```powershell
cmake -S . -B build `
  -DVulkan_INCLUDE_DIR="$env:VULKAN_SDK/Include" `
  -DVulkan_LIBRARY="$env:VULKAN_SDK/Lib/vulkan-1.lib" `
  -DALTORIA_REQUIRE_VULKAN=ON
```

### 2. ENet

Hay dos alternativas:

**Automática (recomendada para este proyecto):** CMake descarga y compila ENet upstream v1.3.18 cuando no encuentra una instalación local. Necesita conexión a Internet en la primera configuración:

```powershell
cmake -S . -B build `
  -DALTORIA_FETCH_ENET=ON `
  -DALTORIA_REQUIRE_ENET=ON
```

**Con vcpkg:**

```powershell
vcpkg install enet:x64-windows
cmake -S . -B build `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  -DALTORIA_FETCH_ENET=OFF `
  -DALTORIA_REQUIRE_ENET=ON
```

### 3. Jolt Physics en Windows (vcpkg)

`BUILD-WINDOWS.bat` necesita conocer el toolchain de vcpkg. Instalar el paquete no es suficiente si CMake se configura sin `CMAKE_TOOLCHAIN_FILE`.

En PowerShell, una vez que vcpkg esté clonado y preparado:

```powershell
$env:VCPKG_ROOT = 'C:\vcpkg'
& "$env:VCPKG_ROOT\vcpkg.exe" install joltphysics:x64-windows
```

Comprueba que existe el toolchain:

```powershell
Test-Path "$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake"
```

Debe devolver `True`. `BUILD-WINDOWS.bat` detecta por defecto `C:\vcpkg`, `C:\dev\vcpkg` o `%USERPROFILE%\vcpkg`, instala/valida `joltphysics:x64-windows` y pasa el toolchain a CMake. El script usa un build directory nuevo (`%LOCALAPPDATA%\AltoriaPlayStudioBuild-vcpkg`) porque CMake fija el toolchain durante la primera configuración.

La integración oficial de vcpkg se consume con `find_package(Jolt CONFIG REQUIRED)` y el target `Jolt::Jolt`.

### 4. Configuración de producción en Windows

Desde `altoriaplay\studio`, el script `BUILD-WINDOWS.bat` exige Qt 6, Vulkan, ENet y Jolt. ENet se descarga si no hay un paquete local. El primer configure necesita Internet también para las demás dependencias fijadas por el proyecto.

Para configurar manualmente todo en modo estricto:

```powershell
cmake -S . -B build `
  -DALTORIA_BUILD_GUI=ON `
  -DALTORIA_REQUIRE_QT6=ON `
  -DALTORIA_USE_VULKAN=ON `
  -DALTORIA_REQUIRE_VULKAN=ON `
  -DALTORIA_FETCH_ENET=ON `
  -DALTORIA_REQUIRE_ENET=ON
cmake --build build --config Release --parallel
```

## Ubuntu / Debian

Instala headers y loader de Vulkan, driver Vulkan de la GPU, ENet y pkg-config:

```bash
sudo apt update
sudo apt install build-essential cmake ninja-build pkg-config \
  libvulkan-dev vulkan-tools mesa-vulkan-drivers libenet-dev
```

En equipos NVIDIA/AMD/Intel puede ser necesario instalar o actualizar el controlador Vulkan recomendado por el fabricante o la distribución. `libvulkan-dev` proporciona los archivos de desarrollo; no sustituye al driver Vulkan de la GPU.

Después configura:

```bash
cmake -S . -B build -G Ninja \
  -DALTORIA_USE_VULKAN=ON \
  -DALTORIA_REQUIRE_VULKAN=ON \
  -DALTORIA_FETCH_ENET=OFF \
  -DALTORIA_REQUIRE_ENET=ON
cmake --build build
```

Si la distribución no ofrece ENet, cambia `ALTORIA_FETCH_ENET=ON` y permite que CMake lo descargue.

## Comprobar la configuración

Al terminar CMake debe mostrar mensajes equivalentes a:

```text
Altoria: Vulkan backend enabled
Altoria: ENet transport enabled (...)
```

Si aparece `Vulkan SDK not found`, el renderer Vulkan no se ha compilado. Si aparece `ENet unavailable`, esa compilación usará TCP solamente. No confundas el SDK de desarrollo con el soporte del driver: para ejecutar Vulkan también se necesita un controlador/ICD compatible.

Después de instalar dependencias, elimina el directorio de build o usa uno nuevo para evitar que CMake conserve rutas `-NOTFOUND` de una configuración anterior:

```bash
cmake -S . -B build-clean ...
```

## Opciones CMake

| Opción | Valor por defecto | Efecto |
|---|---:|---|
| `ALTORIA_USE_VULKAN` | `ON` | Busca y compila el backend Vulkan si está disponible. |
| `ALTORIA_REQUIRE_VULKAN` | `OFF` | Con `ON`, falla de forma explícita si falta el SDK/loader. |
| `ALTORIA_FETCH_ENET` | `ON` | Descarga ENet v1.3.18 si no existe un paquete local. |
| `ALTORIA_REQUIRE_ENET` | `OFF` | Con `ON`, falla si ENet no pudo habilitarse. |

Vulkan es una dependencia externa y no se descarga automáticamente: se instala mediante LunarG SDK o el gestor de paquetes de la distribución.

# Jolt Physics in AltoriaPlay Studio

Altoria Studio already contains a Jolt adapter at
`src/physics/jolt-backend.cpp`. The CMake integration now builds the official
Jolt Physics `v5.7.0` source as a static dependency when enabled.

## Normal Windows build

Requirements: Visual Studio 2022 x64, CMake 3.24+, Git, Qt 6 MSVC 2022 x64,
and Internet access during the first configure.

From the `studio` directory:

```bat
BUILD-WINDOWS.bat
```

The script enables:

- `ALTORIA_ENABLE_JOLT=ON`
- `ALTORIA_FETCH_JOLT=ON`

CMake fetches the official repository at tag `v5.7.0`, using its `Build`
subdirectory. The Jolt static library is linked into `altoria_studio_core`,
and `ALTORIA_HAS_JOLT=1` enables the adapter. `create_physics_world()` then
selects Jolt automatically.

## Manual CMake build

Run in PowerShell from the `studio` directory:

```powershell
$env:CMAKE_PREFIX_PATH = 'C:\Qt\6.8.3\msvc2022_64'
$build = "$env:LOCALAPPDATA\AltoriaPlayStudioBuild"
cmake -S . -B $build -G 'Visual Studio 17 2022' -A x64 `
  -DALTORIA_BUILD_GUI=ON -DALTORIA_REQUIRE_QT6=ON `
  -DALTORIA_ENABLE_LUAU=ON -DALTORIA_ENABLE_JOLT=ON `
  -DALTORIA_FETCH_JOLT=ON -DLUAU_EXTERN_C=ON -DLUAU_BUILD_SHARED=OFF
cmake --build $build --config Release `
  --target altoria-studio altoria-studio-cli altoria-game-server altoria-studio-engine-tests --parallel
ctest --test-dir $build -C Release -R altoria-studio-engine-smoke --output-on-failure
```

A successful configuration prints:

```text
Altoria: Jolt Physics backend enabled (Jolt::Jolt)
```

The engine smoke test fails if the Jolt-enabled build unexpectedly selects the
built-in backend.

## Existing package or offline build

- Installed package: set `ALTORIA_ENABLE_JOLT=ON`, `ALTORIA_FETCH_JOLT=OFF`,
  and point `Jolt_DIR` or `CMAKE_PREFIX_PATH` to the package config directory.
- Explicit fallback: set `ALTORIA_ENABLE_JOLT=OFF`. Studio then uses its
  built-in physics implementation.

If CMake has already configured the build directory with Jolt disabled, rerun
CMake with the flags above. If you changed Jolt versions or package locations,
delete the build directory first so CMake does not reuse stale FetchContent or
package cache entries.

## MSVC runtime compatibility

Altoria sets `CMP0091=NEW` and `CMAKE_MSVC_RUNTIME_LIBRARY` before `project()`
to use the dynamic Visual C++ runtime (`/MD`, or `/MDd` in Debug) throughout
the build. When Jolt is fetched from source, CMake forces
`USE_STATIC_MSVC_RUNTIME_LIBRARY=OFF` and explicitly sets the Jolt target to the
same runtime. This avoids MSVC `LNK2038` errors caused by Jolt's upstream
`/MT` default being linked into the Qt/Studio `/MD` executable.

If Jolt was already compiled with `/MT` in an older build tree, remove its
binary build directory once before rebuilding. Keep the downloaded source:

```bat
rmdir /s /q "%LOCALAPPDATA%\AltoriaPlayStudioBuild\_deps\altoria_jolt-build"
BUILD-WINDOWS.bat
```

The next configure regenerates Jolt with `/MD`; the source checkout in
`_deps/altoria_jolt-src` remains available, so it does not need to be fetched
again.

## Runtime selection

The adapter reports `backend_name() == "Jolt"`. If Jolt cannot be fetched,
configured, or initialized, the current factory deliberately falls back to the
built-in physics backend. The engine smoke test verifies the selected backend
for Jolt-enabled builds.

Jolt's project and build documentation:
- https://github.com/jrouwe/JoltPhysics
- https://github.com/jrouwe/JoltPhysics/blob/master/Build/README.md
### Jolt 5.7 broad-phase filter construction

The adapter creates `ObjectLayerPairFilterTable` first, configures its allowed
layer pairs, and then passes it into
`ObjectVsBroadPhaseLayerFilterTable` along with the broad-phase interface,
broad-phase layer count, and object-layer count. Jolt 5.7 requires all four
constructor arguments.

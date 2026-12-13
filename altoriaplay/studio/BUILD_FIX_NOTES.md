# AltoriaPlay Studio build-fix notes

This package addresses the MSVC failures reported with the Humanoid/Playtest
update.

## Fixed

- Luau 0.750 is now configured with `LUAU_EXTERN_C=ON` and
  `LUAU_BUILD_SHARED=OFF`. `luau_runtime.cpp` calls Luau through headers
  included with C linkage; the matching static-library ABI prevents the
  unresolved `lua_*` VM and `luau_*` compiler symbols reported by MSVC.
- The CMake configuration checks that both `Luau.Compiler` and `Luau.VM`
  targets exist and prints the enabled C-API linkage mode.
- The earlier Qt `QString` to `std::string` assignment at
  `studio_window.cpp` scale-tool code remains converted through `utf8(...)`.
- The network source avoids redefining `WIN32_LEAN_AND_MEAN` when CMake already
  supplied it.
- `BUILD-WINDOWS.bat` discovers CMake from `PATH` or common install locations,
  uses a persistent build folder outside `%TEMP%`, and deploys Qt/compiler
  runtime files when `QTDIR` is configured.

## Validation performed here

- Platform-independent C++ core configured and built with GCC using
  `-Wall -Wextra -Wpedantic -Werror`.
- CTest: 2/2 tests passed (`altoria-studio-format-roundtrip` and
  `altoria-studio-engine-smoke`).
- The Qt/MSVC GUI build itself was not executable in this environment because
  the Windows MSVC toolchain and Qt 6.12.1 MSVC kit are unavailable. Run
  `BUILD-WINDOWS.bat` on the target Windows machine for final verification.

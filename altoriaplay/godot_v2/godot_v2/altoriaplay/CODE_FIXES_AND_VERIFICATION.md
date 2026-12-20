# AltoriaPlay code corrections and verification

This report describes corrections applied to the uploaded `AltoriaPlay_Matchmaking_FullFlow(1).zip` source tree.

## Corrected issues

### C++ networking

- Raised the TCP peer limit from 60 to 256 so the TCP dedicated server no longer advertises capacity that its accept loop cannot serve. On Windows, `FD_SETSIZE` is set to 512 before Winsock/ENet headers are included, leaving room for the listener plus the advertised client count.
- `TcpClient::connect` now closes the socket and fails if setting non-blocking mode fails. Previously the return value was ignored, allowing the game loop to operate on an unexpectedly blocking socket.
- TCP receive-buffer bounds now allow one receive-buffer read of framing slack beyond the maximum single frame. This prevents a valid maximum-sized frame split across reads from being rejected solely because the final `recv()` also contained trailing bytes.

### Protocol v2

- Sequence number zero is now rejected by v2 packet encoding and decoding. Zero remains reserved for the legacy unframed compatibility path. This prevents malformed v2 frames from bypassing the per-channel sequence/replay checks.
- Added regression checks for the zero-sequence case and for the TCP peer limit.

### Go matchmaking control plane

- Server re-registration now runs in one database transaction.
- Re-registering an existing server identity for the same game resets the old runtime player/reservation counters and deletes tickets associated with that identity in the same transaction. Previously counters could be reset while pending tickets remained, leaving orphaned tickets that could never redeem their reserved slot.
- Re-registering an identity for a different game remains a conflict.
- Added a regression test covering invalidation of pre-restart tickets and reservation cleanup.

## Verification performed

### C++

Clean Release configuration and build completed using the project's actual CMake options:

```bash
cmake -S studio -B build-clean -DCMAKE_BUILD_TYPE=Release \
  -DALTORIA_BUILD_GUI=OFF \
  -DALTORIA_BUILD_PLAYER=OFF \
  -DALTORIA_ENABLE_LUAU=OFF \
  -DALTORIA_USE_VULKAN=OFF \
  -DALTORIA_USE_OPENGL=OFF \
  -DALTORIA_BUILD_TESTS=ON
cmake --build build-clean -j2
ctest --test-dir build-clean --output-on-failure
```

Result: all four CTest tests passed:

- `altoria-studio-format-roundtrip`
- `altoria-studio-engine-smoke`
- `altoria-studio-roadmap-features`
- `altoria-studio-network-protocol`

The `altoria-game-server --help` command also ran successfully.

### Go

- All Go source files are `gofmt`-clean.
- `go test ./internal/config ./internal/formats` passed using the real source and normal module mode.
- All Go packages and their test files compiled with `go test -run '^$' ./...` in an isolated compile-check copy using temporary compile-only replacements for the four unavailable external modules. `go vet ./...` also passed in that compile-check copy. These stubs were not copied into the deliverable and this is a compile check only, not a runtime test.

## Verification blockers / not claimed as passed

- A full `go test ./...` could not run because the uploaded project has no `go.sum`, and this environment cannot resolve `proxy.golang.org` to download `mysql`, `pgx`, `modernc.org/sqlite`, and `golang.org/x/crypto`. No fabricated `go.sum` was added. Run `go mod tidy` and then `go test ./...` in an environment with network/module-proxy access.
- Qt 6 is not installed here. The GUI Studio and standalone Player Qt targets therefore were not built or runtime-tested. The CMake verification deliberately used the documented headless configuration.
- ENet, Jolt Physics, Luau and Vulkan SDKs/libraries were unavailable, so their optional integrations were not compiled in this verification pass.
- No live API/database deployment or real Player-to-dedicated-server matchmaking session was available. API behavior and the new transactional re-registration test are present in source but were not executed against a real SQLite driver in this environment.

## Important build note

The project options are `ALTORIA_USE_VULKAN` and `ALTORIA_USE_OPENGL`; there is no `ALTORIA_BUILD_DEDICATED_SERVER` option because the dedicated server target is included by default. Use the CMake command above for a clean headless build.

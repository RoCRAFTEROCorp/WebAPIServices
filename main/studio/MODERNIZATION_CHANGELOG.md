# AltoriaPlay modernization work log

## Implemented in this source update

- Extended the Qt `PlatformClient` with the Go backend's friend, profile,
  direct/group chat, chat message and game-presence endpoints.
- Added generic activity-session heartbeat/end calls while preserving the
  existing Studio-named methods as compatibility wrappers.
- Matched payload field names and pagination query names to the actual Go
  handlers: `to_user_id`, `members`, `before_id`, and `body`.
- Hardened TCP length-prefixed receive framing against oversized frame lengths
  and excessive incomplete-frame buffering.
- Improved the optional Jolt backend with bounded fixed-step accumulation,
  worker-thread count safety, body parameter validation, configured mass and
  gravity factor.
- Added `PLAYER_AND_ENGINE_ARCHITECTURE.md` describing Player launch/session
  lifecycle, transport protocol v2, server authority, replication, physics,
  renderer requirements and release gates.

## Validation

- Linux CMake/Ninja headless build completed successfully.
- CTest passed: 3/3 tests.
- Qt GUI and `PlatformClient` compilation could not be verified in this
  environment because Qt 6 development packages are unavailable.
- Jolt-specific compilation/runtime could not be verified because Jolt is not
  installed in this environment.
- ENet and Vulkan backends were not compiled in this validation build.
- Go tests were not run; the uploaded repository does not include `go.sum`, and
  dependency resolution is unavailable in this environment.

## Not claimed as complete

This is an incremental, tested modernization foundation, not a finished total
engine rewrite. The standalone Player application, authoritative network
replication, game join-ticket/control-plane API, full Jolt character controller,
and functional Vulkan swapchain renderer still require implementation and
platform-specific integration testing.

## Seven-phase implementation pass

- Added the standalone Qt `altoria-player` target with a separate secure-token
  store, game catalogue/download/ATPF validation, a basic playable viewport,
  client-side LocalScript lifecycle, presence heartbeat/end, Friends/Chat UI,
  and in-game chat over the dedicated-server Chat channel.
- Added dedicated-server Luau `Script` execution and client Luau
  `LocalScript` execution in separate contexts, with basic RunService events.
- Added the versioned ATN2 packet envelope, logical Control/Chat/Input/
  Snapshot/Assets channels, sequence tracking, inbound replay checks and
  ENet channel/sequence handling while retaining hardened TCP framing.
- Added server-authoritative player input simulation, chat relay, bounded
  fixed-step simulation and basic world collision resolution.
- Extended shared physics descriptors and Jolt integration for capsules,
  damping and gravity scaling; improved the common character controller.
- Replaced the Vulkan device-only probe with an off-screen image/render-pass
  renderer. This is not yet a swapchain or a viewport renderer.
- Tightened ATPF JSON parsing and expanded the headless regression suite.
- Added `SEVEN_PHASE_IMPLEMENTATION_REPORT.md` with exact scope, build steps,
  validation status and production gaps.

### Latest validation

- Linux headless CMake/Ninja build: successful.
- CTest: 4/4 passed.
- Qt 6, ENet, Jolt and Vulkan were unavailable, so those optional targets
  were not compiled or runtime-tested. Luau was disabled in the repeatable
  headless build. Go tests remain blocked by missing `go.sum` entries.

This remains an implementation milestone, not a claim that every optional
backend or the full engine rewrite is production-complete.

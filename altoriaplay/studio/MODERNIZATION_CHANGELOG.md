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

# AltoriaPlay Studio — remaining implementation plan

The source now contains meaningful first implementations across the roadmap.
The remaining work below is deliberately ordered around correctness and missing
backend contracts rather than adding UI controls that cannot work end to end.

## 1. Make runtime execution authoritative and testable

- Build and run the Luau-enabled branch against the pinned Luau 0.750 source on
  Windows CI; add tests for `task.wait`, coroutine resume/cancel, errors,
  per-tick budgets, callbacks and deterministic teardown.
- Give server and client separate DataModel snapshots, define ownership and
  replicate allowed changes through a versioned protocol.
- Add `Players`, character spawn/death/respawn lifecycle, physics-aware capsule
  collision and a skeletal animation controller that evaluates Motor6D bind
  poses and animation tracks.
- Define a typed property schema and diagnostics that carry script name, line,
  coroutine and execution context.

## 2. Finish the viewport/editor interaction model

- Replace coordinate-dialog terrain edits with a viewport brush cursor, ray-hit
  terrain sampling, continuous strokes and one undo transaction per stroke.
- Add transform pivot controls, group/ungroup, duplicate, align, hierarchy-aware
  selection and multi-object gizmo axis/plane handles.
- Add a resource cache for indexed meshes, normals, UVs and imported material
  definitions; implement texture maps and GPU skinning.

## 3. Complete renderer and audio features

- Add an environment/IBL path, shadow maps, normal/roughness/metallic maps,
  tone mapping and post-processing with explicit GPU budgets.
- Implement spatial audio emitters/listeners, streaming and supported codecs;
  retain Qt Multimedia only as a lightweight editor preview.
- Keep OpenGL 3.3 as the baseline until optional render backends reach feature
  parity and have automated visual tests.

## 4. Extend platform APIs before platform UI

- Specify authenticated upload-session create/append/complete/abort endpoints,
  content hashes, retry/idempotency and limits before implementing resumable
  client uploads.
- Add immutable asset version and restore endpoints, thumbnail upload/storage,
  dependency pinning, and archive/restore contracts.
- Add branch metadata and server-side collaboration primitives (locks,
  operations, conflict detection/merge, presence and reconnect recovery).
- Add integration tests for owner checks, referenced-asset deletion conflicts,
  upload cancellation, interrupted transfer recovery and version integrity.

## 5. Turn the development host into a production service

- Extend the local dedicated server with server-side Luau execution, authenticated
  sessions, strict input validation, authoritative player state and a protocol
  schema with compatibility negotiation.
- Add replication, reconnect, rate limiting, persistence, health checks,
  metrics, graceful shutdown, crash recovery and load testing.
- Implement a separate hosting/provisioning control plane. A public game must
  only be labelled live after a host has started the right build and passed a
  health check.
- Produce release manifests with engine/API/schema versions, content hashes
  and dependency locks; add clean-build/package/launch CI on Windows MSVC + Qt.

## Release gates

- Core and Luau-enabled tests pass under MSVC and Linux.
- Windows clean configure/build/stage, `windeployqt`, and packaged launch smoke
  test pass.
- Play/Stop rollback, character respawn, script teardown, downloaded asset
  restore, server protocol and publish/download round trips are automated.
- Backend integration tests run against a disposable database.
- Release notes distinguish local development features from cloud services and
  never label an unprovisioned game as live.

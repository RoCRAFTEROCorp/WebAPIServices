# AltoriaPlay Player and engine modernization architecture

This document defines the implementation boundary for the standalone Player and
the next Studio/server rewrite. It deliberately distinguishes working code from
planned systems: the current repository does not yet contain a packaged Player,
a production replication protocol, or a complete Vulkan renderer.

## Product boundaries

- **Studio** is the authoring application. It edits DataModel documents and
  publishes ATPF places through the existing AltoriaPlay HTTP API.
- **Player** is a separate end-user application. It authenticates an AltoriaPlay
  account, discovers published games, downloads a versioned ATPF place, joins a
  running server, and reports game presence for the authenticated account.
- **Game Server** is headless and authoritative. It owns simulation, script
  execution, player state, validation and replication. A published game is not
  considered live until a provisioned process has passed its health check.
- **Platform API** remains the source of truth for accounts, friendship,
  messaging, catalog, game metadata, assets and presence. The game transport
  must not duplicate account or social databases.

## Player launch lifecycle

1. Player signs in through `/altoriaplay-service/auth/login` and stores the
   opaque bearer token using the platform's secure local credential storage.
2. Player loads `/auth/me`, `/games`, and the selected game's metadata.
3. Player downloads the published ATPF and verifies its header, document
   structure and content digest before loading it.
4. Player requests a join ticket from the hosting/control-plane API. The current
   repository does not yet define this endpoint; do not send the long-lived
   bearer token to a game server as a substitute.
5. The client connects using a short-lived, game-scoped ticket and negotiates
   protocol version, capabilities and content build.
6. After a successful join, Player starts
   `POST /presence/sessions/games/{game_id}/start`, heartbeats the returned
   session every 15 seconds, and ends it on orderly exit.
7. On disconnect, Player attempts a bounded reconnect using a fresh join ticket.
   Presence cleanup is still safe if the process exits because the API expires
   leases after 60 seconds without heartbeat.

## Transport protocol v2

The existing transport uses TCP length-prefix framing and has an optional ENet
backend. The receive path now rejects frames larger than the existing 16 MiB
protocol limit and bounds buffered incomplete input to one maximum frame plus
its four-byte header.

The next protocol revision should use an explicit binary envelope:

- magic and protocol major/minor;
- message type and channel;
- flags (reliable, compressed, encrypted);
- monotonically increasing sequence number;
- payload length and bounded payload;
- optional acknowledgement/window metadata.

Recommended ENet channels:
- 0: reliable ordered control, authentication and scene lifecycle;
- 1: reliable ordered chat/system notifications;
- 2: unreliable sequenced player input;
- 3: unreliable sequenced snapshots;
- 4: reliable ordered asset/chunk transfer.

Do not mix large asset transfers with latency-sensitive input. Add per-channel
rate limits, maximum payloads, sequence validation, connection timeouts,
backpressure and bounded send queues. ENet is a transport, not authentication:
the server must validate short-lived join tickets and bind each peer to one
server-side player identity.

## Authoritative simulation

- Server owns player transforms, health, physics bodies, character lifecycle and
  all gameplay-affecting state.
- Client sends input intents with sequence and client tick, never trusted world
  transforms or arbitrary property mutations.
- Server validates movement limits, cooldowns, ownership and rate budgets,
  simulates at a fixed tick, then emits snapshots/deltas.
- Client interpolates remote entities and predicts only its locally controlled
  character. Reconciliation uses authoritative acknowledgements.
- DataModel replication is allowlisted and schema-versioned. Server-only
  instances and properties are never serialized to clients.
- Luau server and client contexts need separate DataModel snapshots, explicit
  remoting contracts, deterministic teardown and execution budgets.

## Physics

Jolt is the preferred runtime backend. The integration now clamps invalid body
parameters, applies the configured gravity factor and mass, and advances through
a bounded fixed-step accumulator. The built-in solver remains a deterministic
development fallback only; it is not feature-equivalent to Jolt.

The next physics milestone is a character controller using a capsule shape,
swept movement, slope limits, step offset, ground probing, jump buffering,
coyote time, and explicit grounded/falling/swimming/climbing states. Do not
implement player movement by directly editing a rigid body's transform.

## Rendering

Keep the Qt/OpenGL editor viewport as the compatibility path while the renderer
API is expanded. The existing Vulkan backend is only an instance/device probe,
not a complete renderer. A production Vulkan backend requires a window surface,
swapchain, command pools/buffers, synchronization, render passes or dynamic
rendering, descriptor/resource lifetime management, shader pipeline, depth
buffer, resize/recreation and device-loss handling. Build it incrementally and
keep a feature-capability table so Studio does not select an incomplete backend.

## Platform social integration added in this revision

The Qt `PlatformClient` now exposes calls for:
- public/current-user profiles and friend lists;
- friend request create/list/accept/decline;
- chat list, direct-message creation, group chat creation and invitations;
- message history and sending;
- game presence session start.

Request field names follow the Go handlers (`to_user_id`, `members`,
`before_id`, and `body`). The platform server remains responsible for friendship
and privacy policy enforcement. The current Qt API client is asynchronous;
callers must inspect `QNetworkReply` HTTP status and error payloads and must
not assume a returned reply means the operation succeeded.

## Release gates

- Qt Player UI and packaged Player binary build on Windows, Linux and macOS.
- Player sign-in, discovery, download, join, heartbeat and leave are integration
  tested against a disposable AltoriaPlay backend and a real dedicated server.
- ENet and TCP pass malformed-frame, fragmentation, backpressure, reconnect and
  load tests.
- Jolt passes deterministic fixed-step, character controller and stress tests.
- Vulkan is enabled by default only after swapchain rendering and automated
  visual tests pass on supported GPU/driver combinations.
- The API contract is versioned; any join-ticket or matchmaking endpoint is
  implemented in Go before Player depends on it.

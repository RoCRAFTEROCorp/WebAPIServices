# AltoriaPlay Player and engine modernization architecture

This document defines the implementation boundary for the standalone Player and
the Studio/server rewrite. The repository now contains a Qt Player source target
and a versioned transport foundation, but not a packaged release, production
replication protocol, or complete Vulkan viewport renderer. See
`SEVEN_PHASE_IMPLEMENTATION_REPORT.md` for the precise status of this delivery.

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
2. Player starts and heartbeats its own `/presence/sessions/player/start` lease
   while the signed-in Player app is open, then loads `/auth/me`, `/games`, and
   the selected game's metadata.
3. Player downloads the published ATPF and verifies its header, document
   structure and content digest before loading it.
4. The current Go API documentation does not define a join-ticket endpoint.
   The current Player asks the user for a separate server access token; the
   account bearer token is never forwarded to the game server. A signed,
   short-lived matchmaking ticket remains a required platform/backend feature.
5. The client connects using the separate server credential. Full capability
   negotiation and content-build negotiation remain future protocol work.
6. After a successful join, Player starts
   `POST /presence/sessions/games/{game_id}/start`, heartbeats the returned
   session every 15 seconds, and ends it on orderly exit.
7. On disconnect, Player attempts a bounded reconnect using a fresh join ticket.
   Presence cleanup is still safe if the process exits because the API expires
   leases after 60 seconds without heartbeat.

## Transport protocol v2

The transport now wraps application payloads in the ATN2 binary envelope for
new messages and retains TCP length-prefix framing. The envelope contains magic,
protocol major, channel, reliability flags, sequence number and bounded payload
length (maximum 16 MiB). The decoder can accept legacy frames where configured.
The TCP path bounds incomplete receive buffers and the ENet adapter maps the
five logical channels to actual ENet channels, reliability modes and per-channel
sequence counters. Capability negotiation, compression, cryptographic
protection, acknowledgements and send-window metadata remain future work.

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

The shared controller now includes acceleration, air control, sprint, jump
buffering, coyote time, gravity and a conservative AABB collision resolver. The
Jolt body adapter supports capsules and damping properties. This is still a
foundation: swept capsule movement, slope/step handling, robust ground probing
and the full grounded/falling/swimming/climbing state model remain future work.

## Rendering

Keep the Qt/OpenGL editor viewport as the compatibility path while the renderer
API is expanded. The Vulkan backend now creates a device, graphics queue,
command resources, synchronization, an RGBA8 off-screen image, render pass and
framebuffer. It still has no window surface/swapchain, mesh pipeline, shader
materials, depth buffer, presentation or Qt viewport integration. Studio's
interactive viewport continues to use Qt/OpenGL.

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


## Implemented code status

The repository includes `altoria-player` as a Qt source target, separate client
LocalScript and dedicated-server Script execution contexts, a basic client
viewport/session, server-side movement input simulation, chat relay, and the
ATN2 channel envelope. These are implementation foundations; they do not imply
full DataModel replication, Roblox API parity, secure matchmaking, production
anti-cheat, full Jolt character-controller behavior or full Vulkan presentation.
The reproducible headless build and its four CTest suites pass. Optional GUI and
third-party backends must be compiled and integration-tested on machines with
their SDKs installed.

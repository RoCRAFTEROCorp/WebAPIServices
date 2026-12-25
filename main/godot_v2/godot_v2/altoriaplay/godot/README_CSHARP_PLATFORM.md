# AltoriaPlay — Godot C# platform client

This folder now includes a C# client layer and a C# platform hub integrated with the
existing Godot 4.8 project. The Go HTTP service remains authoritative for accounts,
privacy, authorization, purchases, inventory, group permissions and matchmaking.

## Open and run

1. Install the **Godot .NET (C#) edition** matching this project and the .NET SDK
   required by that Godot release (Godot 4.8 uses .NET 10).
2. Open `AltoriaPlay.csproj` in Godot (or open this folder as a Godot .NET project).
3. Build the C# project from the Godot editor or run `dotnet build AltoriaPlay.csproj`.
4. Start the Go API service and set its origin in the launcher (default:
   `http://127.0.0.1:8080`).
5. From the launcher, select **Full Platform (C#)**. Register or sign in there.

`AltoriaPlayApi` is registered as an autoload at `/root/AltoriaPlayApi`. It owns the
HTTP transport, API base URL, in-memory bearer session, session-presence heartbeats,
request error normalization and download/upload helpers. `PlatformHub` is the C# UI
scene at `scenes/platform_hub.tscn`.

## Implemented API client surface

The C# SDK has endpoint methods for the documented public/player routes in
`altoriaplay/README.md` and `cmd/server/main.go`:

- Authentication, feature flags, user summaries, extended profiles, editable profiles,
  account settings, account changes and password changes.
- Friend lists, friend requests, accept/decline, global presence and activity leases.
- Inventory and avatar category trees, user inventory, avatar reads/updates, body colors,
  wear/remove items and worn-item asset downloads.
- Catalog list/detail/create/update/delete/publish/purchase, code redemption, wallet and
  transaction history.
- Games list/mine/create/read/update/delete, ATPF draft save/publish, publication status,
  immutable version listing/download, source download, matchmaking join requests, game
  dependencies and dependency downloads.
- Development asset metadata, direct base64 upload, upload sessions, binary chunks,
  completion/cancel, versions and downloads. `UploadDevelopmentAssetAsync` performs the
  documented SHA-256 + chunked upload flow.
- Forums, posts, replies and forum settings.
- Groups, local multipart icon/cover uploads, group configuration/settings, invitations,
  membership, role CRUD/assignment, bans, ownership transfer, group walls and announcements.
- Direct messages, group chats, chat invitations, message history and message sending.
- Platform admin settings/admin list/grant/revoke, plus the separate AI assistant info/chat
  endpoints exposed by the same Go process.

`RequestAsync` and `RequestRawAsync` are also public for backend extensions that are not
represented by a convenience wrapper yet. The Godot hub includes interactive workflows
for sign-in, profiles, friends/requests, groups, chat, inventory/avatar, catalog/economy,
game discovery/matchmaking, forums, settings and administration. The more advanced creator
operations (for example ATPF draft publishing, development-asset upload/versioning and
catalog seller CRUD) are available through the C# service methods but are not yet all
exposed as dedicated editor screens.

## Security and backend boundaries

- Bearer tokens are kept in memory by the C# client and are **not written as plaintext**
  to `user://` files. Users must sign in again after restarting the C# hub.
- The Go middleware remains the enforcement point for IP rate limits, request-body
  limits, upload/download concurrency limits, feature gates and server-side authorization.
  The client surfaces HTTP status/error responses (including throttling and capacity errors)
  rather than trying to bypass or duplicate those controls.
- The client never includes the dedicated-server key and intentionally does not expose
  `/altoriaplay-service/internal/game-servers/*`. Those routes are server-to-server only.
- Purchases, permissions, role hierarchy, visibility and inventory ownership are not
  reimplemented as client-side authorization; the Go API validates them on every call.
- Group wall and announcement reads are public as documented; creating wall posts and
  announcements still requires the backend's membership/permission checks.
- ATPF draft/publish requests are sent as raw `application/atpf` bytes. The backend validates
  the document and its dependencies.
- The C# Games page requests an ENet matchmaking ticket and passes the ticket/server
  metadata to the supplied `AltoriaGameNet` runtime. The in-memory C# bearer session is
  bridged to the existing GDScript presence adapter so game presence begins only after
  the server accepts the ticket. The existing generic 3D world remains the current game
  runtime; this addition does not convert the world, Player, Studio or Luau scripts to C#.

## Existing project compatibility

The supplied Godot project was GDScript-based before this change. The new platform API,
service facade and platform hub are C#. The existing launcher, 3D world, Studio scripts,
Luau integration and ENet game networking files are retained in GDScript so this addition
is incremental and does not discard the current game runtime. The C# Games page bridges
matchmaking tickets into that existing ENet runtime. This is a C# platform-client addition,
not a full GDScript-to-C# rewrite of gameplay, Studio, or the Luau runtime. The launcher
exposes the C# hub alongside the existing Player and Studio entry points.

## Important build note

This environment did not contain the Godot .NET editor or the .NET SDK, so the C# assembly
could not be built here. Use the Godot .NET edition matching the project's engine version;
this project targets `net10.0` and uses `Godot.NET.Sdk/4.8.0`. Keep those aligned with your installed Godot .NET 4.8 editor. The Go backend source was not
modified by this client implementation.

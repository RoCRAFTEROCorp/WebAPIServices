# AltoriaPlay real-time presence implementation

## Behavior

- A validated Player login (including a restored saved login) starts a dedicated Player activity lease. The server derives presence `1` (Online) while that lease is active.
- Player renews its lease using the server-provided heartbeat interval (15 seconds by default; 60-second lease timeout).
- When a dedicated game server accepts the Player, the game window starts its own game lease and presence becomes `3` (`in_game`).
- Leaving or disconnecting from a game ends that game lease. Presence then returns to the highest-priority remaining app: `in_studio` if Studio remains open, otherwise `1` (Online) if Player remains open.
- Closing Player or Studio ends that app's activity lease during normal shutdown. The server janitor expires abandoned leases after crashes, forced termination, or loss of network.
- Studio continues to use its existing Studio lease, producing `2` (`in_studio`). Logout revokes the exact bearer token and removes all leases created by that token.
- The backend no longer treats a still-valid authentication token by itself as proof that the user is Online. With no live Studio, game, or Player lease, presence is `0` (Offline).

## Multi-app behavior

App leases are independent. The effective precedence is `in_game` (3), then `in_studio` (2), then `online` (1), then Offline (0). Therefore entering a game shows `in_game` even if Studio remains open; leaving the game restores Studio if it is still open, otherwise Player Online. Closing Player while Studio remains open leaves `in_studio`; closing Studio while Player remains open leaves Online (or In Game if Player is still playing). Offline is set when the last active app/game lease is gone.

Normal Player/Studio close and Studio sign-out explicitly end or revoke their leases. A force-kill, crash, or network loss is recovered by the server's 60-second lease expiry.

## Files changed

- `internal/handlers/presence_sessions.go`: adds Player leases and derives presence from live game, Studio, and Player leases (game has highest priority).
- `internal/handlers/users.go`: keeps presence-read reconciliation aligned with the live app-lease model. The existing auth logout handler already revokes a bearer token and deletes leases created by that token.
- `cmd/server/main.go`: registers `POST /altoriaplay-service/presence/sessions/player/start`.
- `studio/src/network/platform_client.hpp` and `.cpp`: adds Player-session start request.
- `studio/src/player/main.cpp`: starts Player presence after login, heartbeats it, retries expired leases, sets game presence after server acceptance, restores the remaining app state when a game ends, and performs bounded cleanup during close.
- `studio/src/gui/studio_window.cpp` and `.hpp`: handles Studio presence start/heartbeat/end and the in-flight start/shutdown race; Studio logout revokes its bearer session.
- `internal/handlers/presence_sessions_test.go` and `internal/handlers/presence_read_test.go`: cover Player Online -> In Game -> Online -> Offline, Studio/game precedence, token-only Offline, logout isolation, and read reconciliation.
- `README.md` and `studio/STUDIO_PRESENCE.md`: update lifecycle and precedence documentation.

## Verification

- `gofmt` completed successfully for the changed Go source and tests.
- The Go test command was attempted, but this uploaded project does not include `go.sum`; test execution stopped before compilation with missing checksum entries for the existing MySQL, PostgreSQL, SQLite, and crypto modules. Run `go mod tidy` or `go mod download` in the server project environment, then `go test ./internal/handlers ./internal/config ./cmd/server`.
- A Windows Qt/MSVC Player build was not available in this environment. Build the `altoria-player` CMake target on the Windows setup to verify the Qt client changes.

# Presence and public profile fixes

This update changes both the Go backend and the Godot C# client. Deploy both sides together.

## Presence states

- `0`: Offline
- `1`: Online
- `2`: En Studio
- `3`: En Juego

Registration and login now create an Online presence lease and return its session ID. Godot adopts that lease and renews it every 15 seconds. Studio and game activity use separate leases and take precedence over Online. A normal logout calls `/auth/logout`, which revokes that device's auth token, removes all of its presence leases, and recalculates the account's status.

A client that crashes or loses its network connection cannot send logout. Its lease expires after 60 seconds; the server janitor runs every 15 seconds and reconciles the account. Therefore unexpected shutdown is corrected within approximately 60–75 seconds after the last successful heartbeat, assuming the Go server and presence janitor are running.

The account can remain Online/Studio/In Game after one device logs out when another device still has a live presence lease. This is intentional; the backend calculates account-wide presence across devices.

The `altoriaplay.features.presence` flag must remain enabled in `config.json` for the endpoints and janitor to run.

## Public profile search and navigation

Godot now uses `GET /altoriaplay-service/users/search?query=...` for username discovery. The backend returns matching users and honors `profile_search_visibility` (`public`, `friends`, or `nobody`). Numeric IDs continue to open `GET /altoriaplay-service/users/{id}/profile` directly.

The profile detail page has its own “Volver a perfiles públicos” action. It clears the previous search/ID and opens the directory home, so it cannot replay the previous ID as a route or return target.

## Deployment

1. Rebuild and restart the Go backend from `altoriaplay` so the online lease endpoints and public username search route are active.
2. Open/build the Godot C# project from `altoriaplay/godot_v2` and replace the old client with this version.
3. Confirm `features.presence` is `true` in the active server configuration.

The archive also synchronizes the duplicate C# files under `altoriaplay/godot_v2/godot_v2` so that copy does not retain the old behavior.

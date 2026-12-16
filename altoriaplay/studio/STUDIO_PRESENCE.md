# AltoriaPlay Studio presence lifecycle

Studio and Player use authenticated, independent activity-session leases rather
than sending one-time numeric presence updates.

## Lifecycle

1. When Studio opens, it validates a saved bearer token with
   `GET /altoriaplay-service/auth/me`; on successful validation or a new login, it
   starts `POST /altoriaplay-service/presence/sessions/studio/start`.
2. When Player opens after a successful login or restores a saved login, it starts
   `POST /altoriaplay-service/presence/sessions/player/start`.
3. Each app receives a `session_id` and `heartbeat_interval_seconds`, then renews
   its own lease with
   `POST /altoriaplay-service/presence/sessions/{session_id}/heartbeat`.
4. When a dedicated game server accepts the Player, the game window starts its
   own `POST /altoriaplay-service/presence/sessions/games/{game_id}/start` lease.
5. Normal app/game close ends only that app's own lease with
   `DELETE /altoriaplay-service/presence/sessions/{session_id}`. Sign-out revokes
   the bearer token and the backend removes leases attached to that token.

The backend lease lasts 60 seconds. If an app crashes, the operating system
terminates it, or the network disappears, the lease expires automatically and
the backend recalculates the user's state. Player and Studio retry transient
heartbeat failures; an expired lease (HTTP 404) is replaced with a new session.

## Presence codes

Studio does not send a hard-coded numeric value for `in_studio`. The server
assigns the status using the `presence_codes` configuration in `config.json`
when the Studio activity session starts and when its heartbeat is renewed.

With the default configuration, the visible state is `in_studio: 2`; custom
server configurations remain authoritative.


## Effective states

The server derives presence from live app leases, not merely from an unexpired
authentication token. With the default codes, an active game has priority (`3`), then Studio (`2`),
then the signed-in Player app (`1`), otherwise the account is
Offline (`0`). This aggregation means closing one app does not force Offline
while another app/device still has a live activity lease.

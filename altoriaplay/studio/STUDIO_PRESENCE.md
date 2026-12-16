# AltoriaPlay Studio presence lifecycle

The desktop editor now uses the authenticated activity-session API rather than
sending a one-time numeric presence update.

## Lifecycle

1. When the editor opens, it checks whether a saved Studio bearer token exists.
   If present, Studio validates it with `GET /altoriaplay-service/auth/me`.
2. After a successful validation (or a new interactive login), Studio starts an
   activity lease with
   `POST /altoriaplay-service/presence/sessions/studio/start`.
3. The server returns a `session_id` and
   `heartbeat_interval_seconds`. Studio renews that same session with
   `POST /altoriaplay-service/presence/sessions/{session_id}/heartbeat` at the
   server-provided interval.
4. On normal editor shutdown, Studio attempts
   `DELETE /altoriaplay-service/presence/sessions/{session_id}`. Sign-out revokes
   the bearer token; the backend removes activity leases attached to that token.

The backend lease lasts 60 seconds. If the editor crashes, the operating system
terminates it, or the network disappears, the lease expires automatically and
the backend recalculates the user's state. A transient heartbeat failure is
retried; an expired lease (HTTP 404) is replaced with a new Studio session.

## Presence codes

Studio does not send a hard-coded numeric value for `in_studio`. The server
assigns the status using the `presence_codes` configuration in `config.json`
when the Studio activity session starts and when its heartbeat is renewed.

With the default configuration, the visible state is `in_studio: 2`; custom
server configurations remain authoritative.

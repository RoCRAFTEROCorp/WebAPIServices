# AltoriaPlay Studio authentication diagnostics

## What the repository shows

The Studio desktop client posts to:

`POST /altoriaplay-service/auth/login`

The backend included in this repository accepts either `username` or `email` as
an identity. Its login handler first reads `username`, falls back to `email` only
when `username` is empty, and matches that identity against both the username
and email columns.

The former Studio client sent only `username` and assembled JSON by hand. Its
string escaping removed ASCII control characters from the input. That can
change a password containing tabs/newlines or other control characters instead
of preserving the exact credential the user entered. The GUI also did not show
the API base URL on an authentication failure, making it harder to detect a
stale `BaseSettings.xml` beside the executable.

These defects are plausible compatibility causes, but the repository alone
cannot prove which condition caused a particular HTTP 401 on a remote server.
A production API may be running a different revision from the source bundled
with Studio. Compare the API URL and JSON body used by the successful `curl`
request with the host and payload displayed/sent by Studio.

## Current Studio behavior

- Sends an email address only in the `email` field, or a username only in
  the `username` field. This avoids older API deployments treating an email
  placed in `username` as a username-only lookup. The bundled backend accepts
  both forms because it falls back from an empty `username` to `email`.
- Uses complete JSON string escaping rather than deleting control characters.
- Trims the identity field only; passwords are not trimmed or normalized.
- Displays HTTP status, response body, and the actual API base URL on failure.
- Verifies a returned bearer token using `GET /altoriaplay-service/auth/me`
  before storing it in Windows Credential Manager / the platform keychain.
- Validates an existing saved token before reusing it and clears it only when
  the API explicitly returns HTTP 401. Transient network/API errors do not
  silently delete the saved credential.
- Adds a sign-out command that attempts to revoke the server token and then
  clears the local credential, with a warning if only local sign-out is possible.
- Starts an authenticated Studio activity session after login and when a saved
  login is restored on editor startup.
- Renews that lease using the server-provided heartbeat interval for as long as
  the editor remains open, and ends the session on normal editor shutdown or
  sign-out. If Studio crashes or loses the network, the server expires the
  60-second lease automatically.
- A presence failure is logged separately and does not undo a successful
  authentication.

## Diagnosing a remaining 401

1. Check that the API host printed by Studio is exactly the same host used by
   the successful `curl` request.
2. Check the identifier field in the successful request. Studio sends an
   address containing `@` in `email`; otherwise it sends the value in
   `username`. The password is sent unchanged.
3. Keep the password byte-for-byte identical. Do not remove intentional leading
   or trailing spaces.
4. If Studio reports HTTP 200 from login but `/auth/me` fails, inspect the
   token/session behavior of the deployed API rather than changing the password.

Never include the password or bearer token in a support log or bug report.

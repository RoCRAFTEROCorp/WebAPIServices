# Native Studio and Player account creation

Both Qt applications use the same Go account API and the shared C++ libcurl authentication client. The account dialog is implemented in `studio/src/network/auth_dialog.*` and included by both `altoria-studio` and `altoria-player`.

## User experience

- Studio: `Publish → Sign in / Create AltoriaPlay account...` opens a dialog with **Sign In** and **Create Account** tabs.
- Player: when no valid Player session is saved, the launch authentication dialog offers the same two tabs. A valid saved Player session is verified and reused automatically. The **Account settings** tab also provides **Sign in / Create another account…**, allowing a user with an existing session to switch identities; Player saves the replacement session, attempts to revoke the previous token, then closes so the next launch uses the new account.
- Create Account asks for username, email, password, and password confirmation.
- The client checks the username alphabet/length, password UTF-8 byte length (8–72), and password confirmation before making the request. The Go API remains authoritative for email validation, duplicate checks, registration policy, and account creation.
- A successful registration returns an authenticated bearer token. The client verifies it with `GET /altoriaplay-service/auth/me` before accepting it.

## Server endpoints

- `POST /altoriaplay-service/auth/register` with `{ "username": "...", "email": "...", "password": "..." }`.
- `POST /altoriaplay-service/auth/login` with either a `username` or `email` field and `password`.
- `GET /altoriaplay-service/auth/me` using `Authorization: Bearer <token>` to validate the resulting session.

Registration must be enabled in the Go server configuration (`altoriaplay.features.auth` and `altoriaplay.features.registration`) and not disabled by the database `registration_open` setting. If registration is closed, the client displays the API's error response; it does not bypass the server's policy.

## Session storage

Player and Studio retain separate operating-system credential entries: `AltoriaPlay.Player.Session` and `AltoriaPlay.Studio.Session` on Windows Credential Manager. Registering in one application does not overwrite the other application's session. On macOS/Linux, the existing Keychain/Secret Service storage paths are reused. The token is not written to a plaintext config file.

## Build integration

`studio/src/network/auth_dialog.cpp` and `.hpp` are part of both Qt targets in `studio/CMakeLists.txt`. Build both targets with the Qt 6 Widgets and Network components enabled.

# Player C++ review and group image upload

## Group image selection

The Player now exposes a dedicated **Upload/replace group icon and cover from files** action in
Groups > Open/manage. The user can choose an icon, a cover/banner, or both. Cancelling one
file picker leaves that image unchanged; cancelling both performs no request.

The action sends a multipart PATCH request to
`/altoriaplay-service/groups/{id}/settings`, using the backend's `icon_file` and `cover_file`
form fields. This matches `parseGroupRequest` and `UpdateGroupSettingsWithStorage` in Go.
The existing URL-based action remains available. Group creation already uses the same
multipart upload helper and file fields.

Supported file formats follow the Go handler: PNG, JPEG, GIF, and WebP. The server enforces
the configured image size limit and validates the actual image bytes.

## C++ review performed

Reviewed the Player's `main.cpp` group management flow and the multipart implementation in
`network/platform_client.cpp/.hpp`, including:
- multipart field names and PATCH method;
- ownership/lifetime of the multipart body and opened files;
- selected-file cancellation and failed-file-open handling;
- relevant Qt includes and `QInputDialog::getText` call signatures;
- remaining `QString::fromLatin1` usage (the remaining call receives QByteArray output
  from `QCryptographicHash::hash(...).toHex()`).

No additional definite compile-time defect was established by this static pass. This is not
a substitute for compiling with the user's Windows MSVC/Qt toolchain. In particular, this
environment cannot certify the full Player build or exercise authenticated API calls against
a running Go server.

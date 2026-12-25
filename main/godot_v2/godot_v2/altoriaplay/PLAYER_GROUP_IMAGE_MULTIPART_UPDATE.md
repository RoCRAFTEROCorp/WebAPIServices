# Player: local group image uploads

The Player now exposes the backend's `multipart/form-data` group image upload fields.

- Group creation opens native file pickers for an optional icon and cover.
- Group settings allow selecting replacement icon and/or cover files. Cancelling either picker leaves that image unchanged.
- `PlatformClient::uploadGroupImages` sends ordinary text fields plus files using the exact backend field names `icon_file` and `cover_file`.
- The request retains the bearer token and lets Qt generate the multipart boundary/content type. Files are streamed from disk using `QHttpPart::setBodyDevice`.
- The backend remains unchanged; accepted image formats and size limits are enforced by the server.

Build verification: source-level inspection only in this environment. A Windows MSVC/Qt build and upload against the running backend are still required.

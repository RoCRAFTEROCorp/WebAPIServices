# Player: avatar, groups and authenticated account integration

This implementation is grounded in the Go route registrations and handlers in `cmd/server/main.go`, `internal/handlers/avatar.go`, `groups.go`, `group_management.go`, `group_assets.go` and `user_management.go`.

## Avatar and inventory
- Loads the category/subcategory tree from `GET /altoriaplay-service/avatar/categories`.
- The Avatar tab provides category selection and a filtered list of owned wearable items.
- Loads the complete authenticated inventory from `GET /altoriaplay-service/users/{id}/inventory`; the category filter is applied in the Player so the complete outfit selection remains available across category changes.
- Displays owned wearable items as checkable avatar outfit entries. The selection is retained when changing categories; saving sends the complete selected owned-item set to `PATCH /altoriaplay-service/users/me/avatar` with `catalog_item_ids`, rather than accidentally removing worn items from other categories.
- Keeps the dedicated wear/remove operations: `POST /altoriaplay-service/users/me/avatar/items/{id}/wear` and `DELETE /altoriaplay-service/users/me/avatar/items/{id}`.
- Edits the six body color channels through `PUT /altoriaplay-service/users/me/avatar/body-colors` with the exact `{ "colors": { ... } }` body expected by Go.
- Refreshes avatar and inventory after successful changes.

The Go backend currently exposes body colors and owned wearable catalog item IDs as avatar appearance controls. It does not expose a 3D body-scale/rig editor, facial sliders, or arbitrary geometry controls; those controls have not been fabricated in the Player.

## Group management
- Retains group create/join/leave/invite acceptance and the existing management actions for group settings, config, roles, member roles, moderation, ownership transfer and deletion.
- Group icon/cover uploads use the existing multipart upload method and Go's `icon_file` / `cover_file` fields.
- Adds direct icon URL and cover/banner URL editing/clearing via `PATCH /altoriaplay-service/groups/{id}/settings`.
- Config editing uses `PATCH /altoriaplay-service/groups/{id}/config` and `config_json` with the backend-supported `join_policy` and `max_members` keys.

## Authenticated user
- Adds profile editing through `GET /altoriaplay-service/users/me/profile` and `PATCH /altoriaplay-service/users/me/profile` for display name, bio, avatar URL, profile banner URL and website.
- Adds account username/email updates through `PATCH /altoriaplay-service/users/me/account`, requiring current password.
- Adds password change through `PUT /altoriaplay-service/users/me/password`, requiring current and new password.
- Adds privacy, visibility, theme, language and notification preferences through `GET/PATCH /altoriaplay-service/users/me/settings`, using only keys and enum values accepted by the Go handler.

## Verification boundary
The source edits, route contracts and ZIP structure were checked. This environment does not contain the user's Windows MSVC 2022 + Qt 6.12.1 build toolchain or a running AltoriaPlay Go backend, so this is not a claim that the Windows Player has been compiled or that authenticated API calls have been exercised end-to-end. Build on Windows with `BUILD-WINDOWS.bat`; then test with an account that owns wearable catalog items and has permission to manage a group.

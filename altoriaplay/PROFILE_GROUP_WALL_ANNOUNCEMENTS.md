# AltoriaPlay API additions

## User profiles
- `GET /altoriaplay-service/users/{id}` remains public and no longer rejects the profile based on the legacy `profile_visibility` setting.
- `GET /altoriaplay-service/users/{id}/profile` is public and returns the extended profile.
- `GET /altoriaplay-service/users/me/profile` requires a bearer token.
- Extended profiles include `groups` when `groups_visibility` permits it. Each entry contains `id`, `name`, `description`, `icon_url`, `cover_url`, and the user's `role`.
- Joined groups are independently controlled by `groups_visibility`; hiding general activity does not silently hide the groups list. Friends and statistics retain their existing privacy filtering.

## Group content
- `GET /altoriaplay-service/groups/{id}/wall`: latest 500 wall posts.
- `POST /altoriaplay-service/groups/{id}/wall`: authenticated group members can create a post using `{ "body": "..." }`.
- `GET /altoriaplay-service/groups/{id}/announcements`: latest 500 announcements.
- `POST /altoriaplay-service/groups/{id}/announcements`: authenticated users with `manage_messages` permission can create one using `{ "title": "...", "body": "..." }`.
- New `group_wall_posts` and `group_announcements` tables are created by the normal additive schema initialization, with group foreign keys and lookup indexes.

## Verification
Ran gofmt successfully. `go test ./...` could not run in this environment because the uploaded project has no `go.sum`; Go reported missing checksum entries for mysql, pgx, sqlite, and x/crypto dependencies. Run `go mod tidy` (or `go mod download`) in a network-enabled Go environment, then `go test ./...`.

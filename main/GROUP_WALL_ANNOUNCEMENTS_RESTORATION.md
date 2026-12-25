# Group wall and announcements API restoration

This update restores the group wall and group announcements endpoints to the live
HTTP router and ensures the database schema required by their existing handlers is
created automatically for new and existing installations.

## Restored endpoints

| Method | Route | Access |
| --- | --- | --- |
| GET | `/altoriaplay-service/groups/{id}/wall` | Public read; latest 500 posts |
| POST | `/altoriaplay-service/groups/{id}/wall` | Bearer authentication and group membership; JSON `{ "body": "..." }` |
| GET | `/altoriaplay-service/groups/{id}/announcements` | Public read; latest 500 announcements |
| POST | `/altoriaplay-service/groups/{id}/announcements` | Bearer authentication and `manage_messages`; JSON `{ "title": "...", "body": "..." }` |

All responses use the standard JSON response envelope. Wall post bodies are limited to
1–10,000 characters. Announcement titles are limited to 1–120 characters and bodies to
1–20,000 characters.

## Database and SQL compatibility

- Added `group_wall_posts` and `group_announcements` to additive schema initialization.
- Both tables cascade when their group or author is deleted.
- Added group/time indexes for newest-first listing.
- Added PostgreSQL generated-ID handling for inserts into both tables.
- Added MySQL identifier quoting for the `groups` table when referenced by the new
  foreign keys.

Existing databases are migrated automatically at server startup using
`CREATE TABLE IF NOT EXISTS` and `CREATE INDEX IF NOT EXISTS` (with the existing MySQL
compatibility handling). No manual data migration is required.

## Authorization

- Any authenticated group member can create a wall post.
- Only a group member whose role grants `manage_messages` can create announcements;
  group owners retain the permissions already granted by the group permission layer.
- Reads remain public, matching the original API contract.

## Tests added

- Group wall create/list persistence and non-member rejection.
- Announcement permission rejection and authorized create/list flow.
- HTTP route registration for all four method/path combinations.
- PostgreSQL generated-ID detection and MySQL `REFERENCES groups` quoting.

## Verification status

`gofmt` completed. The SQLite schema DDL, indexes, inserts, and group-delete cascades
were exercised with Python's SQLite engine. The Go test suite could not be executed in
this environment because the archive does not include `go.sum` and external module
resolution is blocked. In a network-enabled Go environment, run `go mod tidy` followed
by `go test ./...` from this directory.

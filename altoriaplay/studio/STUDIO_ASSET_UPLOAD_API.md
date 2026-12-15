# Studio development asset uploads and versions

The API routes below are registered under `/altoriaplay-service` and require
an authenticated bearer token. This requirement applies to asset listing,
metadata, all downloads (including public assets), version operations, game
asset dependencies, and upload sessions/chunks. Anonymous requests receive
HTTP 401. Upload sessions and chunks are scoped to the authenticated owner and
expire after 24 hours.

`GET /assets` returns public development assets plus the authenticated account's
private assets. A private asset can only be read directly by its owner. A signed-in
viewer can download it through a published game's dependency route only when the
game owner deliberately attached it and the game's visibility rules allow access.

## Create a session

`POST /assets/uploads`

```json
{
  "asset_id": 0,
  "name": "Environment model",
  "description": "Uploaded from Studio",
  "asset_type": "model",
  "format": "atml",
  "visibility": "private",
  "total_bytes": 182733,
  "chunk_size": 1048576,
  "sha256": "64 lowercase hexadecimal characters"
}
```

Set `asset_id` to `0` or omit it to create a new development asset. Set it to
an existing asset ID owned by the caller to upload the next immutable version.
For an existing asset, the asset type and format must match the existing
record; its visibility is retained. The API returns `upload_id`, `chunk_size`,
`chunk_count` and `expires_at`.

Chunk size must be from 64 KiB through 4 MiB; Studio currently uses 1 MiB.
At most 2,048 chunks are accepted for one session.

## Upload, inspect, complete or cancel

- `PUT /assets/uploads/{upload_id}/chunks/{index}` with raw
  `application/octet-stream` bytes.
- `GET /assets/uploads/{upload_id}` returns the received chunk indices. This
  allows a client to retry a chunk whose response was lost without uploading
  chunks that the server already confirmed.
- `POST /assets/uploads/{upload_id}/complete` verifies contiguous chunk order,
  every chunk SHA-256, the whole-file SHA-256 and the declared asset format.
  A new asset starts at version 1; an existing asset receives the next version
  number in a transaction. Prior immutable version blobs remain available.
- `DELETE /assets/uploads/{upload_id}` cancels the caller's session.

A chunk retry is idempotent when its bytes match the existing chunk. Reusing an
index with different bytes returns a conflict. An upload session cannot be
read, modified, completed or cancelled by another user.

## List and download immutable versions

- `GET /assets/{asset_id}/versions`
- `GET /assets/{asset_id}/versions/{version_id}/download`
- `POST /assets/{asset_id}/versions` creates an immutable snapshot of the
  current asset payload without changing the payload.

Version downloads set an ETag containing the stored SHA-256. The handler
recomputes the digest before returning bytes. Only the owner can create a
version; authenticated users can list/download versions for public assets, while
private asset versions remain restricted to the owner.

## Game dependencies

- `GET /games/{game_id}/assets`
- `PUT /games/{game_id}/assets` with `{"assets":[{"asset_id":42,"required":true}]}`
- `GET /games/{game_id}/assets/{asset_id}/download`

All three routes require authentication. Only the game owner can replace the
dependency list, and every attached development asset must be owned by that
game owner. Unpublished games are accessible here only by their owner. Published
games additionally apply the owner's game-visibility settings to authenticated
viewers. A private asset intentionally attached to a published game can be
retrieved through that game's dependency-download route, but not through its
standalone private-asset download route by another account.

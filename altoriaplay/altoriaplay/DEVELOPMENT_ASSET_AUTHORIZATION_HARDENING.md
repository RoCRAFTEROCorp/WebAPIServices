# Development asset and game dependency authorization hardening

## Scope

This change applies mandatory account authentication to the development asset,
asset-version, upload-session, game-dependency, and catalog-asset-download APIs.
A request without a valid `Authorization: Bearer <token>` is rejected by the
handler with HTTP 401. Feature-disabled routes can still return HTTP 503 from
the existing feature gate before the handler is reached.

## Access rules

- `GET /assets` requires login and returns public development assets plus the
  authenticated account's own private assets.
- Metadata reads, standalone downloads, and version listing/downloads require
  login. Public assets are readable by authenticated users; private assets are
  readable only by their owner.
- Upload creation, chunk transfer, status, completion, cancellation, metadata
  changes, deletion, and version creation require login and remain scoped to
  the authenticated owner.
- `PUT /games/{id}/assets` requires login, the caller must own the game, and
  every attached development asset must belong to that same account.
- `GET /games/{id}/assets` and dependency downloads require login. Unpublished
  games are restricted to their owner. Published games are subject to the
  owner's existing `games_visibility` setting. An attached private asset can
  be served through that published-game dependency route without becoming
  generally readable from `/assets/{id}/download`.
- `GET /catalog/{id}/asset` also requires login, including free published
  catalog items. Unpublished items remain creator-only; paid published items
  require inventory ownership unless the caller is the creator.

## Security details

The request identity comes only from the verified bearer token via
`requireAuth`; no owner ID supplied by the request is trusted. The permissive
optional-auth helper previously used by public asset read handlers was removed.
Asset deletion now checks ownership before looking up dependency counts, so a
non-owner cannot infer whether another account's asset is referenced by games.

## Tests added

`internal/handlers/assets_auth_test.go` covers anonymous rejection for asset
listing, creation, metadata, downloads, versions, upload sessions/chunks,
game dependency operations, and catalog asset downloads. It also checks that
asset listing includes public assets and the caller's private assets but never
another account's private assets; that authenticated viewers can fetch allowed
published-game dependencies; and that a non-owner cannot use delete to infer
another account's dependency state.

## Verification

All Go source files passed Go parser syntax checks and the modified files pass
`gofmt`. `go test ./...` could not run in this environment because the project
has no `go.sum` and the Go module proxy was unreachable, so dependencies could
not be downloaded. Run the tests in a network-enabled Go environment before
production deployment.

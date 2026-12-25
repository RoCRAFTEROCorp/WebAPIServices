# Catalog purchase -> inventory recovery (backend only)

## What was confirmed in the supplied source

- `PurchaseCatalogItem` writes an ownership row to `user_inventory`.
- `GetUserInventoryWithCategories` reads only from `user_inventory`.
- The purchase ledger separately records `kind='purchase'` with descriptions in the form
  `Catalog purchase #<catalog_item_id>`.
- The inventory endpoint returned the list directly as `data: [...]`; the updated
  response is an object containing `data.items`, `data.inventory`, `data.count`,
  and `data.user_id`.
- There was no authenticated `/users/me/inventory` alias; only the numeric
  `/users/{id}/inventory` route was registered.

The supplied source cannot reveal the live production database contents. The
backfill therefore recovers historical purchases only where a matching purchase
ledger entry exists.

## Changes

1. On startup, the store performs an idempotent backfill from exact catalog
   purchase ledger records (`Catalog purchase #<id>`) into `user_inventory`.
   The existing unique index on `(user_id, catalog_item_id)` prevents duplicates.
2. The purchase handler reads back the new `user_inventory` row inside the same
   transaction and returns both `catalog_item_id` and `inventory_id`. It only
   commits a purchase after ownership has been verified.
3. Inventory responses expose both `items` and `inventory` collection names,
   together with `count` and `user_id`.
4. Added `GET /altoriaplay-service/users/me/inventory`, which resolves the
   authenticated account and uses the same inventory logic as the numeric route.
5. Added regression tests for purchase -> self inventory, purchase -> another
   user's public inventory, inventory category filters, and historical purchase
   backfill.

No Godot source files are changed.

## Verification

- `gofmt` completed successfully for all modified Go files.
- `go test ./internal/config` passed.
- A SQLite smoke test of the backfill SQL confirmed that the ledger row is
  restored once and that repeating the migration does not create duplicates.
- The full Go handler/store tests could not be executed in this environment:
  the uploaded project has no `go.sum`, and network access to the Go module
  proxy is unavailable. Run `go mod tidy` and `go test ./...` in an environment
  with module-proxy access before deployment.

## Important limit on historical recovery

The migration can reconstruct only purchases that have a corresponding
`transactions` row with `kind='purchase'` and a description exactly matching
`Catalog purchase #<id>`. A purchase absent from both `user_inventory` and the
purchase ledger cannot be inferred safely from this codebase alone.

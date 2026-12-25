# Catalog ownership, avatar inventory, and asset parser repairs

## Catalog purchase and inventory

- Repeated purchases now return an idempotent success response (`already_owned: true`) with the existing `inventory_id`; they do not debit the buyer or pay the creator again.
- If an older release wrote the canonical `Catalog purchase #<id>` transaction but missed the `user_inventory` insert, the purchase endpoint restores the missing inventory row from that durable ledger record without charging again (`inventory_recovered: true`).
- New purchases continue to create the wallet debit, inventory row, purchase ledger entry, and creator payout in one SQL transaction.
- The avatar inventory accepts the platform's composite wearable types (`Accessories`, `ClassicClothing`, `Tops`, `Bottoms`, `Shoes`, and `Bundle`) in addition to individual wearable types.

## Godot client inventory lookup

- The avatar editor now uses the authenticated `/users/me/inventory` endpoint instead of constructing `/users/{id}/inventory` for the current account.
- The avatar response's `user_id` is used as the primary user ID for asset downloads, with the account payload and `/users/me` lookup as fallbacks.
- Inventory ownership takes precedence over creator status in catalog cards. A creator-owned item is no longer labelled as if that text were proof of inventory ownership; the card distinguishes “Creado por ti” from “Ya está en tu inventario”.
- Purchase responses with `already_owned: true` display a no-charge message and refresh the avatar editor.

## GLB / glTF 2.0

The Go validator now checks the GLB 2.0 container, chunk order/length/alignment, the embedded buffer, bufferView ranges/strides, accessor layouts and bounds, primitive attribute/index/material references, mesh/node/scene references, and node hierarchy cycles. Unknown extension chunks are safely skipped while the original uploaded GLB bytes are preserved. `glb` is now an accepted catalog asset type in the default configuration.

## ATPF / ATPM / ATML / ATXM

- ATPF now understands the Studio/Player `binary_assets` manifest, validates mesh vertex/index ranges, index values, finite vertex data, texture ranges and MIME signatures, material factors, unique asset IDs, and mesh/texture ownership references.
- The shared 4x4 transform remains canonical. An omitted transform is treated as identity by both the Go validator and the C++ Studio format reader; malformed supplied transforms remain rejected.
- ATPM, ATML, and ATXM retain their existing interoperable containers/envelope. Their model documents share bounded hierarchy, transform, and asset-manifest validation; binary-tail references are rejected in formats that do not carry a binary tail.
- The ATXM writer remains the existing `<altoria format="atxm" version="1"><payload>…</payload></altoria>` representation so existing Studio/Player readers remain compatible.

## Verification

Passed in this environment:

- `go test ./internal/formats`
- `go test ./internal/config`
- `g++ -std=c++20 -Wall -Wextra -Wpedantic -Istudio/src -c studio/src/formats/atpf.cpp`

Not run successfully in this environment:

- Full Go backend tests: the uploaded archive does not include `go.sum`, and network access to `proxy.golang.org` is unavailable, so external Go modules could not be downloaded.
- Godot C# build: the `dotnet` SDK is not installed in this environment.
- Full Studio CMake build: CMake attempted to fetch ENet from GitHub, but network access is unavailable. The modified C++ format translation unit compiled independently.

# Player catalog, inventory, avatar and group settings update

Implemented in `src/player/main.cpp` using the existing authenticated `PlatformClient::apiRequest` and catalog/avatar client methods.

## Player UI
- Catalog: list published items, show item metadata and Bricks price, confirm purchase through `POST /catalog/{id}/purchase`.
- Wallet: read `GET /economy/wallet` and show the current Bricks balance.
- Inventory: load the signed-in user's inventory through `GET /users/{id}/inventory`, show category/equipped metadata, and refresh after purchases/equipment changes.
- Avatar: load `GET /users/me/avatar`, equip owned wearable inventory items through `POST /users/me/avatar/items/{id}/wear`, remove worn items through `DELETE /users/me/avatar/items/{id}`, and update body colors through `PUT /users/me/avatar/body-colors`.
- Group settings: the existing Groups > Open / manage workflow exposes group profile/image settings (including multipart icon/cover uploads), join policy/member cap, role and permission management, membership moderation, ownership transfer and deletion through the documented group APIs.

## Backend contract notes
- Purchasing is only available for published items and is subject to server-side Bricks/economy checks.
- Only owned avatar-compatible inventory items can be worn; the server remains authoritative.
- The inventory endpoint requires the current user ID, obtained from the authenticated `/users/me` response.
- No backend source was changed.

## Verification
Source-level integration and route names were checked against `altoriaplay/README.md`, `internal/handlers/catalog.go`, `internal/handlers/avatar.go`, and the group handlers. A Windows Qt/MSVC build and live API test are still required; this environment does not provide the user's Qt 6.12.1 MSVC toolchain or running backend.

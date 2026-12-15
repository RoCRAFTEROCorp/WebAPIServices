# Player avatar category loading fix

## Root cause

The Go handler returns the standard API envelope:

```json
{"ok":true,"data":{"categories":[...]}}
```

The native Player previously called `jsonArrayFrom(doc)` without the `categories` field. That helper only returns arrays at the document root or the unwrapped `data` root when it is itself an array. Since `data` is an object containing `categories`, the Player silently received an empty array and left the category selector empty.

## Changes

- Read the response with `jsonArrayFrom(document, "categories")`, which correctly unwraps the API envelope and extracts `data.categories`.
- Keep the previous category selection when refreshing.
- Populate top-level categories and nested subcategories with display-name fallbacks.
- Show a useful message when the request fails, JSON is invalid, or the API returns no categories. The empty result message points to the avatar feature/configuration gate.
- Keep inventory refresh after successful category loading.

## Backend configuration

The route is registered behind the avatar feature gate. Confirm `altoriaplay.features.avatar` and `altoriaplay.avatar.enabled` are both enabled and that `altoriaplay.avatar.categories` contains entries in `config.json`.

## Verification

The change is in the native Qt Player source at `studio/src/player/main.cpp`, in `PlayerWindow::loadAvatarCategories()`. Qt GUI compilation requires the project's Qt6 development environment and must be run on the Windows/MSVC build machine if Qt6 is not installed in the current environment.

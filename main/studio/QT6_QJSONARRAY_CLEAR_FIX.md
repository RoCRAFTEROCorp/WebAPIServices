# AltoriaPlay — Qt 6.12 QJsonArray compile fix

## Error
MSVC reported C2039 at `src/player/main.cpp:1110`: `QJsonArray` has no member named `clear`.

## Correction
Replaced `chats_.clear()` with `chats_ = QJsonArray{};`. This resets the array to an empty value using the Qt-supported API while preserving the existing behavior: stale chat entries are cleared before loading the response.

## Scope
Only `altoriaplay/studio/src/player/main.cpp` was changed. No networking, matchmaking, physics, or serialization behavior was otherwise modified.

## Verification limits
The source change was inspected, but a Windows/MSVC build against the user's Qt 6.12.1 installation was not available in this environment. Rebuild on the Windows machine to confirm the Player target and reveal any subsequent compiler errors.

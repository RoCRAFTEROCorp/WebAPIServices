# AltoriaPlay Godot 4.8 — Player & Studio rewrite

This revision replaces the fragile Godot launcher/editor scripts with a smaller, explicit Godot-native implementation. The original Qt/C++ Studio and Player sources remain in `../studio`; they are not compiled into the Godot project.

## Open
Open `project.godot` in Godot 4.8. The default scene is the Player launcher. Studio opens from the Player after login.

## Backend
Default API: `http://127.0.0.1:8080`. Change it in the launcher. Authentication uses Bearer tokens. Presence sessions are started for Studio and can be extended for game sessions.

## Server
The dedicated server uses `ENetMultiplayerPeer` and the existing internal Go game-server registration endpoints. Supply `ALTORIAPLAY_GAME_SERVER_KEY` and `--game-id=ID`; optional args: `--port=7777`, `--max-players=32`, `--host=PUBLIC_HOST`, `--api=URL`.

## Scope and verification
The Player provides login/session restore, backend URL configuration, friends and game-list connectivity. Studio provides a basic 3D scene, hierarchy, inspector position editing, add/delete, undo/redo and JSON project save. This is a clean foundation, not feature parity with the full Qt Studio: publishing, full ATPF binary compatibility, Luau DataModel integration, asset browser, economy/social screens and authoritative physics replication remain to be ported.

Godot 4.8 executable was not available in the build environment; run `godot --headless --path . --editor --quit` to perform the definitive parser/import check.

# CoreGUI and CoreControls fixes — Player and Studio

This update is based on the `AltoriaPlay_CoreGUI_CoreControls_Player_Studio_Integration.zip` project.

## Player

- Tab and Escape are handled by window shortcuts; the Escape dialog also has its own Escape shortcut so it can be dismissed while focused.
- Losing focus releases movement input and exits mouse orbit, preventing a stuck movement/sprint state when opening panels or switching windows.
- The player list keeps existing rows between snapshots, stores peer IDs in `Qt::UserRole`, and no longer parses an ID out of its visible label. Empty and disconnected states have explicit placeholder rows.
- Local player names use the authenticated display name when available; remote players remain identified by server peer ID because the current dedicated-server snapshot contains no public display-name field.
- Reconnecting resets the network/session state, player list, health and prediction state, avoiding stale peers and health from a previous server.
- Local health prediction adopts the server's `max_health`; a positive authoritative snapshot can recover a locally dead controller even if a respawn notification was missed.
- Reset/respawn closes the Escape menu and applies the server acknowledgement. The dedicated server now includes the controller's actual current and maximum health in that acknowledgement.
- Backpack listing is filtered to tools under StarterPack, StarterGear, or the local Player's Backpack instead of showing every Tool in the document.

## Studio Playtest

- Removed a duplicated `StartupScript` declaration that could stop `altoria-studio` from compiling.
- Tab and Escape shortcuts now work from the Studio window while a Playtest is running; the viewport also releases held input when it loses focus.
- Core health tracks the local Player's character controller and its configured maximum health.
- Runtime avatar controllers spawn at the document's SpawnLocation. Respawn uses the same location and per-character ground height.
- Replacing the default runtime avatar with the signed-in avatar also removes the old controller/animation/ground state, preventing stale runtime controllers.
- Character body parts restore their original colors after respawn rather than remaining in the dead-state gray tint.
- The signed-in account name and ID (when returned by `/users/me`) are reflected in the LocalPlayer CoreGUI/list and Player properties.
- Playtest reset/respawn closes the Escape menu and restores viewport focus.

## Dedicated server

- Respawn/reset/report commands are accepted only on the Control channel.
- Report acknowledgements are sent only after the report line has been flushed successfully to `player_reports.log`.
- Respawn acknowledgements report the actual controller health and maximum health.

## Current limitations (not hidden by this update)

- Studio Playtest currently simulates one local player; its Report Player entry explains that there is no remote player to report in this local session.
- The dedicated server's player snapshots contain peer IDs, positions and health, not account display names. Remote entries therefore show `Player <peer-id>` until the protocol is extended to provide a safe display name.
- Player Backpack is currently a filtered listing of Tool/HopperBin instances. A full equip/activate/drop inventory system still needs runtime Tool execution and replication support.
- Player reports are retained in the dedicated server's local `player_reports.log`; this is not yet a global Go moderation/reporting service.
- The UI is built from Qt dock widgets and dialogs in the existing application architecture; this update fixes their behavior and lifecycle rather than replacing them with a new overlay renderer.

## Verification

- Source-level checks performed: C++ delimiter balance for the modified Player, Studio and dedicated-server files; checked the `StartupScript` declaration count; checked the added declarations/definitions and key data-flow paths.
- `clang++ -std=c++17 -fsyntax-only` passed for `src/server/dedicated_server.cpp` and `src/engine/character.cpp`.
- A real MSVC 2022 + Qt 6.12.1 build of the Qt Player/Studio translation units and a live dedicated-server test were not available in this environment. Run `BUILD-WINDOWS.bat` on the Windows build machine to complete compiler verification.

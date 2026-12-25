# CoreGUI / CoreControls implementation

## Player session
- CoreGUI dock displays the authenticated account's cached display name, server player ID, and the health value replicated in server snapshots.
- Backpack opens a list of Tool/HopperBin instances present in the loaded place document.
- Tab toggles the player list independently of the Escape menu; Escape opens the in-game menu.
- Escape menu exposes player list, in-game settings, CoreControls help, report player, reset character, respawn, and exit game.
- Reset/respawn are sent to the dedicated server as `reset_character` / `respawn`; the server resets only the requesting authenticated peer at the configured spawn.
- Reports validate that the target is another connected peer, cap the reason at 512 bytes, acknowledge the sender, and append a record to `player_reports.log` in the dedicated server working directory.

## Studio Playtest
- Playtest CoreGUI displays LocalPlayer, health, and a backpack list based on Tool/HopperBin instances in the local runtime document.
- Tab toggles the local player list without opening Escape; Escape opens Playtest menu.
- Playtest menu includes help, local display settings, reset character, report-player explanation, and stop playtest.
- Studio Playtest currently runs a single local player, so reporting a remote player is intentionally unavailable there; reports are available in multiplayer Player sessions.

## Protocol / limitations
- Dedicated-server state snapshots now include `health` and `max_health` per player.
- The current multiplayer protocol identifies remote participants by transient server peer ID; it does not yet include account display names in the state snapshot. The local authenticated user's display name is shown from the Player account cache.
- Player reports are retained by the dedicated server in its local log. This repository does not currently expose a Go moderation/report API, so reports are not yet visible in a platform-wide moderation dashboard.
- Backpack UI lists Tool/HopperBin instances in the place document; the current runtime does not yet implement a full interactive tool equip/use system.

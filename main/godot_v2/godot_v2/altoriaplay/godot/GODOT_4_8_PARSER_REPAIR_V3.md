# Godot 4.8 parser repair — v3

This repair is based on the newly uploaded `WebAPIServices-master (4)(2).zip`.

## Files updated

- `godot/autoload/platform.gd`
  - Rewrote the HTTP and presence helper with explicit types and straightforward control flow.
  - Kept the existing public API methods used by Player and Studio.
  - Replaced the ambiguous/dynamic JSON response handling with typed `Variant` parsing and helper methods.
  - Replaced the invalid `PackedByteArray.sha256_text()` call with `HashingContext` SHA-256 hashing.
- `godot/scripts/launcher.gd`
  - Replaced inline async lambdas with named signal handlers and bound `Callable` instances.
  - Replaced chained conditional expressions with explicit data-extraction helpers.
  - Parenthesized all `not (value is Type)` checks.
  - Added explicit types for values read from JSON dictionaries and scene loading.
- `studio_new/autoload/platform.gd`, `studio_new/autoload/game_net.gd`, and `studio_new/scripts/launcher.gd`
  - Synchronized with the repaired Godot project copies. This prevents a second project folder in the ZIP from retaining the older scripts and failing in the same way.

## Which project to open

Use this project as the primary Godot 4.8 project:

`altoriaplay/godot/project.godot`

The `altoriaplay/studio_new` directory is retained for compatibility, but its duplicate `platform.gd`, `game_net.gd`, and `launcher.gd` have also been updated.

## Verification

The archive was checked for integrity, script file presence, tabs/indentation consistency, unresolved `res://` script references, obsolete async lambdas in the launcher, and unparenthesized type-negation checks. This environment did not contain the Godot 4.8 executable, and network access did not permit downloading it, so a native Godot parser run could not be performed here.

After extraction, run from `altoriaplay/godot`:

```powershell
godot --headless --path . --editor --quit
```

Then capture the full first error from **Output > Debugger > Errors** if Godot still reports a parser problem. The first message includes the exact file and line needed for a targeted correction.

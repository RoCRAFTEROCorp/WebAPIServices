# AltoriaPlay Godot 4.8 — Parser Repair v3

Open `godot/project.godot` (not the repository root) in Godot 4.8.

The Player launcher and platform autoload were simplified and retyped to avoid ambiguous GDScript parsing. The duplicate `studio_new` scripts were synchronized as well so either included project folder has the same parser corrections.

For a headless parser/import check, open PowerShell in `altoriaplay/godot` and run:

```powershell
godot --headless --path . --editor --quit
```

See `godot/GODOT_4_8_PARSER_REPAIR_V3.md` for the file-level changes and verification limits.

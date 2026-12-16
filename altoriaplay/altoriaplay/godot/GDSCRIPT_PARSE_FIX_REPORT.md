# Godot GDScript Parse Fix — 16 December 2026

## Root cause

Several function parameters used `:=` for default values. In GDScript, `:=` is the inferred-type assignment operator for variable declarations; function parameters require `=`. These invalid signatures prevented autoload/preloaded scripts from loading and caused downstream errors in the launcher, Studio, and dedicated-server scene.

## Corrected declarations

- `autoload/platform.gd`: `request`, `start_presence`, `end_presence`, and `upload_asset_bytes`.
- `autoload/game_net.gd`: `accept_peer`.
- `autoload/format_codec.gd`: `_pack_container`, `_encode_checked`, `encode_atpf`, and `validate_document`.
- Matching affected declarations in `studio_new/autoload/platform.gd` and `studio_new/autoload/game_net.gd`.

Default arguments now use explicit types where appropriate, for example `authenticated: bool = true` and `game_id: int = 0`.

## Additional compatibility fixes

- `HTTPRequest.request()` now receives JSON text (`String`) rather than a `PackedByteArray`; binary endpoints continue to use `HTTPRequest.request_raw()`.
- Type-negation tests were parenthesized (`not (value is Dictionary)`) for unambiguous parsing.
- Studio transform axis indexing now uses a `match` helper and validates the axis before indexing.

## Static checks performed

- No remaining `:=` tokens in GDScript function signatures in either Godot project tree.
- Project autoload and scene script references were checked against files in the archive.
- The four scripts named in the reported errors and their dependent autoload/preload scripts were included in the repair.

## Runtime validation limitation

The Godot 4.8 executable is not installed in this build environment. The project still needs a local Godot 4.8 headless import/parser pass. Run the commands in `README_GODOT_PARSE_FIX.md` after extracting the archive.

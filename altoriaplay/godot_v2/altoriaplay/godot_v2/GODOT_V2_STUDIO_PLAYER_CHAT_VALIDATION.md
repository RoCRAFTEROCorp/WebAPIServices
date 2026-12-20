# Godot v2 chat validation, Studio and Player improvements

## Group chat creation

The chat form now rejects empty member lists, malformed/non-positive IDs and
more than 50 members before sending the request. It no longer silently drops
invalid values. The backend remains authoritative and verifies account existence,
platform restriction status and configured friendship requirements.

## Platform account restrictions

Administrators can use `PUT /altoriaplay-service/admin/users/{id}/restriction`
with `{"status":"active|suspended|banned","reason":"..."}`. Suspended and banned
accounts cannot be selected as group-chat participants or invited into a group
chat. The account restriction is stored in the `account_restrictions` table.

## Studio 3D improvements

The integrated editor adds capsule, cone and torus primitives, object focus,
transform reset, position snapping (0.1, 0.25, 0.5, 1 or 5 units), and retains
ATPF load/save, duplication, deletion, transform and material-color editing.
These are practical editor workflow improvements, not a claim of full Roblox
Studio feature parity: terrain sculpting, animation authoring, collaboration,
asset marketplace integration and a full Luau debugger remain separate work.

## Player improvements

The integrated Player adds camera recenter and zoom controls alongside its
existing game discovery, ATPF loading, connection state, CoreGui console and
movement controls.

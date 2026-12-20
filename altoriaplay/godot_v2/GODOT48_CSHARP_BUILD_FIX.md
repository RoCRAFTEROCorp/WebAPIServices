# Godot 4.8 C# build compatibility fixes

Fixed the compile errors reported by the Godot 4.8 / GodotSharp 4.8 export build:

- Mesh primitive-type checks now use the `ArrayMesh` API when the resource is an `ArrayMesh`, rather than calling a method unavailable on the `Mesh` base class.
- Ambient-occlusion texture access now uses Godot's dynamic property API (`Get` / `Set`) so the code does not depend on unavailable generated C# members. AO texture data remains imported/exported.
- The `Color` type in `AltoriaFormatJson` is fully qualified as `Godot.Color` to avoid collision with the helper method named `Color`.

Applied to both copies of the `godot_v2/Formats` source tree present in the archive. Existing Studio 3D camera fix is retained.

Validation performed: source-level checks for the reported identifiers and archive integrity. A Windows Godot 4.8 Mono publish was not available in this environment, so the final build must be confirmed on the user's machine.

# Godot Studio 3D camera initialization fix

The Studio 3D viewport created its camera and called `Node3D.LookAt()` while the SubViewport was still being assembled. `LookAt()` relies on the node global transform, which may not yet be propagated at that point.

The initialization now validates the requested camera position and uses `LookAtFromPosition()` with the explicit position and target. This avoids depending on an uninitialized global transform and guards against a zero-length view direction.

Changed file: `altoriaplay/godot_v2/godot_v2/Main.ThreeD.cs`.

This source-level fix has not been compiled or run in the user's Godot environment.

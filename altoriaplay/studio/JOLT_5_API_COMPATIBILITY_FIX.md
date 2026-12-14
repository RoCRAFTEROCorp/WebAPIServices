# Jolt 5.x API compatibility fix

## Error addressed

MSVC reported C2661 at `src/physics/jolt-backend.cpp` while constructing
`JPH::ObjectVsBroadPhaseLayerFilterTable`. The code passed three arguments,
but Jolt 5.x declares the constructor with four:

```cpp
ObjectVsBroadPhaseLayerFilterTable(
    const BroadPhaseLayerInterface &inBroadPhaseLayerInterface,
    uint inNumBroadPhaseLayers,
    const ObjectLayerPairFilter &inObjectLayerPairFilter,
    uint inNumObjectLayers);
```

## Change

The backend now creates and configures `ObjectLayerPairFilterTable` first,
then passes it to `ObjectVsBroadPhaseLayerFilterTable` along with the number
of broad-phase and object layers. This matches the upstream Jolt 5.x API.

## Validation

- Source inspection confirms the call uses the four-argument Jolt 5.x signature.
- The generic C++/headless build and CTest suite were run where available.
- This environment does not contain the user's Windows vcpkg Jolt headers or
  MSVC toolchain, so the real Jolt-enabled MSVC build must still be confirmed
  on the target machine.

Upstream API reference: https://jrouwe.github.io/JoltPhysicsDocs/5.7.0/class_object_vs_broad_phase_layer_filter_table.html

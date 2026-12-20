# AltoriaPlay shared asset import pipeline (Godot 4.8 .NET 10)

The `AltoriaPlay.Formats` namespace is the single import/export path for the Player, Studio 3D editor, avatar preview, and Studio asset publishing checks.

## Entry points

- `AltoriaAssetImportService.ImportFile(path)`: import a local file by extension/signature.
- `AltoriaAssetImportService.ImportBytes(bytes, fileName)`: import a downloaded/in-memory asset.
- `AltoriaAssetImportService.ImportReferenceAsync(reference, relativeTo, cancellationToken)`: resolve local, `res://`, `user://`, or HTTP(S) references and import them.
- `AltoriaAssetImportService.ImportDecoded(decoded)`: build a scene from a decoded Altoria document.

All successful imports return a `Node3D` scene root. The resulting hierarchy is ordinary Godot nodes and can be added to any `Node3D` parent.

## Format readers/writers

| Format | Reader | Writer | Content |
|---|---|---|---|
| GLB / glTF 2.0 | `AltoriaGLBImporter` | `AltoriaGLBImporter` | Godot's official glTF document importer/exporter. GLB is self-contained. Local `.gltf` files can resolve their neighboring files. Byte-only `.gltf` supports embedded data URIs; external relative files require the original directory. |
| ATPM | `AltoriaModelImporter` | `AltoriaModelExporter` | Altoria instance hierarchy, transforms, primitive nodes, embedded mesh assets and PBR material data. |
| ATML | `AltoriaModelImporter` | `AltoriaModelExporter` | Same model document represented by the binary ATML envelope. |
| ATXM | `AltoriaXMLImporter` | `AltoriaXMLImporter` / `AltoriaModelExporter` | Safe XML envelope with Base64 JSON payload. DTD processing and external XML resolvers are disabled. |
| ATPF | `AltoriaPlaceImporter` | `AltoriaPlaceImporter` | Complete place hierarchy with mesh and texture buffers in the ATPF binary tail. |

`AltoriaMaterialImporter` maps base color, metallic/roughness, normal, emissive and occlusion textures, alpha modes, double-sided rendering and vertex colors to `StandardMaterial3D`.

`AltoriaAssetResolver` handles path resolution, HTTP downloads, bounded reads, and temporary cache files. Relative paths cannot escape their declared root. A local `.gltf` resolves sibling resources from its original directory. A byte-only or remote `.gltf` must embed resources as `data:` URIs; relative sibling resources are not available after downloading a single blob and should be packaged as `.glb`. When Studio publishes a new `.gltf` asset, it imports the source file with its sibling resources and automatically repacks it as a self-contained `.glb`. Existing asset versions cannot silently change their format, so a `.gltf` version update with external dependencies is rejected with instructions to create a new asset.

## Embedded mesh payload for ATPM / ATML / ATXM

ATPM and ATML use the documented `ATPM` / `ATML` header (`magic + uint32 LE version + uint32 LE JSON length + JSON`). ATXM uses `<altoria format="atxm" version="1"><payload>BASE64(JSON)</payload></altoria>`.

To carry mesh buffers inside the JSON-only model envelopes without changing their outer container, Studio writes mesh records into `assets[]`:

```json
{
  "kind": "mesh",
  "id": "mesh_00000001",
  "mime_type": "application/vnd.altoria.mesh",
  "data_b64": "..."
}
```

The corresponding instance stores `properties.mesh_asset_ids`. The Base64 data is an `ATMS` v1 payload: 12-byte header (`ATMS`, uint32 LE version, uint32 LE metadata length), JSON metadata, then a binary tail. The tail begins with interleaved triangle vertices followed by encoded PNG texture payloads. Texture offsets are relative to the beginning of that tail.

Current ATMS vertex layouts are `P3F32`, `P3N3F32`, `P3UV2F32`, `P3N3UV2F32`, `P3C4F32`, `P3N3C4F32`, `P3UV2C4F32`, and `P3N3UV2C4F32`. Positions, normals, UVs and RGBA vertex colors are 32-bit floats. Triangle vertices are expanded in the payload, so ATMS stores no index buffer.

This ATMS payload is an internal mesh-asset encoding carried by `assets[]`; it is not a replacement for ATPM/ATML/ATXM files.

## Integration points

- `Main.Player.cs`: published ATPF scenes are decoded and built through `AltoriaAssetImportService`.
- `Main.ThreeD.cs`: import, preview and save operations use the same service/exporters. The scene editor provides hierarchy filtering, selection, primitive creation, groups, lights, cameras, transform and PBR editing, duplicate/delete, focus, grid snapping, orbit navigation, zoom, and ATPF/ATPM/ATML/ATXM/GLB export.
- `Main.Avatar.cs`: downloaded avatar catalog assets are detected and imported through the shared service.
- `Main.Studio.cs`: 3D upload candidates are run through the same importer before upload/publication.

## Current limitations

- The custom ATPM/ATML/ATXM/ATPF mesh payload represents triangle surfaces, static transforms, and PBR textures. It does not currently preserve skeletal skinning, bone weights, blend shapes, animation tracks, or physics bodies. Use GLB/glTF for rigged or animated assets.
- Non-triangle mesh surfaces are not exported by the custom Altoria mesh codecs.
- Byte-only `.gltf` imports can use embedded `data:` resources. External `.bin` / image URI references need the original `.gltf` file and its sibling resources; remote `.gltf` is rejected unless packaged as GLB.
- Texture encoding from a Godot texture exports PNG data. Imported PNG, JPEG and WebP textures are accepted.
- The custom formats currently preserve triangle meshes, static transforms and supported PBR textures. Skinning/bone weights, blend shapes, animation tracks, physics-body behavior, collision shapes and scripts are not serialized by ATPM/ATML/ATXM/ATPF; use GLB/glTF for skeletal or animated content.
- Godot runtime/build verification must be performed with the Godot 4.8 .NET editor and .NET 10 SDK on the target machine. The backend's Go format-package tests cover the corresponding ATPF/GLB validation, but they do not replace a Godot C# build or visual runtime test.

## Build and smoke-test

Godot maps packed arrays to normal .NET arrays in C# (`Vector3[]`, `Vector2[]`, `Color[]`, `int[]`, `byte[]`); the import/export code uses those managed array types at mesh and image API boundaries.

From `altoriaplay/godot_v2` with Godot 4.8 .NET and the .NET 10 SDK installed:

```powershell
dotnet build .\AltoriaPlayCSharp.csproj -c Debug
```

Then use the 3D Studio page to import a GLB, ATPM, ATML, ATXM and ATPF test asset, export each supported format, and reopen it in both the editor and Player preview. For rigged/animated assets use GLB.

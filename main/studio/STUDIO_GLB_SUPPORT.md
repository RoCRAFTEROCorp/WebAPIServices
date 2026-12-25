# glTF Binary (GLB) support in AltoriaPlay Studio

## Current workflow

Studio supports glTF 2.0 binary `.glb` files through **File → Import 3D Mesh**.
Imported geometry is stored in a `MeshPart` as the original GLB bytes (base64)
and parsed into the OpenGL viewport cache. **File → Export Selected as GLB**
exports the selected Part, MeshPart, or model subtree as one GLB scene. Ordinary
Parts are emitted as box meshes; supported MeshParts are parsed and merged with
their instance transforms.

The platform workflows are available from the Publish menu:

- **Upload Selected as Development Asset** can upload `.glb` with
  `asset_type=mesh` and `format=glb`. It uses the existing resumable chunk-upload
  protocol and SHA-256 integrity check.
- **Publish Selected Model** can create and publish a catalog `MeshPart` whose
  payload is a GLB 2.0 file.
- Catalog browsing and My Models recognize `meshpart`; GLB downloads are saved
  with a `.glb` extension and can be imported through File → Import 3D Mesh.
- The platform enforces a 50 MiB asset limit. Local Studio GLB import/export
  uses a 128 MiB limit. Upload/publish commands check the platform limit before
  starting a network request.

## Supported GLB data

- GLB container version 2 with one leading JSON chunk and an optional embedded
  BIN chunk; a single embedded buffer is supported.
- Triangle (`mode=4`) mesh primitives with indexed or sequential vertices.
- FLOAT `POSITION`, optional `NORMAL`, optional `TEXCOORD_0`, and unsigned
  8/16/32-bit scalar indices. Accessor and buffer-view bounds are checked.
- Scene node hierarchy and node matrix/translation/rotation/scale transforms.
- PBR material `baseColorFactor`, `metallicFactor`, and `roughnessFactor`.
- Export of geometry, indices, normals, UV0 and material factors. Export writes
  a compact one-node GLB scene with a material per primitive.

## Current limitations

This is geometry/material-factor interchange, not complete glTF authoring. The
current importer does not load external `.gltf` resources, multiple external
buffers, sparse accessors, non-triangle primitive modes, images or texture maps,
skins/joint weights, morph targets, or animation clips. GLB accessor POSITION
currently requires FLOAT VEC3. Import flattens supported scene-node transforms
into the resulting mesh. The exporter does not preserve the original node tree,
source extension payloads, texture images, skeletons or animations.

OBJ, STL and PLY import remain available; they are not replaced by GLB.

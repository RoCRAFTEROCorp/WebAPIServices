# AltoriaPlay – parser, avatar, Player and CoreGui improvements

This update addresses the serialization and rendering path between the Go platform API, the C++ dedicated game server, and the Qt/OpenGL Player.

## 1. File-format parser changes

The C++ format layer now exposes byte-buffer readers as well as file readers:

- `read_atpf_bytes` – ATPF place files, including their binary tail.
- `read_atpm_bytes` – ATPM model/item files.
- `read_atml_bytes` – ATML binary document files.
- `read_atxm_bytes` – ATXM XML envelope files.

The JSON parser accepts either `class` or `class_name`. Serialization retains untouched typed JSON properties (booleans, numbers, arrays and nested objects), while mutable string properties from the editor are applied as overrides. Float transforms are written with round-trip precision and the classic numeric locale.

ATXM parsing accepts either XML attribute order and either quote style, ignores legal whitespace in the Base64 payload, and rejects malformed Base64, unsupported root attributes, missing payload/root tags and trailing non-whitespace content. The Go backend also accepts the legacy `class_name` field (while emitting canonical `class`) and validates the logical instance hierarchy for ATPM, ATML and ATXM uploads instead of merely decoding their JSON/XML envelopes. Existing hierarchy validation remains active before C++ writing.

## 2. Public avatar asset delivery

The Go API now exposes:

`GET /altoriaplay-service/users/{user_id}/avatar/items/{item_id}/asset`

The handler only serves the binary asset when all of the following are true:

1. The item appears in that user's `user_avatar_items` table.
2. The user still owns the item in `user_inventory`.
3. The catalog item is published.
4. The asset is non-empty and within `formats.MaxAssetBytes`.

The response includes an ETag, a short public cache lifetime, `X-Content-Type-Options: nosniff`, an inline filename and the catalog asset type. It does not expose a user's general inventory.

## 3. Player avatar and model rendering

The Player now requests the authenticated user's appearance from `/users/me/avatar`. For remote users it requests `/users/{id}/avatar`, using the `account_user_id` carried in dedicated-server welcome/state messages. The platform account ID is deliberately kept separate from the transient network player ID.

The previous single blue placeholder cuboid has been replaced with a segmented R15-style procedural body. Head, torso, left/right arms and legs use the per-user `body_colors`. A basic gait animation helps distinguish moving players. Publicly equipped accessory assets are fetched through the restricted route above.

The model upload path also attempts to decode direct GLB/OBJ assets and model documents containing embedded GLB/OBJ bytes. Place `MeshPart` instances can resolve mesh data from `mesh_data_b64`, `mesh_b64`, `mesh_asset_id` or `mesh_id`, and are drawn using their actual mesh buffers when the embedded data is supported. A cube remains as a fallback for an unsupported or missing mesh.

## 4. CoreGui

The in-game HUD has been reorganized into a compact top bar with the player/session label, health bar, Backpack, Players and Chat controls. Keyboard shortcuts are `B` for Backpack, `Tab` for the player list and `Esc` for the in-game menu. The chat and player list are dockable side panels. Backpack opens a dedicated list dialog rather than a generic message box.

## 5. Verification

Verified in this environment:

- `go test ./internal/formats` – passed, including legacy `class_name` compatibility and strict ATPM/ATXM model validation.
- CMake headless build of the C++ core, dedicated server and test targets – passed.
- CTest – 4/4 tests passed: format round-trip, engine smoke, roadmap features and network protocol.

The Qt graphical Player target was not compiled here because Qt6 development libraries are not installed in this environment. The Go handler integration test was added, but `go test ./internal/handlers` cannot currently start because the uploaded project is missing `go.sum` entries for MySQL, PostgreSQL, SQLite and `golang.org/x/crypto` dependencies. These are environment/repository dependency limitations, not successful test results.

## 6. Rendering work completed in this update

The rendering path now includes the following implementations.

### 6.1 Custom body geometry and body-part replacement

The Player no longer depends exclusively on the procedural cuboid character. It can render a complete custom body mesh or replace individual body regions with uploaded meshes. The renderer recognizes these roles:

- `fullbody` / `body` – replace the complete procedural rig.
- `head`, `torso`, `leftarm`, `rightarm`, `leftleg`, `rightleg` – replace one body region.
- `layered_clothing` / clothing asset types – render after the body so the clothing is not hidden by it.
- Other asset types – render as accessories.

Roles can be supplied by an ATPF binary mesh manifest (`asset_role`), a GLB node `extras.altoriaRole` / `extras.role`, root `extras.altoria.role`, the catalog `asset_type`, or the item name. The procedural rig remains a fallback when a custom body part is unavailable.

### 6.2 GLB node hierarchy, skeletal skinning and animation

The GLB importer retains node hierarchy, local transforms, skin joints, inverse-bind matrices, per-vertex `JOINTS_0` / `WEIGHTS_0`, materials and animation tracks. Vertex data stays in mesh-local coordinates and the pose evaluator applies node transforms exactly once. Skinned primitives use the joint palette and inverse-bind matrices; normal vectors use inverse-transpose transforms so non-uniform bone scales do not corrupt lighting.

`STEP`, `LINEAR` and `CUBICSPLINE` animation interpolation are evaluated. Up to eight joint influences per vertex are imported and normalized from `JOINTS_0` / `WEIGHTS_0` and `JOINTS_1` / `WEIGHTS_1`; normalized unsigned-byte/unsigned-short or float weights are accepted according to glTF rules. The Player loops the available clip that best matches movement: clips named `walk`, `run`, `locomotion` or `move` are preferred while moving; `idle`, `stand`, `rest` or `breath` are preferred while stationary. If no matching name exists, the first clip with tracks is used. Remote avatars use their interpolated network movement state to select the locomotion clip.

### 6.3 Accessory attachment metadata

Accessories can provide an explicit attachment name and local translation, quaternion rotation and scale. ATPF manifests store these values in `attachment_name`, `attachment_translation`, `attachment_rotation` and `attachment_scale`. GLB can provide the equivalent metadata in node extras (`altoriaAttachment` / `attachment`, `attachmentTranslation`, `attachmentRotation`, `attachmentScale`) or root `extras.altoria`. The Player maps standard attachment names (hat, hair, face, back, front, shoulder, waist and grip) to the current R15-style rig anchors. If metadata is absent, it infers an anchor from the asset role/type/name; this fallback is intentionally less exact than an authored attachment.

### 6.4 Texture sampling and PBR material maps

The GLB and ATPF render paths upload and sample these material maps:

- Base color / albedo.
- Metallic-roughness (roughness from G, metallic from B).
- Tangent-space normal (using a derivative-based tangent basis).
- Ambient occlusion (R channel and strength).
- Emissive.

Base-color/emissive factors, metallic, roughness, normal scale, occlusion strength, alpha cutoff, alpha-mask and alpha-blend modes are applied. The OpenGL fragment shader uses a metallic-roughness GGX lighting approximation with a fixed key light and ambient term. Textures embedded in GLB must be in image formats supported by the installed Qt image plugins; PNG and JPEG are the safest choices. KTX2 is only sampled when the Qt runtime has a compatible image decoder; otherwise the material falls back to its numeric factors.

OBJ files continue to provide geometry and generated normals/UVs where available; this importer does not read OBJ/MTL image-material libraries. For textured/PBR models, use GLB.

### 6.5 Self-describing ATPF binary tail

The ATPF binary tail is now addressable through `binary_assets` references. A mesh reference identifies its `MeshPart` instance, vertex/index byte offsets and lengths, counts, stride, vertex layout, index format, material index, avatar role, PBR factors and attachment metadata. Supported vertex layouts are `P3F32`, `P3N3F32` and `P3N3UV2F32`; indices may be `U16` or `U32`. Texture references identify an owning mesh asset, material index, texture slot, MIME type and data range. The reader validates all ranges, counts, mesh ownership and index values before the Player consumes the tail.

For example, the supported mesh layouts are position-only (12-byte stride), position/normal (24-byte stride) and position/normal/UV (32-byte stride). Binary-tail geometry is currently rigid. To use a skeleton, animations or layered clothing, embed a self-contained skinned GLB as a normal ATPM/ATPF `Asset` and reference it from the `MeshPart` with `mesh_asset_id`; the Player can then reuse the GLB skeleton and animation pipeline.

### 6.6 Remaining rendering limits

The original limitations above have been addressed for the supported asset path, but this is not yet a full Roblox-equivalent avatar system. The following limits remain explicit:

1. **Layered clothing cages / wrap deformation:** clothing exported as a GLB skinned to the same avatar skeleton deforms through skeletal weights. Automatic Roblox-style `WrapLayer` / `WrapTarget` cage fitting and body-shape wrapping are not implemented. Unskinned clothing is placed as a static mesh and does not automatically conform to a different body shape.
2. **Morph targets and facial blend shapes:** glTF morph-target deformation and animation channels targeting `weights` are not evaluated yet. Facial expressions and shape-key-based fitting therefore need a future morph-target implementation.
3. **GPU deformation:** skinning and node-pose evaluation run on the CPU and upload a dynamic vertex buffer. Large characters or many animated avatars may need GPU skinning and pose caching for better performance.
4. **Advanced PBR:** lighting is a real-time metallic-roughness approximation, not a complete physically based renderer. Image-based lighting, environment probes, shadow maps, HDR pipelines, transmission, clearcoat and full glTF sampler controls are not implemented.
5. **External glTF resources:** the importer accepts self-contained GLB files with embedded buffers/images. Separate `.gltf` JSON files with external `.bin` or image URI resources are not supported.
6. **Raw ATPF skin data:** the binary-tail manifest currently describes rigid vertex layouts. Skinned geometry, joints, inverse-bind matrices and animation clips should be stored in an embedded GLB asset rather than raw tail vertices.

The Qt graphical Player target still needs to be built and visually tested on a machine with Qt 6 development libraries and an OpenGL 3.3 driver. The headless C++ tests verify parser, pose, skinning, animation, PBR metadata and ATPF manifest behavior, but they cannot replace a visual Windows Player test.

## 7. Verification after rendering changes

The headless CMake build succeeds, and CTest passes all four suites. The engine smoke suite now includes end-to-end GLB import tests for rigid node transforms, skinned bind pose and animation, body role metadata, PBR factors and embedded texture references, plus an inverse-transpose skin-normal check and an eight-influence blend regression. The ATPF format suite verifies round-trip preservation of binary geometry ranges, texture ownership, avatar roles, attachment transforms and PBR material metadata.

The graphical Qt Player has not been compiled in this environment because Qt 6 development libraries are not installed. Run a Qt-enabled build and inspect the same avatar in the Windows Player before treating the renderer as production-validated.

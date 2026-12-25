#nullable enable
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using Godot;

namespace AltoriaPlay.Formats;

/// <summary>Imports ATPM/ATXM/ATML documents into native Godot Node3D hierarchies.</summary>
public static class AltoriaModelImporter
{
    public static Node3D Import(byte[] raw, string fileName = "model.atpm")
    {
        var decoded = AltoriaFormatDecoder.Decode(raw, fileName);
        if (decoded.Format == "ATPF") throw new InvalidDataException("Use AltoriaPlaceImporter for ATPF place files.");
        return ImportDecoded(decoded, Path.GetFileNameWithoutExtension(fileName));
    }

    public static Node3D ImportDecoded(AltoriaDecodedDocument decoded, string name = "AltoriaModel") =>
        AltoriaSceneBuilder.Build(decoded.Document, decoded.BinaryTail, name);
}

/// <summary>Shared DataModel-to-Godot scene conversion for platform models and places.</summary>
internal static class AltoriaSceneBuilder
{
    private sealed class InstanceRecord
    {
        public JsonElement Json;
        public string Id = "";
        public string ParentId = "";
        public string Class = "";
        public string Name = "";
        public Node3D Node = null!;
    }

    public static Node3D Build(JsonElement document, byte[] binaryTail, string fallbackName)
    {
        if (document.ValueKind != JsonValueKind.Object)
            throw new InvalidDataException("Altoria document root must be a JSON object.");

        var scene = new Node3D { Name = SafeNodeName(AltoriaFormatJson.String(document, "name", fallbackName)) };
        var instances = FirstArray(document, "instances", "objects", "nodes");
        if (instances.ValueKind != JsonValueKind.Array)
            throw new InvalidDataException("Altoria document does not contain an instances array.");
        if (instances.GetArrayLength() > 100_000)
            throw new InvalidDataException("Altoria document contains too many instances.");

        var textureMap = DecodeTextures(document, binaryTail);
        var binaryAssets = AltoriaFormatJson.Get(document, "binary_assets");
        var meshesByInstance = BuildBinaryMeshes(binaryAssets, binaryTail, textureMap);
        var binaryMeshOwners = new HashSet<string>(meshesByInstance.Keys, StringComparer.Ordinal);
        var records = new List<InstanceRecord>(instances.GetArrayLength());
        var nodesById = new Dictionary<string, Node3D>(StringComparer.Ordinal);
        var recordsById = new Dictionary<string, InstanceRecord>(StringComparer.Ordinal);

        var index = 0;
        foreach (var item in instances.EnumerateArray())
        {
            index++;
            if (item.ValueKind != JsonValueKind.Object) continue;
            var className = AltoriaFormatJson.String(item, "class", AltoriaFormatJson.String(item, "class_name", "Part"));
            var name = AltoriaFormatJson.String(item, "name", $"Instance{index}");
            var id = AltoriaFormatJson.String(item, "id");
            var parentId = AltoriaFormatJson.String(item, "parent_id");
            var properties = AltoriaFormatJson.Get(item, "properties");
            var hasExternalGeometry = binaryMeshOwners.Contains(id) || HasEmbeddedMeshReference(properties);
            var node = CreateInstanceNode(className, name, properties, textureMap, hasExternalGeometry);
            ApplyTransform(node, item);
            var stableId = string.IsNullOrWhiteSpace(id) ? index.ToString(System.Globalization.CultureInfo.InvariantCulture) : id;
            node.SetMeta("LuauObjectId", "ATPF:" + stableId);
            node.SetMeta("LuauClassName", className);
            node.SetMeta("AtpfInstance", true);
            PreserveLuauProperties(node, properties);
            var record = new InstanceRecord { Json = item, Id = id, ParentId = parentId, Class = className, Name = name, Node = node };
            records.Add(record);
            if (!string.IsNullOrWhiteSpace(id))
            {
                if (nodesById.ContainsKey(id)) throw new InvalidDataException($"Duplicate Altoria instance id '{id}'.");
                nodesById.Add(id, node);
                recordsById.Add(id, record);
            }
        }

        ValidateHierarchy(records, nodesById, recordsById);

        // Attach nodes after all ids have been collected so documents can store parents in any order.
        foreach (var record in records)
        {
            Node3D parent = scene;
            if (!string.IsNullOrWhiteSpace(record.ParentId)) parent = nodesById[record.ParentId];
            parent.AddChild(record.Node);
        }

        // ATPF's mesh data is stored in the shared binary tail and referenced by instance_id.
        foreach (var pair in meshesByInstance)
        {
            if (!nodesById.TryGetValue(pair.Key, out var owner))
                throw new InvalidDataException($"Binary mesh references missing instance '{pair.Key}'.");
            foreach (var mesh in pair.Value) owner.AddChild(mesh);
        }

        // ATPM/ATML/ATXM store model payloads in assets[].data_b64. Each mesh instance
        // references its embedded mesh assets using properties.mesh_asset_ids.
        AttachEmbeddedMeshAssets(records, nodesById, document);
        return scene;
    }

    private static void ValidateHierarchy(
        List<InstanceRecord> records,
        Dictionary<string, Node3D> nodesById,
        Dictionary<string, InstanceRecord> recordsById)
    {
        foreach (var record in records)
        {
            if (string.IsNullOrWhiteSpace(record.ParentId)) continue;
            if (string.IsNullOrWhiteSpace(record.Id))
                throw new InvalidDataException($"Instance '{record.Name}' has a parent_id but no id.");
            if (!nodesById.ContainsKey(record.ParentId))
                throw new InvalidDataException($"Instance '{record.Name}' references missing parent '{record.ParentId}'.");
        }

        // Iterative cycle/depth check avoids recursive traversal on untrusted documents.
        var completed = new HashSet<string>(StringComparer.Ordinal);
        foreach (var record in records)
        {
            if (record.Id.Length == 0 || completed.Contains(record.Id)) continue;
            var path = new HashSet<string>(StringComparer.Ordinal);
            var current = record;
            var depth = 0;
            while (current.Id.Length > 0 && !completed.Contains(current.Id))
            {
                if (!path.Add(current.Id))
                    throw new InvalidDataException("Altoria document contains a parent cycle.");
                if (++depth > 1024)
                    throw new InvalidDataException("Altoria hierarchy exceeds the supported depth of 1024.");
                if (current.ParentId.Length == 0) break;
                current = recordsById[current.ParentId];
            }
            foreach (var id in path) completed.Add(id);
        }
    }

    private static void AttachEmbeddedMeshAssets(
        List<InstanceRecord> records,
        Dictionary<string, Node3D> nodesById,
        JsonElement document)
    {
        var assets = AltoriaFormatJson.Get(document, "assets");
        if (assets.ValueKind != JsonValueKind.Array) return;
        if (assets.GetArrayLength() > 10_000) throw new InvalidDataException("Altoria document contains too many assets.");

        var byId = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
        foreach (var asset in assets.EnumerateArray())
        {
            if (asset.ValueKind != JsonValueKind.Object || !string.Equals(AltoriaFormatJson.String(asset, "kind"), "mesh", StringComparison.OrdinalIgnoreCase)) continue;
            var id = AltoriaFormatJson.String(asset, "id");
            if (id.Length == 0) continue;
            if (!byId.TryAdd(id, asset)) throw new InvalidDataException($"Duplicate embedded mesh asset id '{id}'.");
        }

        foreach (var record in records)
        {
            var properties = AltoriaFormatJson.Get(record.Json, "properties");
            var refs = AltoriaFormatJson.Get(properties, "mesh_asset_ids");
            var assetIds = new List<string>();
            if (refs.ValueKind == JsonValueKind.Array)
            {
                foreach (var value in refs.EnumerateArray())
                    if (value.ValueKind == JsonValueKind.String && !string.IsNullOrWhiteSpace(value.GetString())) assetIds.Add(value.GetString()!);
            }
            else
            {
                var single = AltoriaFormatJson.String(properties, "mesh_asset_id", AltoriaFormatJson.String(properties, "asset_id"));
                if (single.Length > 0) assetIds.Add(single);
            }

            foreach (var assetId in assetIds)
            {
                if (!byId.TryGetValue(assetId, out var asset))
                    throw new InvalidDataException($"Instance '{record.Name}' references missing mesh asset '{assetId}'.");
                var encoded = AltoriaFormatJson.String(asset, "data_b64");
                if (encoded.Length == 0 || encoded.Length > 70 * 1024 * 1024)
                    throw new InvalidDataException($"Embedded mesh asset '{assetId}' is empty or too large.");
                byte[] bytes;
                try { bytes = Convert.FromBase64String(encoded); }
                catch (FormatException ex) { throw new InvalidDataException($"Embedded mesh asset '{assetId}' has invalid Base64 data.", ex); }
                if (bytes.Length == 0 || bytes.Length > AltoriaFormatDecoder.MaxModelBytes)
                    throw new InvalidDataException($"Embedded mesh asset '{assetId}' exceeds the 50 MiB asset limit.");

                var assetName = AltoriaFormatJson.String(asset, "name", assetId);
                Node3D imported;
                if (bytes.Length >= 4 && System.Text.Encoding.ASCII.GetString(bytes, 0, 4) == "ATMS")
                    imported = AltoriaMeshAssetCodec.Decode(bytes, assetName);
                else if (bytes.Length >= 4 && System.Text.Encoding.ASCII.GetString(bytes, 0, 4) == "glTF")
                    imported = AltoriaGLBImporter.ImportBytes(bytes, "embedded.glb");
                else
                    throw new InvalidDataException($"Embedded mesh asset '{assetId}' is neither ATMS nor GLB.");
                record.Node.AddChild(imported);
            }
        }
    }


    private static void PreserveLuauProperties(Node node, JsonElement properties)
    {
        if (properties.ValueKind != JsonValueKind.Object) return;
        foreach (var property in properties.EnumerateObject())
        {
            var propertyName = ToLuauPropertyName(property.Name);
            node.SetMeta("LuauPropertyJson_" + propertyName, property.Value.GetRawText());
            if (string.Equals(property.Name, "source", StringComparison.OrdinalIgnoreCase))
                node.SetMeta("LuauSource", property.Value.ValueKind == JsonValueKind.String ? property.Value.GetString() ?? "" : property.Value.ToString());
            if (string.Equals(property.Name, "attributes", StringComparison.OrdinalIgnoreCase) && property.Value.ValueKind == JsonValueKind.Object)
            {
                foreach (var attribute in property.Value.EnumerateObject())
                    node.SetMeta("LuauAttributeJson_" + attribute.Name, attribute.Value.GetRawText());
            }
        }
    }

    private static string ToLuauPropertyName(string value)
    {
        if (string.IsNullOrWhiteSpace(value)) return "Property";
        var parts = value.Split(new[] { '_', '-', ' ' }, StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length == 1)
            return char.ToUpperInvariant(value[0]) + value[1..];
        return string.Concat(parts.Select(part => char.ToUpperInvariant(part[0]) + part[1..]));
    }

    private static bool HasEmbeddedMeshReference(JsonElement properties)
    {
        var refs = AltoriaFormatJson.Get(properties, "mesh_asset_ids");
        if (refs.ValueKind == JsonValueKind.Array && refs.GetArrayLength() > 0) return true;
        return AltoriaFormatJson.String(properties, "mesh_asset_id", AltoriaFormatJson.String(properties, "asset_id")).Length > 0;
    }

    private static Node3D CreateInstanceNode(string className, string name, JsonElement properties, Dictionary<string, Dictionary<string, Texture2D>> textures, bool hasExternalGeometry)
    {
        var normalized = className.Trim().ToLowerInvariant();
        var safeName = SafeNodeName(name);
        // Mesh payloads are attached as child MeshInstance3D nodes below. Do not
        // create the fallback box primitive as well, otherwise every imported
        // model/place displays an unwanted box underneath its actual geometry.
        if (hasExternalGeometry && (normalized is "part" or "meshpart" or "meshinstance3d" or "meshpartprimitive"))
            return new Node3D { Name = safeName };
        if (normalized is "part" or "meshpart" or "meshinstance3d" or "meshpartprimitive")
        {
            var shape = AltoriaFormatJson.String(properties, "shape", AltoriaFormatJson.String(properties, "primitive", AltoriaFormatJson.String(properties, "type", "box")));
            var size = AltoriaFormatJson.Vector3(properties, "size", Vector3.One);
            var mesh = CreatePrimitive(shape, size);
            var materialSource = AltoriaFormatJson.Get(properties, "material");
            if (materialSource.ValueKind != JsonValueKind.Object) materialSource = properties;
            var material = AltoriaMaterialImporter.Create(materialSource);
            var node = new MeshInstance3D { Name = safeName, Mesh = mesh, MaterialOverride = material };
            node.CastShadow = AltoriaFormatJson.Boolean(properties, "cast_shadow", true) ? GeometryInstance3D.ShadowCastingSetting.On : GeometryInstance3D.ShadowCastingSetting.Off;
            return node;
        }

        if (normalized is "pointlight" or "omnilight" or "omnilight3d")
            return new OmniLight3D { Name = safeName, LightColor = AltoriaFormatJson.Color(properties, "color", Colors.White), LightEnergy = Mathf.Clamp(AltoriaFormatJson.Number(properties, "energy", 1f), 0f, 64f), OmniRange = Mathf.Clamp(AltoriaFormatJson.Number(properties, "range", 10f), 0.1f, 1000f) };
        if (normalized is "directionallight" or "directionallight3d")
            return new DirectionalLight3D { Name = safeName, LightColor = AltoriaFormatJson.Color(properties, "color", Colors.White), LightEnergy = Mathf.Clamp(AltoriaFormatJson.Number(properties, "energy", 1f), 0f, 64f) };
        if (normalized is "spotlight" or "spotlight3d")
            return new SpotLight3D { Name = safeName, LightColor = AltoriaFormatJson.Color(properties, "color", Colors.White), LightEnergy = Mathf.Clamp(AltoriaFormatJson.Number(properties, "energy", 1f), 0f, 64f), SpotRange = Mathf.Clamp(AltoriaFormatJson.Number(properties, "range", 10f), 0.1f, 1000f) };
        if (normalized is "camera" or "camera3d")
            return new Camera3D { Name = safeName, Fov = Mathf.Clamp(AltoriaFormatJson.Number(properties, "fov", 70f), 1f, 179f) };

        // Model, Folder, Workspace, scripts, attachments and future DataModel classes
        // remain real hierarchy nodes even when they have no direct visual representation.
        return new Node3D { Name = safeName };
    }

    private static Mesh CreatePrimitive(string shape, Vector3 size)
    {
        size = new Vector3(Mathf.Clamp(Mathf.Abs(size.X), 0.001f, 100000f), Mathf.Clamp(Mathf.Abs(size.Y), 0.001f, 100000f), Mathf.Clamp(Mathf.Abs(size.Z), 0.001f, 100000f));
        var key = (shape ?? "box").ToLowerInvariant();
        return key switch
        {
            "sphere" or "ball" => new SphereMesh { Radius = Math.Max(size.X, Math.Max(size.Y, size.Z)) * 0.5f, Height = size.Y, RadialSegments = 32, Rings = 16 },
            "cylinder" => new CylinderMesh { TopRadius = size.X * 0.5f, BottomRadius = size.X * 0.5f, Height = size.Y, RadialSegments = 32 },
            "cone" => new CylinderMesh { TopRadius = 0f, BottomRadius = size.X * 0.5f, Height = size.Y, RadialSegments = 32 },
            "capsule" => new CapsuleMesh { Radius = size.X * 0.5f, Height = Math.Max(size.Y, size.X), RadialSegments = 32, Rings = 16 },
            "plane" => new BoxMesh { Size = new Vector3(size.X, 0.02f, size.Z) },
            "torus" => new TorusMesh { InnerRadius = size.X * 0.3f, OuterRadius = size.X * 0.5f, Rings = 32, RingSegments = 16 },
            _ => new BoxMesh { Size = size }
        };
    }

    private static void ApplyTransform(Node3D node, JsonElement instance)
    {
        var transform = AltoriaFormatJson.Get(instance, "transform");
        if (transform.ValueKind == JsonValueKind.Array && transform.GetArrayLength() == 16)
        {
            var values = new float[16];
            var i = 0;
            foreach (var value in transform.EnumerateArray())
            {
                if (value.ValueKind != JsonValueKind.Number || !value.TryGetSingle(out values[i]) || !float.IsFinite(values[i]))
                    throw new InvalidDataException($"Instance '{node.Name}' contains an invalid transform.");
                i++;
            }
            var basis = new Basis(
                new Vector3(values[0], values[1], values[2]),
                new Vector3(values[4], values[5], values[6]),
                new Vector3(values[8], values[9], values[10]));
            node.Transform = new Transform3D(basis, new Vector3(values[12], values[13], values[14]));
            return;
        }

        node.Position = AltoriaFormatJson.Vector3(instance, "position", Vector3.Zero);
        node.RotationDegrees = AltoriaFormatJson.Vector3(instance, "rotation", AltoriaFormatJson.Vector3(instance, "rotation_degrees", Vector3.Zero));
        node.Scale = AltoriaFormatJson.Vector3(instance, "scale", Vector3.One);
    }

    private static Dictionary<string, Dictionary<string, Texture2D>> DecodeTextures(JsonElement document, byte[] tail)
    {
        var result = new Dictionary<string, Dictionary<string, Texture2D>>(StringComparer.Ordinal);
        var manifest = AltoriaFormatJson.Get(document, "binary_assets");
        if (manifest.ValueKind == JsonValueKind.Array)
        {
            foreach (var entry in manifest.EnumerateArray())
            {
                if (!string.Equals(AltoriaFormatJson.String(entry, "kind"), "texture", StringComparison.OrdinalIgnoreCase)) continue;
                var owner = AltoriaFormatJson.String(entry, "owner_asset_id");
                var slot = AltoriaFormatJson.String(entry, "texture_slot", "baseColor");
                if (owner.Length == 0 || !AltoriaFormatJson.TryULong(entry, "data_offset", out var offset) || !AltoriaFormatJson.TryULong(entry, "data_length", out var length)) continue;
                if (offset > (ulong)tail.Length || length == 0 || length > (ulong)tail.Length - offset || length > AltoriaFormatDecoder.MaxModelBytes) continue;
                var bytes = tail.AsSpan((int)offset, (int)length).ToArray();
                var texture = AltoriaMaterialImporter.DecodeTexture(bytes, AltoriaFormatJson.String(entry, "mime_type"));
                if (texture != null) AddTexture(result, owner, slot, texture);
            }
        }

        var assets = AltoriaFormatJson.Get(document, "assets");
        if (assets.ValueKind == JsonValueKind.Array)
        {
            foreach (var asset in assets.EnumerateArray())
            {
                var mimeType = AltoriaFormatJson.String(asset, "mime_type");
                if (!mimeType.StartsWith("image/", StringComparison.OrdinalIgnoreCase)) continue;
                var encoded = AltoriaFormatJson.String(asset, "data_b64");
                if (encoded.Length == 0 || encoded.Length > 70 * 1024 * 1024) continue;
                try
                {
                    var bytes = Convert.FromBase64String(encoded);
                    if (bytes.Length > AltoriaFormatDecoder.MaxModelBytes) continue;
                    var texture = AltoriaMaterialImporter.DecodeTexture(bytes, AltoriaFormatJson.String(asset, "mime_type"));
                    if (texture != null) AddTexture(result, AltoriaFormatJson.String(asset, "id"), AltoriaFormatJson.String(asset, "kind", "baseColor"), texture);
                }
                catch (FormatException) { }
            }
        }
        return result;
    }

    private static void AddTexture(Dictionary<string, Dictionary<string, Texture2D>> map, string owner, string slot, Texture2D texture)
    {
        if (!map.TryGetValue(owner, out var slots)) map[owner] = slots = new Dictionary<string, Texture2D>(StringComparer.OrdinalIgnoreCase);
        slots[slot] = texture;
    }

    private static Dictionary<string, List<MeshInstance3D>> BuildBinaryMeshes(JsonElement manifest, byte[] tail, Dictionary<string, Dictionary<string, Texture2D>> textures)
    {
        var result = new Dictionary<string, List<MeshInstance3D>>(StringComparer.Ordinal);
        if (manifest.ValueKind != JsonValueKind.Array) return result;
        var assetCount = 0;
        foreach (var entry in manifest.EnumerateArray())
        {
            if (++assetCount > 10_000) throw new InvalidDataException("ATPF contains too many binary asset references.");
            if (!string.Equals(AltoriaFormatJson.String(entry, "kind"), "mesh", StringComparison.OrdinalIgnoreCase)) continue;
            var instanceId = AltoriaFormatJson.String(entry, "instance_id");
            if (instanceId.Length == 0) continue;
            var mesh = BuildBinaryMesh(entry, tail, textures);
            if (mesh == null) continue;
            if (!result.TryGetValue(instanceId, out var items)) result[instanceId] = items = new List<MeshInstance3D>();
            items.Add(mesh);
        }
        return result;
    }

    private static MeshInstance3D? BuildBinaryMesh(JsonElement entry, byte[] tail, Dictionary<string, Dictionary<string, Texture2D>> textures)
    {
        var vertexFormat = AltoriaFormatJson.String(entry, "vertex_format", "P3N3UV2F32");
        var indexFormat = AltoriaFormatJson.String(entry, "index_format", "U32");
        var stride = AltoriaFormatJson.Integer(entry, "vertex_stride", vertexFormat switch
        {
            "P3F32" => 12, "P3N3F32" => 24, "P3N3UV2F32" => 32, "P3UV2F32" => 20,
            "P3C4F32" => 28, "P3N3C4F32" => 40, "P3UV2C4F32" => 36, "P3N3UV2C4F32" => 48,
            _ => 0
        });
        var vertexCount = AltoriaFormatJson.Integer(entry, "vertex_count", 0);
        var indexCount = AltoriaFormatJson.Integer(entry, "index_count", 0);
        if (vertexCount < 1 || vertexCount > 2_000_000 || indexCount < 3 || indexCount > 6_000_000 || indexCount % 3 != 0)
            throw new InvalidDataException("ATPF mesh vertex/index counts are invalid or exceed safety limits.");
        var indexSize = indexFormat == "U16" ? 2 : indexFormat == "U32" ? 4 : 0;
        var expectedStride = vertexFormat switch
        {
            "P3F32" => 12, "P3N3F32" => 24, "P3N3UV2F32" => 32, "P3UV2F32" => 20,
            "P3C4F32" => 28, "P3N3C4F32" => 40, "P3UV2C4F32" => 36, "P3N3UV2C4F32" => 48,
            _ => 0
        };
        if (indexSize == 0 || stride != expectedStride)
            throw new InvalidDataException("ATPF mesh uses an unsupported vertex or index format.");
        if (!AltoriaFormatJson.TryULong(entry, "vertex_offset", out var vertexOffset) || !AltoriaFormatJson.TryULong(entry, "vertex_length", out var vertexLength) ||
            !AltoriaFormatJson.TryULong(entry, "index_offset", out var indexOffset) || !AltoriaFormatJson.TryULong(entry, "index_length", out var indexLength))
            throw new InvalidDataException("ATPF mesh binary ranges are missing.");
        var expectedVertexBytes = checked((ulong)vertexCount * (uint)stride);
        var expectedIndexBytes = checked((ulong)indexCount * (uint)indexSize);
        if (vertexLength != expectedVertexBytes || indexLength != expectedIndexBytes || vertexOffset > (ulong)tail.Length || vertexLength > (ulong)tail.Length - vertexOffset || indexOffset > (ulong)tail.Length || indexLength > (ulong)tail.Length - indexOffset)
            throw new InvalidDataException("ATPF mesh binary ranges exceed the binary tail.");

        var surface = new SurfaceTool();
        surface.Begin(Mesh.PrimitiveType.Triangles);
        var hasNormals = vertexFormat.Contains("N3", StringComparison.Ordinal);
        var hasUv = vertexFormat.Contains("UV2", StringComparison.Ordinal);
        var hasColors = vertexFormat.Contains("C4", StringComparison.Ordinal);
        for (var i = 0; i < indexCount; i++)
        {
            var indexPosition = checked((int)(indexOffset + (ulong)i * (uint)indexSize));
            var vertex = indexSize == 2 ? ReadUInt16(tail, indexPosition) : checked((int)ReadUInt32(tail, indexPosition));
            if (vertex < 0 || vertex >= vertexCount) throw new InvalidDataException("ATPF mesh index points outside the vertex array.");
            var vertexPosition = checked((int)(vertexOffset + (ulong)vertex * (uint)stride));
            var position = new Vector3(ReadFloat(tail, vertexPosition), ReadFloat(tail, vertexPosition + 4), ReadFloat(tail, vertexPosition + 8));
            if (!IsFinite(position)) throw new InvalidDataException("ATPF mesh contains invalid vertex positions.");
            var cursor = vertexPosition + 12;
            if (hasNormals)
            {
                var normal = new Vector3(ReadFloat(tail, cursor), ReadFloat(tail, cursor + 4), ReadFloat(tail, cursor + 8));
                cursor += 12;
                if (!IsFinite(normal)) throw new InvalidDataException("ATPF mesh contains invalid normals.");
                surface.SetNormal(normal.LengthSquared() < 0.000001f ? Vector3.Up : normal.Normalized());
            }
            if (hasUv)
            {
                var uv = new Vector2(ReadFloat(tail, cursor), ReadFloat(tail, cursor + 4));
                cursor += 8;
                if (!float.IsFinite(uv.X) || !float.IsFinite(uv.Y)) throw new InvalidDataException("ATPF mesh contains invalid UV coordinates.");
                surface.SetUV(uv);
            }
            if (hasColors)
            {
                var color = new Color(ReadFloat(tail, cursor), ReadFloat(tail, cursor + 4), ReadFloat(tail, cursor + 8), ReadFloat(tail, cursor + 12));
                if (!float.IsFinite(color.R) || !float.IsFinite(color.G) || !float.IsFinite(color.B) || !float.IsFinite(color.A)) throw new InvalidDataException("ATPF mesh contains invalid vertex colors.");
                surface.SetColor(color);
            }
            surface.AddVertex(position);
        }
        if (!hasNormals) surface.GenerateNormals();

        var id = AltoriaFormatJson.String(entry, "id");
        IReadOnlyDictionary<string, Texture2D>? textureSlots = textures.TryGetValue(id, out var slots) ? slots : null;
        var material = AltoriaMaterialImporter.Create(entry, textureSlots);
        if (hasColors) material.VertexColorUseAsAlbedo = true;
        surface.SetMaterial(material);
        var mesh = surface.Commit();
        if (mesh == null || mesh.GetSurfaceCount() == 0) throw new InvalidDataException("ATPF mesh could not be generated.");

        var attachment = ReadAttachment(entry);
        return new MeshInstance3D
        {
            Name = SafeNodeName(AltoriaFormatJson.String(entry, "attachment_name", "MeshGeometry")),
            Mesh = mesh,
            Transform = attachment,
            MaterialOverride = material
        };
    }

    private static Transform3D ReadAttachment(JsonElement entry)
    {
        var translation = AltoriaFormatJson.Vector3(entry, "attachment_translation", Vector3.Zero);
        var rotation = AltoriaFormatJson.Get(entry, "attachment_rotation");
        var scale = AltoriaFormatJson.Vector3(entry, "attachment_scale", Vector3.One);
        var basis = Basis.Identity;
        if (rotation.ValueKind == JsonValueKind.Array && rotation.GetArrayLength() >= 4)
        {
            var q = new Quaternion(
                AltoriaFormatJson.Read(rotation[0], 0), AltoriaFormatJson.Read(rotation[1], 0),
                AltoriaFormatJson.Read(rotation[2], 0), AltoriaFormatJson.Read(rotation[3], 1));
            if (q.LengthSquared() > 0.000001f) basis = new Basis(q.Normalized());
        }
        basis = basis.Scaled(scale);
        return new Transform3D(basis, translation);
    }

    private static JsonElement FirstArray(JsonElement doc, params string[] names)
    {
        foreach (var name in names)
        {
            var value = AltoriaFormatJson.Get(doc, name);
            if (value.ValueKind == JsonValueKind.Array) return value;
        }
        return default;
    }

    private static string SafeNodeName(string value)
    {
        var name = string.IsNullOrWhiteSpace(value) ? "AltoriaNode" : value.Trim();
        if (name.Length > 128) name = name[..128];
        return name.Replace("/", "_").Replace(":", "_");
    }

    private static int ReadUInt16(byte[] bytes, int offset) => bytes[offset] | bytes[offset + 1] << 8;
    private static uint ReadUInt32(byte[] bytes, int offset) => (uint)(bytes[offset] | bytes[offset + 1] << 8 | bytes[offset + 2] << 16 | bytes[offset + 3] << 24);
    private static float ReadFloat(byte[] bytes, int offset) => BitConverter.Int32BitsToSingle(unchecked((int)ReadUInt32(bytes, offset)));
    private static bool IsFinite(Vector3 value) => float.IsFinite(value.X) && float.IsFinite(value.Y) && float.IsFinite(value.Z);
}

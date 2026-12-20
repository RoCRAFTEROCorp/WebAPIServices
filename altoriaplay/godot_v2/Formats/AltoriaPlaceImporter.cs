#nullable enable
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using Godot;

namespace AltoriaPlay.Formats;

/// <summary>ATPF place loader and scene exporter for the common Altoria DataModel.</summary>
public static class AltoriaPlaceImporter
{
    public static Node3D Import(byte[] raw, string fileName = "place.atpf")
    {
        var decoded = AltoriaFormatDecoder.DecodeAtpf(raw);
        return ImportDecoded(decoded, Path.GetFileNameWithoutExtension(fileName));
    }

    public static Node3D ImportDecoded(AltoriaDecodedDocument decoded, string name = "AltoriaPlace") =>
        AltoriaSceneBuilder.Build(decoded.Document, decoded.BinaryTail, name);

    /// <summary>Exports a Godot scene as ATPF v1 with mesh buffers and PBR metadata in binary_assets.</summary>
    public static byte[] Export(Node3D root, string documentName)
    {
        if (root == null) throw new ArgumentNullException(nameof(root));
        var instances = new List<object>();
        var binaryAssets = new List<object>();
        using var tail = new MemoryStream();
        using var writer = new BinaryWriter(tail, Encoding.UTF8, leaveOpen: true);
        var ids = new Dictionary<Node, string>();
        var serial = 0;

        void Visit(Node node, string parentId)
        {
            if (node is not Node3D node3D) return;
            var nodeName = node.Name.ToString();
            if (nodeName is "Ground" or "KeyLight" or "AltoriaPlayerCamera" or "Studio3DEditorCamera" or "Studio3DClientCamera") return;
            var id = "node_" + (++serial).ToString("D6");
            ids[node] = id;
            var isMesh = node3D is MeshInstance3D;
            var className = node3D switch
            {
                MeshInstance3D => "MeshPart",
                OmniLight3D => "PointLight",
                DirectionalLight3D => "DirectionalLight",
                SpotLight3D => "SpotLight",
                Camera3D => "Camera",
                _ => "Model"
            };
            var properties = new Dictionary<string, object?>();
            if (node3D is MeshInstance3D meshInstance)
            {
                properties["cast_shadow"] = meshInstance.CastShadow != GeometryInstance3D.ShadowCastingSetting.Off;
                ExportMeshSurfaces(meshInstance, id, writer, tail, binaryAssets);
            }
            else if (node3D is OmniLight3D omni)
            {
                properties["color"] = new[] { omni.LightColor.R, omni.LightColor.G, omni.LightColor.B, omni.LightColor.A };
                properties["energy"] = omni.LightEnergy;
                properties["range"] = omni.OmniRange;
            }
            else if (node3D is DirectionalLight3D directional)
            {
                properties["color"] = new[] { directional.LightColor.R, directional.LightColor.G, directional.LightColor.B, directional.LightColor.A };
                properties["energy"] = directional.LightEnergy;
            }
            else if (node3D is SpotLight3D spot)
            {
                properties["color"] = new[] { spot.LightColor.R, spot.LightColor.G, spot.LightColor.B, spot.LightColor.A };
                properties["energy"] = spot.LightEnergy;
                properties["range"] = spot.SpotRange;
            }
            else if (node3D is Camera3D camera) properties["fov"] = camera.Fov;

            var transform = node3D.Transform;
            var basis = transform.Basis;
            var origin = transform.Origin;
            instances.Add(new Dictionary<string, object?>
            {
                ["id"] = id,
                ["parent_id"] = parentId,
                ["class"] = className,
                ["name"] = nodeName.Length > 128 ? nodeName[..128] : nodeName,
                ["transform"] = new[]
                {
                    (double)basis.X.X, basis.X.Y, basis.X.Z, 0d,
                    basis.Y.X, basis.Y.Y, basis.Y.Z, 0d,
                    basis.Z.X, basis.Z.Y, basis.Z.Z, 0d,
                    (double)origin.X, origin.Y, origin.Z, 1d
                },
                ["properties"] = properties
            });

            foreach (Node child in node3D.GetChildren()) Visit(child, id);
        }

        foreach (Node child in root.GetChildren()) Visit(child, "");
        var document = new Dictionary<string, object?>
        {
            ["name"] = string.IsNullOrWhiteSpace(documentName) ? "AltoriaPlace" : documentName,
            ["engine_version"] = "4.8",
            ["instances"] = instances,
            ["assets"] = Array.Empty<object>(),
            ["binary_assets"] = binaryAssets
        };
        if (tail.Length > AltoriaFormatDecoder.MaxPlaceBytes - 1024)
            throw new InvalidDataException("Exported scene exceeds the ATPF 200 MiB limit.");
        return global::AltoriaPlay.AtpfCodec.Encode(document, tail.ToArray(), global::AltoriaPlay.AtpfCodec.MaxPlaceBytes);
    }

    private static void ExportMeshSurfaces(MeshInstance3D instance, string instanceId, BinaryWriter writer, MemoryStream tail, List<object> manifest)
    {
        var mesh = instance.Mesh;
        if (mesh == null) return;
        for (var surfaceIndex = 0; surfaceIndex < mesh.GetSurfaceCount(); surfaceIndex++)
        {
            if (mesh.SurfaceGetPrimitiveType(surfaceIndex) != Mesh.PrimitiveType.Triangles)
                throw new InvalidDataException("ATPF can only export triangle mesh surfaces. Convert line/point surfaces to triangles first.");
            var arrays = mesh.SurfaceGetArrays(surfaceIndex);
            if (arrays.Count <= (int)Mesh.ArrayType.Vertex) continue;
            var vertices = arrays[(int)Mesh.ArrayType.Vertex].AsVector3Array();
            if (vertices.Length < 3) continue;
            var normals = arrays.Count > (int)Mesh.ArrayType.Normal ? arrays[(int)Mesh.ArrayType.Normal].AsVector3Array() : Array.Empty<Vector3>();
            var uv = arrays.Count > (int)Mesh.ArrayType.TexUV ? arrays[(int)Mesh.ArrayType.TexUV].AsVector2Array() : Array.Empty<Vector2>();
            var colors = arrays.Count > (int)Mesh.ArrayType.Color ? arrays[(int)Mesh.ArrayType.Color].AsColorArray() : Array.Empty<Color>();
            var indices = arrays.Count > (int)Mesh.ArrayType.Index ? arrays[(int)Mesh.ArrayType.Index].AsInt32Array() : Array.Empty<int>();
            if (indices.Length == 0)
            {
                if (vertices.Length % 3 != 0) continue;
                indices = new int[vertices.Length];
                for (var i = 0; i < vertices.Length; i++) indices[i] = i;
            }
            if (indices.Length == 0 || indices.Length % 3 != 0 || indices.Length > 6_000_000) continue;
            var hasNormals = normals.Length == vertices.Length;
            var hasUv = uv.Length == vertices.Length;
            var hasColors = colors.Length == vertices.Length;
            var vertexFormat = (hasNormals, hasUv, hasColors) switch
            {
                (true, true, true) => "P3N3UV2C4F32",
                (true, true, false) => "P3N3UV2F32",
                (true, false, true) => "P3N3C4F32",
                (false, true, true) => "P3UV2C4F32",
                (false, false, true) => "P3C4F32",
                (true, false, false) => "P3N3F32",
                (false, true, false) => "P3UV2F32",
                _ => "P3F32"
            };
            var stride = 12 + (hasNormals ? 12 : 0) + (hasUv ? 8 : 0) + (hasColors ? 16 : 0);
            var vertexOffset = (ulong)tail.Position;
            for (var vertexIndex = 0; vertexIndex < vertices.Length; vertexIndex++)
            {
                var vertex = vertices[vertexIndex];
                WriteFinite(writer, vertex.X); WriteFinite(writer, vertex.Y); WriteFinite(writer, vertex.Z);
                if (hasNormals)
                {
                    var normal = normals[vertexIndex];
                    WriteFinite(writer, normal.X); WriteFinite(writer, normal.Y); WriteFinite(writer, normal.Z);
                }
                if (hasUv)
                {
                    var texCoord = uv[vertexIndex];
                    WriteFinite(writer, texCoord.X); WriteFinite(writer, texCoord.Y);
                }
                if (hasColors)
                {
                    var color = colors[vertexIndex];
                    WriteFinite(writer, Mathf.Clamp(color.R, 0f, 1f));
                    WriteFinite(writer, Mathf.Clamp(color.G, 0f, 1f));
                    WriteFinite(writer, Mathf.Clamp(color.B, 0f, 1f));
                    WriteFinite(writer, Mathf.Clamp(color.A, 0f, 1f));
                }
            }
            var vertexLength = (ulong)tail.Position - vertexOffset;
            var indexOffset = (ulong)tail.Position;
            var use16Bit = vertices.Length <= ushort.MaxValue;
            foreach (var index in indices)
            {
                if (index < 0 || index >= vertices.Length) throw new InvalidDataException("Mesh contains an invalid vertex index.");
                if (use16Bit) writer.Write((ushort)index); else writer.Write((uint)index);
            }
            var indexLength = (ulong)tail.Position - indexOffset;
            var meshAssetId = "mesh_" + Guid.NewGuid().ToString("N");
            var material = instance.GetSurfaceOverrideMaterial(surfaceIndex) as StandardMaterial3D ?? mesh.SurfaceGetMaterial(surfaceIndex) as StandardMaterial3D;
            material ??= new StandardMaterial3D();
            var baseColor = new Color(
                Mathf.Clamp(material.AlbedoColor.R, 0f, 1f),
                Mathf.Clamp(material.AlbedoColor.G, 0f, 1f),
                Mathf.Clamp(material.AlbedoColor.B, 0f, 1f),
                Mathf.Clamp(material.AlbedoColor.A, 0f, 1f));
            var emissive = new Color(
                Mathf.Clamp(material.Emission.R, 0f, 1f),
                Mathf.Clamp(material.Emission.G, 0f, 1f),
                Mathf.Clamp(material.Emission.B, 0f, 1f));
            var alphaMode = material.Transparency == BaseMaterial3D.TransparencyEnum.Alpha ? "BLEND" : material.Transparency == BaseMaterial3D.TransparencyEnum.AlphaScissor ? "MASK" : "OPAQUE";
            manifest.Add(new Dictionary<string, object?>
            {
                ["id"] = meshAssetId, ["kind"] = "mesh", ["instance_id"] = instanceId,
                ["vertex_format"] = vertexFormat, ["index_format"] = use16Bit ? "U16" : "U32",
                ["vertex_offset"] = vertexOffset, ["vertex_length"] = vertexLength,
                ["index_offset"] = indexOffset, ["index_length"] = indexLength,
                ["vertex_count"] = vertices.Length, ["vertex_stride"] = stride,
                ["index_count"] = indices.Length, ["material_index"] = surfaceIndex,
                ["base_color"] = new[] { baseColor.R, baseColor.G, baseColor.B, baseColor.A },
                ["emissive"] = new[] { emissive.R, emissive.G, emissive.B },
                ["metallic"] = Mathf.Clamp(material.Metallic, 0f, 1f), ["roughness"] = Mathf.Clamp(material.Roughness, 0.04f, 1f),
                ["alpha_cutoff"] = Mathf.Clamp(material.AlphaScissorThreshold, 0f, 1f), ["normal_scale"] = Mathf.Clamp(material.NormalScale, 0f, 8f),
                ["occlusion_strength"] = 1f, ["alpha_mode"] = alphaMode, ["double_sided"] = material.CullMode == BaseMaterial3D.CullModeEnum.Disabled,
                ["attachment_translation"] = new[] { 0f, 0f, 0f }, ["attachment_rotation"] = new[] { 0f, 0f, 0f, 1f }, ["attachment_scale"] = new[] { 1f, 1f, 1f },
                ["attachment_name"] = instance.Name.ToString() + "_Surface" + surfaceIndex
            });
            ExportTexture(material.AlbedoTexture, meshAssetId, "baseColor", writer, tail, manifest);
            ExportTexture(material.MetallicTexture, meshAssetId, "metallicRoughness", writer, tail, manifest);
            ExportTexture(material.NormalTexture, meshAssetId, "normal", writer, tail, manifest);
            ExportTexture(material.EmissionTexture, meshAssetId, "emissive", writer, tail, manifest);
            ExportTexture(material.AoTexture, meshAssetId, "occlusion", writer, tail, manifest);
        }
    }

    private static void ExportTexture(Texture2D? texture, string ownerId, string slot, BinaryWriter writer, MemoryStream tail, List<object> manifest)
    {
        var bytes = AltoriaMaterialImporter.EncodeTexture(texture);
        if (bytes == null || bytes.Length == 0 || bytes.Length > AltoriaFormatDecoder.MaxModelBytes) return;
        var offset = (ulong)tail.Position;
        writer.Write(bytes);
        var length = (ulong)tail.Position - offset;
        manifest.Add(new Dictionary<string, object?>
        {
            ["id"] = "texture_" + Guid.NewGuid().ToString("N"), ["kind"] = "texture", ["owner_asset_id"] = ownerId,
            ["texture_slot"] = slot, ["mime_type"] = "image/png", ["data_offset"] = offset, ["data_length"] = length
        });
    }

    private static void WriteFinite(BinaryWriter writer, float value)
    {
        if (!float.IsFinite(value) || Math.Abs(value) > 1e7f) throw new InvalidDataException("Mesh contains a non-finite or out-of-range component.");
        writer.Write(value);
    }
}

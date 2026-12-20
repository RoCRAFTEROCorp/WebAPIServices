#nullable enable
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Text.Json;
using Godot;

namespace AltoriaPlay.Formats;

/// <summary>
/// Versioned, renderer-neutral mesh payload used inside the ATPM/ATML/ATXM
/// assets[] collection. ATPF keeps using its native binary_assets tail.
/// </summary>
public static class AltoriaMeshAssetCodec
{
    public const uint Version = 1;
    private const int HeaderSize = 12;
    private const int MaxAssetBytes = AltoriaFormatDecoder.MaxModelBytes;

    /// <summary>
    /// Checks the primitive type using the API available on the concrete Godot mesh type.
    /// SurfaceGetPrimitiveType is exposed by ArrayMesh, not by the Mesh base class.
    /// Godot's built-in PrimitiveMesh resources generate triangle surfaces, except PointMesh.
    /// Unknown custom Mesh implementations are rejected rather than guessed.
    /// </summary>
    public static bool IsTriangleSurface(Mesh mesh, int surfaceIndex)
    {
        if (mesh == null) throw new ArgumentNullException(nameof(mesh));
        if (surfaceIndex < 0 || surfaceIndex >= mesh.GetSurfaceCount())
            throw new ArgumentOutOfRangeException(nameof(surfaceIndex));

        if (mesh is ArrayMesh arrayMesh)
            return arrayMesh.SurfaceGetPrimitiveType(surfaceIndex) == Mesh.PrimitiveType.Triangles;

        if (mesh is PointMesh) return false;
        return mesh is PrimitiveMesh;
    }

    public static byte[] EncodeSurface(MeshInstance3D instance, int surfaceIndex)
    {
        var mesh = instance.Mesh ?? throw new InvalidDataException("MeshInstance3D has no mesh resource.");
        if (surfaceIndex < 0 || surfaceIndex >= mesh.GetSurfaceCount()) throw new ArgumentOutOfRangeException(nameof(surfaceIndex));
        if (!IsTriangleSurface(mesh, surfaceIndex))
            throw new InvalidDataException("Only triangle surfaces can be encoded as Altoria mesh assets.");

        var arrays = mesh.SurfaceGetArrays(surfaceIndex);
        var vertices = arrays[(int)Mesh.ArrayType.Vertex].AsVector3Array();
        var normals = arrays[(int)Mesh.ArrayType.Normal].AsVector3Array();
        var uv = arrays[(int)Mesh.ArrayType.TexUV].AsVector2Array();
        var colors = arrays[(int)Mesh.ArrayType.Color].AsColorArray();
        var indices = arrays[(int)Mesh.ArrayType.Index].AsInt32Array();
        if (vertices.Length < 3 || vertices.Length > 2_000_000) throw new InvalidDataException("Mesh vertex count is outside supported limits.");
        if (indices.Length == 0)
        {
            if (vertices.Length % 3 != 0) throw new InvalidDataException("Non-indexed triangle surface has an incomplete triangle.");
            indices = new int[vertices.Length];
            for (var i = 0; i < indices.Length; i++) indices[i] = i;
        }
        if (indices.Length < 3 || indices.Length > 6_000_000 || indices.Length % 3 != 0)
            throw new InvalidDataException("Mesh index count is outside supported triangle limits.");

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
        var stride = (hasNormals ? 12 : 0) + (hasUv ? 8 : 0) + (hasColors ? 16 : 0) + 12;
        using var tail = new MemoryStream();
        using var writer = new BinaryWriter(tail, Encoding.UTF8, leaveOpen: true);

        // The format stores expanded triangle vertices. This makes the payload
        // deterministic and avoids requiring a second index remapping pass.
        foreach (var index in indices)
        {
            if (index < 0 || index >= vertices.Length) throw new InvalidDataException("Mesh index is outside the vertex array.");
            var vertex = vertices[index];
            WriteFinite(writer, vertex.X); WriteFinite(writer, vertex.Y); WriteFinite(writer, vertex.Z);
            if (hasNormals)
            {
                var normal = normals[index];
                WriteFinite(writer, normal.X); WriteFinite(writer, normal.Y); WriteFinite(writer, normal.Z);
            }
            if (hasUv)
            {
                WriteFinite(writer, uv[index].X); WriteFinite(writer, uv[index].Y);
            }
            if (hasColors)
            {
                var color = colors[index];
                WriteFinite(writer, Mathf.Clamp(color.R, 0f, 1f));
                WriteFinite(writer, Mathf.Clamp(color.G, 0f, 1f));
                WriteFinite(writer, Mathf.Clamp(color.B, 0f, 1f));
                WriteFinite(writer, Mathf.Clamp(color.A, 0f, 1f));
            }
        }

        var material = instance.GetSurfaceOverrideMaterial(surfaceIndex) as StandardMaterial3D
            ?? mesh.SurfaceGetMaterial(surfaceIndex) as StandardMaterial3D
            ?? new StandardMaterial3D();
        var textures = new Dictionary<string, object?>(StringComparer.OrdinalIgnoreCase);
        AddTexture("baseColor", material.AlbedoTexture, textures, writer, tail);
        AddTexture("metallicRoughness", material.MetallicTexture ?? material.RoughnessTexture, textures, writer, tail);
        AddTexture("normal", material.NormalTexture, textures, writer, tail);
        AddTexture("emissive", material.EmissionTexture, textures, writer, tail);
        AddTexture("occlusion", material.AOTexture, textures, writer, tail);

        var metadata = new Dictionary<string, object?>
        {
            ["format"] = "ATMS",
            ["version"] = Version,
            ["vertex_format"] = vertexFormat,
            ["vertex_stride"] = stride,
            ["vertex_count"] = indices.Length,
            ["index_format"] = "NONE",
            ["index_count"] = 0,
            ["material"] = new Dictionary<string, object?>
            {
                ["base_color"] = new[] { Mathf.Clamp(material.AlbedoColor.R, 0f, 1f), Mathf.Clamp(material.AlbedoColor.G, 0f, 1f), Mathf.Clamp(material.AlbedoColor.B, 0f, 1f), Mathf.Clamp(material.AlbedoColor.A, 0f, 1f) },
                ["emissive"] = new[] { Mathf.Clamp(material.Emission.R, 0f, 1f), Mathf.Clamp(material.Emission.G, 0f, 1f), Mathf.Clamp(material.Emission.B, 0f, 1f) },
                ["metallic"] = Mathf.Clamp(material.Metallic, 0f, 1f),
                ["roughness"] = Mathf.Clamp(material.Roughness, 0.04f, 1f),
                ["normal_scale"] = Mathf.Clamp(material.NormalScale, 0f, 8f),
                ["alpha_cutoff"] = Mathf.Clamp(material.AlphaScissorThreshold, 0f, 1f),
                ["alpha_mode"] = material.Transparency == BaseMaterial3D.TransparencyEnum.Alpha ? "BLEND" : material.Transparency == BaseMaterial3D.TransparencyEnum.AlphaScissor ? "MASK" : "OPAQUE",
                ["double_sided"] = material.CullMode == BaseMaterial3D.CullModeEnum.Disabled
            },
            ["textures"] = textures
        };
        var json = JsonSerializer.SerializeToUtf8Bytes(metadata);
        if (json.Length + tail.Length + HeaderSize > MaxAssetBytes)
            throw new InvalidDataException("ATMS mesh asset exceeds the 50 MiB asset limit.");

        using var output = new MemoryStream(HeaderSize + json.Length + (int)tail.Length);
        using var binary = new BinaryWriter(output, Encoding.UTF8, leaveOpen: true);
        binary.Write(Encoding.ASCII.GetBytes("ATMS"));
        binary.Write(Version);
        binary.Write((uint)json.Length);
        binary.Write(json);
        tail.Position = 0;
        tail.CopyTo(output);
        return output.ToArray();
    }

    public static MeshInstance3D Decode(byte[] raw, string nodeName = "Mesh")
    {
        if (raw == null || raw.Length < HeaderSize || raw.Length > MaxAssetBytes || Encoding.ASCII.GetString(raw, 0, 4) != "ATMS")
            throw new InvalidDataException("Invalid or oversized ATMS mesh asset.");
        var version = ReadUInt32(raw, 4);
        var jsonLength = ReadUInt32(raw, 8);
        if (version != Version || jsonLength < 2 || jsonLength > raw.Length - HeaderSize)
            throw new InvalidDataException("Unsupported ATMS version or invalid metadata length.");
        using var parsed = JsonDocument.Parse(raw.AsMemory(HeaderSize, checked((int)jsonLength)), new JsonDocumentOptions { MaxDepth = 32 });
        var metadata = parsed.RootElement;
        if (metadata.ValueKind != JsonValueKind.Object)
            throw new InvalidDataException("ATMS metadata root must be a JSON object.");
        if (AltoriaFormatJson.String(metadata, "format") != "ATMS" || AltoriaFormatJson.Integer(metadata, "version", 0) != (int)Version)
            throw new InvalidDataException("ATMS metadata format or version does not match its header.");
        var vertexFormat = AltoriaFormatJson.String(metadata, "vertex_format");
        var stride = AltoriaFormatJson.Integer(metadata, "vertex_stride", 0);
        var vertexCount = AltoriaFormatJson.Integer(metadata, "vertex_count", 0);
        var expectedStride = vertexFormat switch
        {
            "P3F32" => 12, "P3N3F32" => 24, "P3UV2F32" => 20, "P3N3UV2F32" => 32,
            "P3C4F32" => 28, "P3N3C4F32" => 40, "P3UV2C4F32" => 36, "P3N3UV2C4F32" => 48,
            _ => 0
        };
        if (stride != expectedStride || vertexCount < 3 || vertexCount > 6_000_000 || vertexCount % 3 != 0)
            throw new InvalidDataException("ATMS vertex format or count is invalid.");
        var tailOffset = HeaderSize + checked((int)jsonLength);
        var expectedLength = checked(vertexCount * stride);
        if (expectedLength > raw.Length - tailOffset) throw new InvalidDataException("ATMS vertex buffer is truncated.");

        var surface = new SurfaceTool();
        surface.Begin(Mesh.PrimitiveType.Triangles);
        var hasNormals = vertexFormat.Contains("N3", StringComparison.Ordinal);
        var hasUv = vertexFormat.Contains("UV2", StringComparison.Ordinal);
        var hasColors = vertexFormat.Contains("C4", StringComparison.Ordinal);
        for (var index = 0; index < vertexCount; index++)
        {
            var position = tailOffset + index * stride;
            var cursor = position;
            var vertex = new Vector3(ReadFloat(raw, cursor), ReadFloat(raw, cursor + 4), ReadFloat(raw, cursor + 8));
            cursor += 12;
            if (!Finite(vertex)) throw new InvalidDataException("ATMS contains a non-finite vertex.");
            if (hasNormals)
            {
                var normal = new Vector3(ReadFloat(raw, cursor), ReadFloat(raw, cursor + 4), ReadFloat(raw, cursor + 8));
                cursor += 12;
                if (!Finite(normal)) throw new InvalidDataException("ATMS contains a non-finite normal.");
                surface.SetNormal(normal.LengthSquared() < 0.000001f ? Vector3.Up : normal.Normalized());
            }
            if (hasUv)
            {
                var texCoord = new Vector2(ReadFloat(raw, cursor), ReadFloat(raw, cursor + 4));
                cursor += 8;
                if (!float.IsFinite(texCoord.X) || !float.IsFinite(texCoord.Y)) throw new InvalidDataException("ATMS contains invalid UV coordinates.");
                surface.SetUV(texCoord);
            }
            if (hasColors)
            {
                var color = new Color(ReadFloat(raw, cursor), ReadFloat(raw, cursor + 4), ReadFloat(raw, cursor + 8), ReadFloat(raw, cursor + 12));
                cursor += 16;
                if (!float.IsFinite(color.R) || !float.IsFinite(color.G) || !float.IsFinite(color.B) || !float.IsFinite(color.A)) throw new InvalidDataException("ATMS contains invalid vertex colors.");
                surface.SetColor(color);
            }
            surface.AddVertex(vertex);
        }
        if (!hasNormals) surface.GenerateNormals();

        // Texture offsets in ATMS are relative to the beginning of the binary tail,
        // not to the texture section. Keep the same base used by the encoder.
        var textureMap = DecodeTextures(metadata, raw, tailOffset);
        var materialJson = AltoriaFormatJson.Get(metadata, "material");
        var material = AltoriaMaterialImporter.Create(materialJson, textureMap);
        surface.SetMaterial(material);
        var mesh = surface.Commit();
        if (mesh == null || mesh.GetSurfaceCount() == 0) throw new InvalidDataException("ATMS did not produce a mesh surface.");
        if (hasColors) material.VertexColorUseAsAlbedo = true;
        return new MeshInstance3D { Name = SafeName(nodeName), Mesh = mesh, MaterialOverride = material };
    }

    private static void AddTexture(string slot, Texture2D? texture, Dictionary<string, object?> manifest, BinaryWriter writer, MemoryStream tail)
    {
        var bytes = AltoriaMaterialImporter.EncodeTexture(texture);
        if (bytes == null || bytes.Length == 0) return;
        var offset = (ulong)tail.Position;
        writer.Write(bytes);
        manifest[slot] = new Dictionary<string, object?> { ["mime_type"] = "image/png", ["offset"] = offset, ["length"] = (ulong)bytes.Length };
    }

    private static Dictionary<string, Texture2D> DecodeTextures(JsonElement metadata, byte[] raw, int tailOffset)
    {
        var result = new Dictionary<string, Texture2D>(StringComparer.OrdinalIgnoreCase);
        var textures = AltoriaFormatJson.Get(metadata, "textures");
        if (textures.ValueKind != JsonValueKind.Object) return result;
        foreach (var entry in textures.EnumerateObject())
        {
            var offsetElement = AltoriaFormatJson.Get(entry.Value, "offset");
            var lengthElement = AltoriaFormatJson.Get(entry.Value, "length");
            if (!offsetElement.TryGetUInt64(out var offset) || !lengthElement.TryGetUInt64(out var length) || length == 0 || offset > (ulong)(raw.Length - tailOffset) || length > (ulong)(raw.Length - tailOffset) - offset)
                throw new InvalidDataException($"ATMS texture '{entry.Name}' has an invalid data range.");
            var bytes = raw.AsSpan(tailOffset + checked((int)offset), checked((int)length)).ToArray();
            var texture = AltoriaMaterialImporter.DecodeTexture(bytes, AltoriaFormatJson.String(entry.Value, "mime_type"));
            if (texture != null) result[entry.Name] = texture;
        }
        return result;
    }

    private static void WriteFinite(BinaryWriter writer, float value)
    {
        if (!float.IsFinite(value) || Math.Abs(value) > 1e7f) throw new InvalidDataException("Mesh contains a non-finite or out-of-range component.");
        writer.Write(value);
    }

    private static uint ReadUInt32(byte[] bytes, int offset) => (uint)(bytes[offset] | bytes[offset + 1] << 8 | bytes[offset + 2] << 16 | bytes[offset + 3] << 24);
    private static float ReadFloat(byte[] bytes, int offset) => BitConverter.Int32BitsToSingle(unchecked((int)ReadUInt32(bytes, offset)));
    private static bool Finite(Vector3 v) => float.IsFinite(v.X) && float.IsFinite(v.Y) && float.IsFinite(v.Z);
    private static string SafeName(string value) => string.IsNullOrWhiteSpace(value) ? "Mesh" : value.Trim().Replace("/", "_").Replace(":", "_");
}

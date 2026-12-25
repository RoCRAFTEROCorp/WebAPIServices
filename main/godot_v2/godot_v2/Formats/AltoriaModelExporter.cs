#nullable enable
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Xml.Linq;
using Godot;

namespace AltoriaPlay.Formats;

/// <summary>Exports editable Godot scenes to ATPM, ATML or ATXM using embedded ATMS mesh assets.</summary>
public static class AltoriaModelExporter
{
    public static byte[] Export(Node3D root, string documentName, string format = "ATPM")
    {
        if (root == null) throw new ArgumentNullException(nameof(root));
        var normalizedFormat = (format ?? "ATPM").Trim().ToUpperInvariant();
        if (normalizedFormat is not "ATPM" and not "ATML" and not "ATXM")
            throw new InvalidDataException("Model export format must be ATPM, ATML or ATXM.");

        var instances = new List<object>();
        var assets = new List<object>();
        var serial = 0;
        var assetSerial = 0;

        void Visit(Node node, string parentId)
        {
            if (node is not Node3D node3D) return;
            var name = node3D.Name.ToString();
            if (name is "Ground" or "KeyLight" or "AltoriaPlayerCamera" or "Studio3DEditorCamera" or "Studio3DClientCamera") return;
            var id = "node_" + (++serial).ToString("D6");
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
            if (node3D is MeshInstance3D meshInstance && meshInstance.Mesh != null)
            {
                var meshAssetIds = new List<string>();
                for (var surface = 0; surface < meshInstance.Mesh.GetSurfaceCount(); surface++)
                {
                    var data = AltoriaMeshAssetCodec.EncodeSurface(meshInstance, surface);
                    var assetId = "mesh_" + (++assetSerial).ToString("D8");
                    meshAssetIds.Add(assetId);
                    assets.Add(new Dictionary<string, object?>
                    {
                        ["kind"] = "mesh",
                        ["id"] = assetId,
                        ["name"] = name + "_Surface" + surface,
                        ["mime_type"] = "application/vnd.altoria.mesh",
                        ["data_b64"] = Convert.ToBase64String(data)
                    });
                }
                properties["mesh_asset_ids"] = meshAssetIds;
                properties["cast_shadow"] = meshInstance.CastShadow != GeometryInstance3D.ShadowCastingSetting.Off;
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
                ["name"] = Limit(name, 128),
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
            ["name"] = Limit(string.IsNullOrWhiteSpace(documentName) ? "AltoriaModel" : documentName, 128),
            ["engine_version"] = "4.8",
            ["instances"] = instances,
            ["assets"] = assets
        };
        var json = JsonSerializer.SerializeToUtf8Bytes(document);
        if (json.Length > AltoriaFormatDecoder.MaxModelBytes - 12)
            throw new InvalidDataException("Model metadata exceeds the 50 MiB model limit.");

        if (normalizedFormat == "ATXM")
        {
            var xml = new XDocument(
                new XDeclaration("1.0", "utf-8", null),
                new XElement("altoria",
                    new XAttribute("format", "atxm"),
                    new XAttribute("version", "1"),
                    new XElement("payload", Convert.ToBase64String(json))));
            using var output = new MemoryStream();
            using (var writer = new StreamWriter(output, new UTF8Encoding(false), 4096, leaveOpen: true))
            {
                writer.Write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
                writer.Write(xml.Root!.ToString(SaveOptions.DisableFormatting));
            }
            if (output.Length > AltoriaFormatDecoder.MaxModelBytes)
                throw new InvalidDataException("ATXM document exceeds the 50 MiB model limit.");
            return output.ToArray();
        }

        using var buffer = new MemoryStream(12 + json.Length);
        using (var binary = new BinaryWriter(buffer, Encoding.UTF8, leaveOpen: true))
        {
            binary.Write(Encoding.ASCII.GetBytes(normalizedFormat));
            binary.Write((uint)1);
            binary.Write((uint)json.Length);
            binary.Write(json);
        }
        if (buffer.Length > AltoriaFormatDecoder.MaxModelBytes)
            throw new InvalidDataException("Model document exceeds the 50 MiB model limit.");
        return buffer.ToArray();
    }

    private static string Limit(string value, int maxLength)
    {
        value = (value ?? string.Empty).Trim();
        if (value.Length > maxLength) value = value[..maxLength];
        return string.IsNullOrWhiteSpace(value) ? "AltoriaNode" : value;
    }
}

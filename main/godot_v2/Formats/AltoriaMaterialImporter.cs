#nullable enable
using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using Godot;

namespace AltoriaPlay.Formats;

/// <summary>Maps Altoria PBR metadata and image payloads to Godot StandardMaterial3D.</summary>
public static class AltoriaMaterialImporter
{
    public static StandardMaterial3D Create(JsonElement source, IReadOnlyDictionary<string, Texture2D>? textures = null, Color? fallbackColor = null)
    {
        var material = new StandardMaterial3D
        {
            AlbedoColor = AltoriaFormatJson.Color(source, "base_color", AltoriaFormatJson.Color(source, "color", fallbackColor ?? new Color(0.68f, 0.48f, 0.88f))),
            Metallic = Mathf.Clamp(AltoriaFormatJson.Number(source, "metallic", 0f), 0f, 1f),
            Roughness = Mathf.Clamp(AltoriaFormatJson.Number(source, "roughness", 0.78f), 0.04f, 1f),
            ShadingMode = BaseMaterial3D.ShadingModeEnum.PerPixel,
            CullMode = AltoriaFormatJson.Boolean(source, "double_sided", false) ? BaseMaterial3D.CullModeEnum.Disabled : BaseMaterial3D.CullModeEnum.Back
        };

        var emissive = AltoriaFormatJson.Color(source, "emissive", Colors.Black);
        if (emissive.R > 0f || emissive.G > 0f || emissive.B > 0f)
        {
            material.EmissionEnabled = true;
            material.Emission = emissive;
        }

        var alphaMode = AltoriaFormatJson.String(source, "alpha_mode", "").ToUpperInvariant();
        if (alphaMode == "BLEND" || material.AlbedoColor.A < 0.999f)
            material.Transparency = BaseMaterial3D.TransparencyEnum.Alpha;
        else if (alphaMode == "MASK")
        {
            material.Transparency = BaseMaterial3D.TransparencyEnum.AlphaScissor;
            material.AlphaScissorThreshold = Mathf.Clamp(AltoriaFormatJson.Number(source, "alpha_cutoff", 0.5f), 0f, 1f);
        }

        if (textures != null)
        {
            foreach (var pair in textures)
            {
                switch (pair.Key)
                {
                    case "baseColor": material.AlbedoTexture = pair.Value; break;
                    case "metallicRoughness": material.MetallicTexture = pair.Value; material.RoughnessTexture = pair.Value; break;
                    case "normal": material.NormalEnabled = true; material.NormalTexture = pair.Value; material.NormalScale = Mathf.Clamp(AltoriaFormatJson.Number(source, "normal_scale", 1f), 0f, 8f); break;
                    case "emissive": material.EmissionEnabled = true; material.EmissionTexture = pair.Value; break;
                    case "occlusion": material.Set("ao_enabled", true); material.Set("ao_texture", pair.Value); break;
                }
            }
        }
        return material;
    }

    public static Texture2D? DecodeTexture(byte[] bytes, string mimeType)
    {
        if (bytes.Length == 0 || bytes.Length > AltoriaFormatDecoder.MaxModelBytes) return null;
        var image = new Image();
        Error error = mimeType.ToLowerInvariant() switch
        {
            "image/png" => image.LoadPngFromBuffer(bytes),
            "image/jpeg" or "image/jpg" => image.LoadJpgFromBuffer(bytes),
            "image/webp" => image.LoadWebpFromBuffer(bytes),
            _ => Error.Unavailable
        };
        if (error != Error.Ok || image.IsEmpty()) return null;
        return ImageTexture.CreateFromImage(image);
    }

    public static byte[]? EncodeTexture(Texture2D? texture)
    {
        if (texture == null) return null;
        try
        {
            var image = texture.GetImage();
            if (image == null || image.IsEmpty()) return null;
            return image.SavePngToBuffer();
        }
        catch { return null; }
    }
}

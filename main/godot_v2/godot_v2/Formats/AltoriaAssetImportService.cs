#nullable enable
using System;
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Godot;

namespace AltoriaPlay.Formats;

/// <summary>Single dispatch point used by Player, Studio, 3D tools and avatar previews.</summary>
public static class AltoriaAssetImportService
{
    public static Node3D ImportFile(string path)
    {
        if (string.IsNullOrWhiteSpace(path)) throw new ArgumentException("Asset path is required.", nameof(path));
        if (!File.Exists(path)) throw new FileNotFoundException("Asset file was not found.", path);
        var extension = Path.GetExtension(path).ToLowerInvariant();
        var info = new FileInfo(path);
        if (info.Length <= 0) throw new InvalidDataException("Asset file is empty.");

        Span<byte> signature = stackalloc byte[4];
        using (var stream = File.OpenRead(path))
        {
            if (stream.Read(signature) != signature.Length)
                throw new InvalidDataException("Asset file is truncated.");
        }
        var magic = Encoding.ASCII.GetString(signature);
        if (extension is ".glb" or ".gltf") return AltoriaGLBImporter.ImportFile(path);
        if (magic == "glTF") return AltoriaGLBImporter.ImportBytes(File.ReadAllBytes(path), ".glb");

        var maximum = magic == "ATPF" || extension == ".atpf"
            ? AltoriaFormatDecoder.MaxPlaceBytes
            : AltoriaFormatDecoder.MaxModelBytes;
        if (info.Length > maximum)
            throw new InvalidDataException("Asset exceeds the supported size limit.");
        return ImportBytes(File.ReadAllBytes(path), path);
    }

    /// <summary>Resolves and imports a local, res://, user://, or HTTP(S) asset reference.</summary>
    public static async Task<Node3D> ImportReferenceAsync(
        string reference,
        string? relativeTo = null,
        CancellationToken cancellationToken = default)
    {
        if (string.IsNullOrWhiteSpace(reference)) throw new ArgumentException("Asset reference is required.", nameof(reference));
        var resolver = new AltoriaAssetResolver(maxBytes: AltoriaFormatDecoder.MaxPlaceBytes);
        if (Uri.TryCreate(reference, UriKind.Absolute, out var uri) &&
            (uri.Scheme == Uri.UriSchemeHttp || uri.Scheme == Uri.UriSchemeHttps))
        {
            var extension = Path.GetExtension(uri.AbsolutePath).ToLowerInvariant();
            var bytes = await resolver.ReadAllBytesAsync(reference, relativeTo, cancellationToken);
            // Standalone remote .gltf is supported when resources are embedded as data URIs.
            // External relative resources are rejected by the GLTF importer with a packaging hint.
            return ImportBytes(bytes, string.IsNullOrEmpty(extension) ? "downloaded.asset" : "downloaded" + extension, resolver);
        }

        var path = resolver.ResolveLocalPath(reference, relativeTo);
        return ImportFile(path);
    }

    public static Node3D ImportDecoded(AltoriaDecodedDocument decoded, string fallbackName = "AltoriaAsset")
    {
        return decoded.Format switch
        {
            "ATPF" => AltoriaPlaceImporter.ImportDecoded(decoded, fallbackName),
            "ATPM" or "ATML" or "JSON" => AltoriaModelImporter.ImportDecoded(decoded, fallbackName),
            "ATXM" => AltoriaXMLImporter.ImportDecoded(decoded, fallbackName),
            _ => throw new InvalidDataException($"Unsupported decoded Altoria format '{decoded.Format}'.")
        };
    }

    public static Node3D ImportBytes(byte[] bytes, string fileName = "asset.bin", AltoriaAssetResolver? resolver = null)
    {
        if (bytes == null || bytes.Length < 4) throw new InvalidDataException("Asset is empty or truncated.");
        var extension = Path.GetExtension(fileName).ToLowerInvariant();
        var magic = Encoding.ASCII.GetString(bytes, 0, 4);
        if (magic == "glTF" || extension == ".glb")
            return AltoriaGLBImporter.ImportBytes(bytes, fileName, resolver);
        if (magic == "ATMS") return AltoriaMeshAssetCodec.Decode(bytes, Path.GetFileNameWithoutExtension(fileName));
        if (extension == ".gltf")
            return AltoriaGLBImporter.ImportBytes(bytes, fileName, resolver);

        var decoded = AltoriaFormatDecoder.Decode(bytes, fileName);
        return ImportDecoded(decoded, Path.GetFileNameWithoutExtension(fileName));
    }
}

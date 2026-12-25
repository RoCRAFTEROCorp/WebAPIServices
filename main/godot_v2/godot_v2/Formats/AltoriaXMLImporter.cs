#nullable enable
using System;
using System.IO;
using Godot;

namespace AltoriaPlay.Formats;

/// <summary>Dedicated ATXM XML-envelope importer backed by the common Altoria scene builder.</summary>
public static class AltoriaXMLImporter
{
    public static Node3D ImportFile(string path)
    {
        if (string.IsNullOrWhiteSpace(path)) throw new ArgumentException("ATXM path is required.", nameof(path));
        if (!File.Exists(path)) throw new FileNotFoundException("ATXM file was not found.", path);
        var info = new FileInfo(path);
        if (info.Length <= 0 || info.Length > AltoriaFormatDecoder.MaxModelBytes)
            throw new InvalidDataException("ATXM is empty or exceeds the 50 MiB model limit.");
        return Import(File.ReadAllBytes(path), path);
    }

    public static Node3D Import(byte[] raw, string fileName = "model.atxm")
    {
        var decoded = AltoriaFormatDecoder.Decode(raw, fileName);
        if (!string.Equals(decoded.Format, "ATXM", StringComparison.Ordinal))
            throw new InvalidDataException("The supplied file is not an ATXM XML envelope.");
        return ImportDecoded(decoded, Path.GetFileNameWithoutExtension(fileName));
    }

    public static Node3D ImportDecoded(AltoriaDecodedDocument decoded, string fallbackName = "AltoriaXML")
    {
        if (!string.Equals(decoded.Format, "ATXM", StringComparison.Ordinal))
            throw new InvalidDataException("Decoded document is not ATXM.");
        return AltoriaModelImporter.ImportDecoded(decoded, fallbackName);
    }

    public static byte[] Export(Node3D root, string documentName) =>
        AltoriaModelExporter.Export(root, documentName, "ATXM");
}

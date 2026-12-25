#nullable enable
using System;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Xml;
using System.Xml.Linq;

namespace AltoriaPlay.Formats;

public sealed class AltoriaDecodedDocument
{
    public JsonElement Document { get; init; }
    public byte[] BinaryTail { get; init; } = Array.Empty<byte>();
    public string Format { get; init; } = "unknown";
}

/// <summary>Reader matching the Go backend's ATPF, ATPM, ATML and ATXM envelopes.</summary>
public static class AltoriaFormatDecoder
{
    public const int MaxPlaceBytes = 200 * 1024 * 1024;
    public const int MaxModelBytes = 50 * 1024 * 1024;
    private static readonly JsonDocumentOptions JsonOptions = new() { MaxDepth = 128, CommentHandling = JsonCommentHandling.Disallow };

    public static AltoriaDecodedDocument Decode(byte[] raw, string? fileName = null)
    {
        if (raw == null || raw.Length < 4) throw new InvalidDataException("Altoria file is empty or truncated.");
        // JSON/XML files downloaded from web services may start with a UTF-8 BOM.
        // Binary formats must keep their first four bytes untouched.
        if (raw.Length >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF)
        {
            if (raw.Length >= 7 && (Encoding.ASCII.GetString(raw, 3, 4) is "ATPF" or "ATPM" or "ATML"))
                throw new InvalidDataException("Binary Altoria containers must not contain a UTF-8 BOM.");
            raw = raw.AsSpan(3).ToArray();
            if (raw.Length < 4) throw new InvalidDataException("Asset is empty or truncated after its UTF-8 BOM.");
        }
        var magic = Encoding.ASCII.GetString(raw, 0, 4);
        return magic switch
        {
            "ATPF" => DecodeBinaryContainer(raw, "ATPF", MaxPlaceBytes, allowTail: true),
            "ATPM" => DecodeBinaryContainer(raw, "ATPM", MaxModelBytes, allowTail: false),
            "ATML" => DecodeBinaryContainer(raw, "ATML", MaxModelBytes, allowTail: false),
            _ when LooksLikeXml(raw, fileName) => DecodeAtxm(raw),
            _ when LooksLikeJson(raw) => DecodeJson(raw),
            _ => throw new InvalidDataException("Unsupported Altoria model/place format. Expected ATPF, ATPM, ATML or ATXM.")
        };
    }

    public static AltoriaDecodedDocument DecodeAtpf(byte[] raw) => DecodeBinaryContainer(raw, "ATPF", MaxPlaceBytes, allowTail: true);

    private static AltoriaDecodedDocument DecodeBinaryContainer(byte[] raw, string expectedMagic, int maximum, bool allowTail)
    {
        if (raw.Length < 12 || raw.Length > maximum)
            throw new InvalidDataException($"{expectedMagic} file is truncated or exceeds its size limit.");
        if (!raw.AsSpan(0, 4).SequenceEqual(Encoding.ASCII.GetBytes(expectedMagic)))
            throw new InvalidDataException($"Invalid {expectedMagic} signature.");

        var version = ReadUInt32LE(raw, 4);
        if (version != 1) throw new InvalidDataException($"Unsupported {expectedMagic} version {version}.");
        var jsonLength = ReadUInt32LE(raw, 8);
        if (jsonLength < 2 || jsonLength > raw.Length - 12 || (!allowTail && jsonLength != raw.Length - 12))
            throw new InvalidDataException($"Invalid {expectedMagic} JSON payload length.");

        var jsonBytes = raw.AsMemory(12, checked((int)jsonLength));
        JsonDocument parsed;
        try { parsed = JsonDocument.Parse(jsonBytes, JsonOptions); }
        catch (Exception ex) { throw new InvalidDataException($"Invalid {expectedMagic} JSON document: {ex.Message}", ex); }
        using (parsed)
        {
            if (parsed.RootElement.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException($"{expectedMagic} root payload must be a JSON object.");
            return new AltoriaDecodedDocument
            {
                Document = parsed.RootElement.Clone(),
                BinaryTail = raw.AsSpan(12 + checked((int)jsonLength)).ToArray(),
                Format = expectedMagic
            };
        }
    }

    private static AltoriaDecodedDocument DecodeAtxm(byte[] raw)
    {
        if (raw.Length > MaxModelBytes) throw new InvalidDataException("ATXM exceeds the 50 MiB model limit.");
        try
        {
            using var input = new MemoryStream(raw, writable: false);
            using var reader = XmlReader.Create(input, new XmlReaderSettings
            {
                DtdProcessing = DtdProcessing.Prohibit,
                XmlResolver = null,
                MaxCharactersInDocument = MaxModelBytes,
                IgnoreComments = true,
                IgnoreProcessingInstructions = true
            });
            var root = XDocument.Load(reader).Root;
            if (root == null || root.Name.LocalName != "altoria") throw new InvalidDataException("ATXM root element must be <altoria>.");
            if ((string?)root.Attribute("format") != "atxm") throw new InvalidDataException("XML document is not an ATXM file.");
            if (!int.TryParse((string?)root.Attribute("version"), out var version) || version != 1)
                throw new InvalidDataException("Unsupported ATXM version.");
            var payload = root.Elements().FirstOrDefault(e => e.Name.LocalName == "payload")?.Value;
            if (string.IsNullOrWhiteSpace(payload)) throw new InvalidDataException("ATXM payload is missing.");
            byte[] json;
            try { json = Convert.FromBase64String(payload); }
            catch (FormatException ex) { throw new InvalidDataException("ATXM payload is not valid Base64.", ex); }
            if (json.Length > MaxModelBytes) throw new InvalidDataException("ATXM decoded payload exceeds the model limit.");
            using var parsed = JsonDocument.Parse(json, JsonOptions);
            if (parsed.RootElement.ValueKind != JsonValueKind.Object) throw new InvalidDataException("ATXM payload root must be an object.");
            return new AltoriaDecodedDocument { Document = parsed.RootElement.Clone(), Format = "ATXM" };
        }
        catch (XmlException ex) { throw new InvalidDataException("Invalid ATXM XML envelope: " + ex.Message, ex); }
    }

    private static AltoriaDecodedDocument DecodeJson(byte[] raw)
    {
        if (raw.Length > MaxModelBytes) throw new InvalidDataException("JSON model exceeds the 50 MiB limit.");
        using var parsed = JsonDocument.Parse(raw, JsonOptions);
        if (parsed.RootElement.ValueKind != JsonValueKind.Object) throw new InvalidDataException("Model JSON root must be an object.");
        return new AltoriaDecodedDocument { Document = parsed.RootElement.Clone(), Format = "JSON" };
    }

    private static bool LooksLikeXml(byte[] raw, string? fileName)
    {
        if (string.Equals(PathExtension(fileName), ".atxm", StringComparison.OrdinalIgnoreCase)) return true;
        var index = SkipUtf8Whitespace(raw);
        return index < raw.Length && raw[index] == (byte)'<';
    }

    private static bool LooksLikeJson(byte[] raw)
    {
        var index = SkipUtf8Whitespace(raw);
        return index < raw.Length && raw[index] == (byte)'{';
    }

    private static int SkipUtf8Whitespace(byte[] raw)
    {
        var index = 0;
        while (index < raw.Length && (raw[index] == 0x20 || raw[index] == 0x09 || raw[index] == 0x0A || raw[index] == 0x0D)) index++;
        return index;
    }

    private static string PathExtension(string? value) => string.IsNullOrWhiteSpace(value) ? "" : System.IO.Path.GetExtension(value);

    private static uint ReadUInt32LE(byte[] data, int offset) =>
        (uint)(data[offset] | data[offset + 1] << 8 | data[offset + 2] << 16 | data[offset + 3] << 24);
}

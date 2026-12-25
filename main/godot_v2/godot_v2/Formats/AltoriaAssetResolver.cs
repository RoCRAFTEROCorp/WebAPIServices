#nullable enable
using System;
using System.IO;
using System.Net.Http;
using NetHttpClient = System.Net.Http.HttpClient;
using System.Threading;
using System.Threading.Tasks;
using Godot;

namespace AltoriaPlay.Formats;

/// <summary>Resolves model dependencies from local paths, Godot resource paths, or HTTP(S).</summary>
public sealed class AltoriaAssetResolver
{
    public const int DefaultMaxBytes = 50 * 1024 * 1024;
    private static readonly NetHttpClient SharedHttp = new() { Timeout = TimeSpan.FromSeconds(60) };
    private readonly string _rootDirectory;
    private readonly int _maxBytes;

    public AltoriaAssetResolver(string? rootDirectory = null, int maxBytes = DefaultMaxBytes)
    {
        _rootDirectory = Path.GetFullPath(rootDirectory ?? OS.GetUserDataDir());
        _maxBytes = Math.Clamp(maxBytes, 1024, 200 * 1024 * 1024);
    }

    public string ResolveLocalPath(string reference, string? relativeTo = null)
    {
        if (string.IsNullOrWhiteSpace(reference))
            throw new InvalidDataException("Asset reference is empty.");

        var value = reference.Trim();
        if (value.StartsWith("res://", StringComparison.OrdinalIgnoreCase))
            return ProjectSettings.GlobalizePath(value);
        if (value.StartsWith("user://", StringComparison.OrdinalIgnoreCase))
            return ProjectSettings.GlobalizePath(value);

        if (Uri.TryCreate(value, UriKind.Absolute, out var uri) && uri.IsFile)
            return Path.GetFullPath(uri.LocalPath);

        if (Path.IsPathRooted(value))
            return Path.GetFullPath(value);

        var basePath = string.IsNullOrWhiteSpace(relativeTo) ? _rootDirectory : Path.GetFullPath(relativeTo);
        if (File.Exists(basePath)) basePath = Path.GetDirectoryName(basePath) ?? _rootDirectory;
        else if (!Directory.Exists(basePath) && Path.HasExtension(basePath))
            basePath = Path.GetDirectoryName(basePath) ?? _rootDirectory;
        var candidate = Path.GetFullPath(Path.Combine(basePath, value.Replace('/', Path.DirectorySeparatorChar)));
        var relative = Path.GetRelativePath(basePath, candidate);
        if (relative == ".." || relative.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal))
            throw new InvalidDataException("Relative asset path escapes its declared root.");
        return candidate;
    }

    public async Task<byte[]> ReadAllBytesAsync(string reference, string? relativeTo = null, CancellationToken cancellationToken = default)
    {
        if (Uri.TryCreate(reference, UriKind.Absolute, out var uri) &&
            (uri.Scheme == Uri.UriSchemeHttp || uri.Scheme == Uri.UriSchemeHttps))
        {
            using var response = await SharedHttp.GetAsync(uri, HttpCompletionOption.ResponseHeadersRead, cancellationToken).ConfigureAwait(false);
            response.EnsureSuccessStatusCode();
            if (response.Content.Headers.ContentLength is long length && length > _maxBytes)
                throw new InvalidDataException($"Remote asset exceeds {_maxBytes} bytes.");
            await using var stream = await response.Content.ReadAsStreamAsync(cancellationToken).ConfigureAwait(false);
            using var output = new MemoryStream();
            var buffer = new byte[64 * 1024];
            while (true)
            {
                var read = await stream.ReadAsync(buffer.AsMemory(0, buffer.Length), cancellationToken).ConfigureAwait(false);
                if (read == 0) break;
                if (output.Length + read > _maxBytes)
                    throw new InvalidDataException($"Remote asset exceeds {_maxBytes} bytes.");
                output.Write(buffer, 0, read);
            }
            return output.ToArray();
        }

        var path = ResolveLocalPath(reference, relativeTo);
        var info = new FileInfo(path);
        if (!info.Exists) throw new FileNotFoundException("Referenced asset was not found.", path);
        if (info.Length > _maxBytes) throw new InvalidDataException($"Asset exceeds {_maxBytes} bytes.");
        return await File.ReadAllBytesAsync(path, cancellationToken).ConfigureAwait(false);
    }

    public string CreateCachePath(string fileName)
    {
        var directory = Path.Combine(_rootDirectory, "cache", "altoria-imports");
        Directory.CreateDirectory(directory);
        var safeExtension = Path.GetExtension(fileName);
        if (safeExtension.Length > 12 || safeExtension.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
            safeExtension = ".bin";
        return Path.Combine(directory, Guid.NewGuid().ToString("N") + safeExtension.ToLowerInvariant());
    }
}

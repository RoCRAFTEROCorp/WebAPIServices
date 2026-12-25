using Godot;
using Godot.Collections;
using System.Text;

namespace AltoriaPlay;

public partial class AltoriaPlayApi
{
    // Catalog items
    public async Task<Dictionary> ListCatalogAsync() => await RequestAsync("GET", ApiRoot + "/catalog", authenticated: false);
    public async Task<Dictionary> ListMyCatalogItemsAsync() => await RequestAsync("GET", ApiRoot + "/catalog/mine");
    public async Task<Dictionary> GetCatalogItemAsync(long itemId) => await RequestAsync("GET", ApiRoot + $"/catalog/{itemId}");
    public async Task<Dictionary> CreateCatalogItemAsync(Dictionary payload) => await RequestAsync("POST", ApiRoot + "/catalog", payload);
    public async Task<Dictionary> UpdateCatalogItemAsync(long itemId, Dictionary payload) => await RequestAsync("PATCH", ApiRoot + $"/catalog/{itemId}", payload);
    public async Task<Dictionary> DeleteCatalogItemAsync(long itemId) => await RequestAsync("DELETE", ApiRoot + $"/catalog/{itemId}");
    public async Task<Dictionary> PublishCatalogItemAsync(long itemId) => await RequestAsync("POST", ApiRoot + $"/catalog/{itemId}/publish", new Dictionary());
    public async Task<Dictionary> PurchaseCatalogItemAsync(long itemId) => await RequestAsync("POST", ApiRoot + $"/catalog/{itemId}/purchase", new Dictionary());
    public async Task<Dictionary> RedeemCodeAsync(string code) =>
        await RequestAsync("POST", ApiRoot + "/codes/redeem", new Dictionary { ["code"] = code });
    public async Task<Dictionary> DownloadCatalogAssetAsync(long itemId, string destination) =>
        await DownloadToFileAsync(ApiRoot + $"/catalog/{itemId}/asset", destination);

    // Economy endpoint aliases retained for convenience.
    public Task<Dictionary> WalletAsync() => GetWalletAsync();
    public Task<Dictionary> TransactionsAsync() => GetTransactionsAsync();

    // Development asset metadata and downloads.
    public async Task<Dictionary> ListDevelopmentAssetsAsync() => await RequestAsync("GET", ApiRoot + "/assets");
    public async Task<Dictionary> CreateDevelopmentAssetAsync(string name, string description, string assetType,
        string format, string visibility, byte[] bytes)
    {
        var payload = new Dictionary
        {
            ["name"] = name, ["description"] = description, ["asset_type"] = assetType,
            ["format"] = format, ["visibility"] = visibility,
            ["data_b64"] = Convert.ToBase64String(bytes)
        };
        return await RequestAsync("POST", ApiRoot + "/assets", payload);
    }
    public async Task<Dictionary> GetDevelopmentAssetAsync(long assetId) => await RequestAsync("GET", ApiRoot + $"/assets/{assetId}");
    public async Task<Dictionary> UpdateDevelopmentAssetAsync(long assetId, Dictionary payload) => await RequestAsync("PATCH", ApiRoot + $"/assets/{assetId}", payload);
    public async Task<Dictionary> DeleteDevelopmentAssetAsync(long assetId) => await RequestAsync("DELETE", ApiRoot + $"/assets/{assetId}");
    public async Task<Dictionary> DownloadDevelopmentAssetAsync(long assetId, string destination) =>
        await DownloadToFileAsync(ApiRoot + $"/assets/{assetId}/download", destination);
    public async Task<Dictionary> ListDevelopmentAssetVersionsAsync(long assetId) => await RequestAsync("GET", ApiRoot + $"/assets/{assetId}/versions");
    public async Task<Dictionary> CreateDevelopmentAssetVersionAsync(long assetId, string comment) =>
        await RequestAsync("POST", ApiRoot + $"/assets/{assetId}/versions", new Dictionary { ["comment"] = comment });
    public async Task<Dictionary> DownloadDevelopmentAssetVersionAsync(long assetId, long versionId, string destination) =>
        await DownloadToFileAsync(ApiRoot + $"/assets/{assetId}/versions/{versionId}/download", destination);

    // Chunked uploads are the preferred workflow for large assets. The SHA-256 digest is
    // computed locally, but the backend verifies the completed asset independently.
    public async Task<Dictionary> UploadDevelopmentAssetAsync(string name, string description,
        string assetType, string format, string visibility, byte[] bytes, long assetId = 0, int chunkSize = DefaultChunkBytes)
    {
        if (bytes == null || bytes.Length == 0)
            return Result(false, 400, new Dictionary(), "Asset payload cannot be empty.");
        if (bytes.Length > 50 * 1024 * 1024)
            return Result(false, 413, new Dictionary(), "Asset exceeds the documented 50 MiB maximum.");
        chunkSize = Math.Clamp(chunkSize, 64 * 1024, 4 * 1024 * 1024);
        var digest = Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(bytes)).ToLowerInvariant();
        var sessionBody = new Dictionary
        {
            ["name"] = name,
            ["description"] = description,
            ["asset_type"] = assetType,
            ["format"] = format,
            ["visibility"] = visibility,
            ["total_bytes"] = bytes.Length,
            ["chunk_size"] = chunkSize,
            ["sha256"] = digest,
            ["asset_id"] = assetId
        };
        var created = await RequestAsync("POST", ApiRoot + "/assets/uploads", sessionBody);
        if (!created["ok"].AsBool()) return created;
        var data = UnwrapData(created);
        var uploadId = data.ContainsKey("upload_id") ? data["upload_id"].AsString() : string.Empty;
        var acceptedChunkSize = data.ContainsKey("chunk_size") ? (int)data["chunk_size"].AsInt64() : chunkSize;
        if (string.IsNullOrWhiteSpace(uploadId) || acceptedChunkSize <= 0)
            return Result(false, 502, data, "Backend returned an invalid upload session.");

        var chunkCount = (bytes.Length + acceptedChunkSize - 1) / acceptedChunkSize;
        for (var index = 0; index < chunkCount; index++)
        {
            var offset = index * acceptedChunkSize;
            var length = Math.Min(acceptedChunkSize, bytes.Length - offset);
            var chunk = new byte[length];
            Buffer.BlockCopy(bytes, offset, chunk, 0, length);
            var sent = await RequestRawAsync("PUT", ApiRoot + $"/assets/uploads/{Uri.EscapeDataString(uploadId)}/chunks/{index}", chunk);
            if (!sent["ok"].AsBool())
            {
                await RequestAsync("DELETE", ApiRoot + "/assets/uploads/" + Uri.EscapeDataString(uploadId));
                return sent;
            }
        }
        return await RequestAsync("POST", ApiRoot + "/assets/uploads/" + Uri.EscapeDataString(uploadId) + "/complete", new Dictionary());
    }

    public async Task<Dictionary> GetAssetUploadStatusAsync(string uploadId) =>
        await RequestAsync("GET", ApiRoot + "/assets/uploads/" + Uri.EscapeDataString(uploadId));
    public async Task<Dictionary> CancelAssetUploadAsync(string uploadId) =>
        await RequestAsync("DELETE", ApiRoot + "/assets/uploads/" + Uri.EscapeDataString(uploadId));
    public async Task<Dictionary> CompleteAssetUploadAsync(string uploadId) =>
        await RequestAsync("POST", ApiRoot + "/assets/uploads/" + Uri.EscapeDataString(uploadId) + "/complete", new Dictionary());
}

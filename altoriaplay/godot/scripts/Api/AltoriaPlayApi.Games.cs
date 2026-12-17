using Godot;
using Godot.Collections;

namespace AltoriaPlay;

public partial class AltoriaPlayApi
{
    public async Task<Dictionary> ListGamesAsync() => await RequestAsync("GET", ApiRoot + "/games");
    public async Task<Dictionary> ListMyGamesAsync() => await RequestAsync("GET", ApiRoot + "/games/mine");
    public async Task<Dictionary> CreateGameAsync(string name, string description) =>
        await RequestAsync("POST", ApiRoot + "/games", new Dictionary { ["name"] = name, ["description"] = description });
    public async Task<Dictionary> GetGameAsync(long gameId) => await RequestAsync("GET", ApiRoot + $"/games/{gameId}");
    public async Task<Dictionary> UpdateGameAsync(long gameId, Dictionary payload) => await RequestAsync("PUT", ApiRoot + $"/games/{gameId}", payload);
    public async Task<Dictionary> DeleteGameAsync(long gameId) => await RequestAsync("DELETE", ApiRoot + $"/games/{gameId}");
    public async Task<Dictionary> SaveGameDraftAsync(long gameId, byte[] atpf) =>
        await RequestRawAsync("PUT", ApiRoot + $"/games/{gameId}/draft", atpf, "application/atpf");
    public async Task<Dictionary> PublishGameAsync(long gameId, byte[] atpf) =>
        await RequestRawAsync("POST", ApiRoot + $"/games/{gameId}/publish", atpf, "application/atpf");
    public async Task<Dictionary> GetGamePublishStatusAsync(long gameId) => await RequestAsync("GET", ApiRoot + $"/games/{gameId}/publish/status");
    public async Task<Dictionary> ListGameVersionsAsync(long gameId) => await RequestAsync("GET", ApiRoot + $"/games/{gameId}/versions");
    public async Task<Dictionary> DownloadGameVersionAsync(long gameId, long versionId, string destination) =>
        await DownloadToFileAsync(ApiRoot + $"/games/{gameId}/versions/{versionId}/download", destination);
    public async Task<Dictionary> DownloadOwnedGameSourceAsync(long gameId, string destination) =>
        await DownloadToFileAsync(ApiRoot + $"/games/{gameId}/download", destination);

    public async Task<Dictionary> RequestGameJoinAsync(long gameId, params string[] transports)
    {
        if (transports == null || transports.Length == 0) transports = new[] { "enet" };
        var list = new Godot.Collections.Array();
        foreach (var transport in transports) list.Add(transport);
        return await RequestAsync("POST", ApiRoot + $"/games/{gameId}/join", new Dictionary { ["transports"] = list });
    }

    // Game dependencies reference development assets owned by the authenticated creator.
    public async Task<Dictionary> ListGameAssetsAsync(long gameId) => await RequestAsync("GET", ApiRoot + $"/games/{gameId}/assets");
    public async Task<Dictionary> SetGameAssetsAsync(long gameId, Godot.Collections.Array assets) =>
        await RequestAsync("PUT", ApiRoot + $"/games/{gameId}/assets", new Dictionary { ["assets"] = assets });
    public async Task<Dictionary> DownloadGameAssetAsync(long gameId, long assetId, string destination) =>
        await DownloadToFileAsync(ApiRoot + $"/games/{gameId}/assets/{assetId}/download", destination);

    // Player must never call /internal/game-servers/*: those endpoints require the private
    // dedicated-server key and are intentionally not exposed by this client SDK.
}

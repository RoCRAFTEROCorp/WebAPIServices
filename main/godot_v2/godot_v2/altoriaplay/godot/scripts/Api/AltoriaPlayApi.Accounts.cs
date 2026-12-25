using Godot;
using Godot.Collections;

namespace AltoriaPlay;

public partial class AltoriaPlayApi
{
    public async Task<Dictionary> RegisterAsync(string username, string password, string email = "")
    {
        var body = new Dictionary { ["username"] = username, ["password"] = password };
        if (!string.IsNullOrWhiteSpace(email)) body["email"] = email;
        return await RequestAsync("POST", ApiRoot + "/auth/register", body, authenticated: false);
    }

    public async Task<Dictionary> LoginAsync(string username, string password)
    {
        var response = await RequestAsync("POST", ApiRoot + "/auth/login",
            new Dictionary { ["username"] = username, ["password"] = password }, authenticated: false);
        if (!response["ok"].AsBool()) return response;
        var data = UnwrapData(response);
        Token = data.ContainsKey("token") ? data["token"].AsString() :
            (data.ContainsKey("access_token") ? data["access_token"].AsString() : string.Empty);
        if (data.ContainsKey("user") && data["user"].VariantType == Variant.Type.Dictionary)
            CurrentUser = data["user"].AsGodotDictionary();
        PresenceStatus = data.ContainsKey("presence") ? (int)data["presence"].AsInt64() : 1;
        EmitSignal(SignalName.AuthenticationChanged, IsAuthenticated);
        EmitSignal(SignalName.PresenceChanged, PresenceStatus);
        return response;
    }

    public async Task<Dictionary> RestoreSessionAsync(string token)
    {
        Token = token ?? string.Empty;
        if (!IsAuthenticated) return Result(false, 401, new Dictionary(), "No session token was supplied.");
        var response = await RequestAsync("GET", ApiRoot + "/auth/me");
        if (!response["ok"].AsBool())
        {
            ClearSession();
            return response;
        }
        var data = UnwrapData(response);
        if (data.ContainsKey("user") && data["user"].VariantType == Variant.Type.Dictionary)
            CurrentUser = data["user"].AsGodotDictionary();
        else CurrentUser = data;
        PresenceStatus = CurrentUser.ContainsKey("presence") ? (int)CurrentUser["presence"].AsInt64() : 1;
        EmitSignal(SignalName.AuthenticationChanged, true);
        EmitSignal(SignalName.PresenceChanged, PresenceStatus);
        return response;
    }

    public async Task<Dictionary> GetMeAsync() => await RequestAsync("GET", ApiRoot + "/auth/me");
    public async Task<Dictionary> RefreshCurrentUserAsync()
    {
        var response = await GetMeAsync();
        if (!response["ok"].AsBool()) return response;
        var data = UnwrapData(response);
        CurrentUser = data.ContainsKey("user") && data["user"].VariantType == Variant.Type.Dictionary
            ? data["user"].AsGodotDictionary()
            : data;
        return response;
    }
    public async Task<Dictionary> LogoutAsync()
    {
        if (IsAuthenticated) await EndAllPresenceSessionsAsync();
        var response = IsAuthenticated
            ? await RequestAsync("POST", ApiRoot + "/auth/logout", new Dictionary())
            : Result(true, 200, new Dictionary(), string.Empty);
        ClearSession();
        return response;
    }

    public async Task<Dictionary> GetFeatureFlagsAsync() => await RequestAsync("GET", ApiRoot + "/features", authenticated: false);
    public async Task<Dictionary> GetPublicUserAsync(long userId) => await RequestAsync("GET", ApiRoot + $"/users/{userId}");
    public async Task<Dictionary> GetUserProfileAsync(long userId) => await RequestAsync("GET", ApiRoot + $"/users/{userId}/profile");
    public async Task<Dictionary> GetMyProfileAsync() => await RequestAsync("GET", ApiRoot + "/users/me/profile");
    public async Task<Dictionary> UpdateMyProfileAsync(Dictionary changes) => await RequestAsync("PATCH", ApiRoot + "/users/me/profile", changes);
    public async Task<Dictionary> UpdateMeAsync(Dictionary changes) => await RequestAsync("PATCH", ApiRoot + "/users/me", changes);
    public async Task<Dictionary> GetMySettingsAsync() => await RequestAsync("GET", ApiRoot + "/users/me/settings");
    public async Task<Dictionary> UpdateMySettingsAsync(Dictionary changes) => await RequestAsync("PATCH", ApiRoot + "/users/me/settings", changes);
    public async Task<Dictionary> UpdateAccountAsync(string currentPassword, string username = "", string email = "")
    {
        var body = new Dictionary { ["current_password"] = currentPassword };
        if (!string.IsNullOrWhiteSpace(username)) body["username"] = username;
        if (!string.IsNullOrWhiteSpace(email)) body["email"] = email;
        return await RequestAsync("PATCH", ApiRoot + "/users/me/account", body);
    }
    public async Task<Dictionary> ChangePasswordAsync(string currentPassword, string newPassword) =>
        await RequestAsync("PUT", ApiRoot + "/users/me/password", new Dictionary
        {
            ["current_password"] = currentPassword,
            ["new_password"] = newPassword
        });

    public async Task<Dictionary> GetInventoryCategoriesAsync() => await RequestAsync("GET", ApiRoot + "/inventory/categories");
    public async Task<Dictionary> GetAvatarCategoriesAsync() => await RequestAsync("GET", ApiRoot + "/avatar/categories");
    public async Task<Dictionary> GetUserInventoryAsync(long userId, string category = "")
    {
        var path = ApiRoot + $"/users/{userId}/inventory";
        if (!string.IsNullOrWhiteSpace(category)) path += "?category=" + Uri.EscapeDataString(category);
        return await RequestAsync("GET", path);
    }
    public async Task<Dictionary> GetMyAvatarAsync() => await RequestAsync("GET", ApiRoot + "/users/me/avatar");
    public async Task<Dictionary> GetUserAvatarAsync(long userId) => await RequestAsync("GET", ApiRoot + $"/users/{userId}/avatar");
    public async Task<Dictionary> UpdateMyAvatarAsync(Dictionary changes) => await RequestAsync("PATCH", ApiRoot + "/users/me/avatar", changes);
    public async Task<Dictionary> UpdateBodyColorsAsync(Dictionary bodyColors)
    {
        var payload = bodyColors.ContainsKey("colors") ? bodyColors : new Dictionary { ["colors"] = bodyColors };
        return await RequestAsync("PUT", ApiRoot + "/users/me/avatar/body-colors", payload);
    }
    public async Task<Dictionary> WearAvatarItemAsync(long itemId) => await RequestAsync("POST", ApiRoot + $"/users/me/avatar/items/{itemId}/wear", new Dictionary());
    public async Task<Dictionary> RemoveAvatarItemAsync(long itemId) => await RequestAsync("DELETE", ApiRoot + $"/users/me/avatar/items/{itemId}");
    public async Task<Dictionary> DownloadWornAvatarItemAssetAsync(long userId, long itemId, string destination) =>
        await DownloadToFileAsync(ApiRoot + $"/users/{userId}/avatar/items/{itemId}/asset", destination);

    public async Task<Dictionary> GetPresenceListAsync() => await RequestAsync("GET", ApiRoot + "/presence");
    public async Task<Dictionary> GetPresenceListAliasAsync() => await RequestAsync("GET", ApiRoot + "/presence/list");
    public async Task<Dictionary> SetLegacyPresenceAsync(string status) =>
        await RequestAsync("PUT", ApiRoot + "/presence", new Dictionary { ["status"] = status });

    public async Task<Dictionary> StartStudioPresenceAsync() => await StartPresenceAsync(ApiRoot + "/presence/sessions/studio/start", "studio");
    public async Task<Dictionary> StartGamePresenceAsync(long gameId) => await StartPresenceAsync(ApiRoot + $"/presence/sessions/games/{gameId}/start", "game");
    private async Task<Dictionary> StartPresenceAsync(string path, string key)
    {
        var response = await RequestAsync("POST", path, new Dictionary());
        if (response["ok"].AsBool())
        {
            var data = UnwrapData(response);
            if (data.ContainsKey("session_id")) PresenceSessions[key] = data["session_id"].AsString();
            if (data.ContainsKey("presence")) PresenceStatus = (int)data["presence"].AsInt64();
            var interval = data.ContainsKey("heartbeat_interval_seconds") ? data["heartbeat_interval_seconds"].AsDouble() : 15.0;
            if (_presenceTimer != null) { _presenceTimer.WaitTime = Math.Max(5.0, interval); _presenceTimer.Start(); }
            EmitSignal(SignalName.PresenceChanged, PresenceStatus);
        }
        return response;
    }

    public async Task<Dictionary> HeartbeatPresenceAsync(string sessionId) =>
        await RequestAsync("POST", ApiRoot + "/presence/sessions/" + Uri.EscapeDataString(sessionId) + "/heartbeat", new Dictionary());
    public async Task<Dictionary> EndPresenceSessionAsync(string sessionId)
    {
        var response = await RequestAsync("DELETE", ApiRoot + "/presence/sessions/" + Uri.EscapeDataString(sessionId));
        if (response["ok"].AsBool())
        {
            var keys = new List<string>();
            foreach (var key in PresenceSessions.Keys)
                if (PresenceSessions[key].AsString() == sessionId) keys.Add(key.AsString());
            foreach (var key in keys) PresenceSessions.Remove(key);
            var data = UnwrapData(response);
            if (data.ContainsKey("presence")) PresenceStatus = (int)data["presence"].AsInt64();
            if (PresenceSessions.Count == 0) _presenceTimer?.Stop();
            EmitSignal(SignalName.PresenceChanged, PresenceStatus);
        }
        return response;
    }
    public async Task EndAllPresenceSessionsAsync()
    {
        var sessions = new List<string>();
        foreach (var value in PresenceSessions.Values) sessions.Add(value.AsString());
        foreach (var session in sessions) await EndPresenceSessionAsync(session);
        PresenceSessions.Clear();
        _presenceTimer?.Stop();
    }
    private async void HeartbeatAllPresenceSessions()
    {
        if (_heartbeatBusy || !IsAuthenticated) return;
        _heartbeatBusy = true;
        try
        {
            var sessions = new List<string>();
            foreach (var value in PresenceSessions.Values) sessions.Add(value.AsString());
            foreach (var session in sessions)
            {
                var result = await HeartbeatPresenceAsync(session);
                if (!result["ok"].AsBool()) EmitSignal(SignalName.NotificationReceived, "Presence heartbeat failed: " + result["error"].AsString());
            }
        }
        finally { _heartbeatBusy = false; }
    }

    public async Task<Dictionary> ListFriendsAsync() => await RequestAsync("GET", ApiRoot + "/friends");
    public async Task<Dictionary> SendFriendRequestAsync(long userId) =>
        await RequestAsync("POST", ApiRoot + "/friend-requests", new Dictionary { ["to_user_id"] = userId });
    public async Task<Dictionary> ListFriendRequestsAsync() => await RequestAsync("GET", ApiRoot + "/friend-requests");
    public async Task<Dictionary> AcceptFriendRequestAsync(long requestId) =>
        await RequestAsync("POST", ApiRoot + $"/friend-requests/{requestId}/accept", new Dictionary());
    public async Task<Dictionary> DeclineFriendRequestAsync(long requestId) =>
        await RequestAsync("POST", ApiRoot + $"/friend-requests/{requestId}/decline", new Dictionary());
}

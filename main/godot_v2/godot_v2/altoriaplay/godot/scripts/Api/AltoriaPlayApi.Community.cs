using Godot;
using Godot.Collections;
using System.IO;
using System.Text;

namespace AltoriaPlay;

public partial class AltoriaPlayApi
{
    // Groups and membership
    public async Task<Dictionary> ListGroupsAsync() => await RequestAsync("GET", ApiRoot + "/groups");
    public async Task<Dictionary> CreateGroupAsync(Dictionary payload) => await RequestAsync("POST", ApiRoot + "/groups", payload);
    public async Task<Dictionary> GetMyGroupInvitesAsync() => await RequestAsync("GET", ApiRoot + "/groups/me/invites");
    public async Task<Dictionary> GetGroupAsync(long groupId) => await RequestAsync("GET", ApiRoot + $"/groups/{groupId}");
    public async Task<Dictionary> UpdateGroupConfigAsync(long groupId, Dictionary config)
    {
        var payload = config.ContainsKey("config_json") ? config : new Dictionary { ["config_json"] = config };
        return await RequestAsync("PATCH", ApiRoot + $"/groups/{groupId}/config", payload);
    }
    public async Task<Dictionary> UpdateGroupSettingsAsync(long groupId, Dictionary payload) => await RequestAsync("PATCH", ApiRoot + $"/groups/{groupId}/settings", payload);
    public async Task<Dictionary> DeleteGroupAsync(long groupId) => await RequestAsync("DELETE", ApiRoot + $"/groups/{groupId}");
    public async Task<Dictionary> TransferGroupOwnershipAsync(long groupId, long newOwnerId) =>
        await RequestAsync("POST", ApiRoot + $"/groups/{groupId}/transfer-ownership", new Dictionary { ["user_id"] = newOwnerId });
    public async Task<Dictionary> ListGroupRolesAsync(long groupId) => await RequestAsync("GET", ApiRoot + $"/groups/{groupId}/roles");
    public async Task<Dictionary> CreateGroupRoleAsync(long groupId, Dictionary payload) => await RequestAsync("POST", ApiRoot + $"/groups/{groupId}/roles", payload);
    public async Task<Dictionary> UpdateGroupRoleAsync(long groupId, string role, Dictionary payload) =>
        await RequestAsync("PATCH", ApiRoot + $"/groups/{groupId}/roles/{Uri.EscapeDataString(role)}", payload);
    public async Task<Dictionary> DeleteGroupRoleAsync(long groupId, string role, string reassignTo = "member") =>
        await RequestAsync("DELETE", ApiRoot + $"/groups/{groupId}/roles/{Uri.EscapeDataString(role)}", new Dictionary { ["reassign_to"] = reassignTo });
    public async Task<Dictionary> SetGroupMemberRoleAsync(long groupId, long userId, string role) =>
        await RequestAsync("PUT", ApiRoot + $"/groups/{groupId}/members/{userId}/role", new Dictionary { ["role"] = role });
    public async Task<Dictionary> RemoveGroupMemberAsync(long groupId, long userId) =>
        await RequestAsync("DELETE", ApiRoot + $"/groups/{groupId}/members/{userId}");
    public async Task<Dictionary> BanGroupMemberAsync(long groupId, long userId, Dictionary? payload = null) =>
        await RequestAsync("POST", ApiRoot + $"/groups/{groupId}/members/{userId}/ban", payload ?? new Dictionary());
    public async Task<Dictionary> UnbanGroupMemberAsync(long groupId, long userId) =>
        await RequestAsync("DELETE", ApiRoot + $"/groups/{groupId}/members/{userId}/ban");
    public async Task<Dictionary> InviteGroupMemberAsync(long groupId, long userId) =>
        await RequestAsync("POST", ApiRoot + $"/groups/{groupId}/invites", new Dictionary { ["user_id"] = userId });
    public async Task<Dictionary> AcceptGroupInviteAsync(long groupId) =>
        await RequestAsync("POST", ApiRoot + $"/groups/{groupId}/invites/accept", new Dictionary());
    public async Task<Dictionary> JoinGroupAsync(long groupId) => await RequestAsync("POST", ApiRoot + $"/groups/{groupId}/join", new Dictionary());
    public async Task<Dictionary> LeaveGroupAsync(long groupId) => await RequestAsync("POST", ApiRoot + $"/groups/{groupId}/leave", new Dictionary());
    public async Task<Dictionary> GetGroupWallAsync(long groupId) => await RequestAsync("GET", ApiRoot + $"/groups/{groupId}/wall", authenticated: false);
    public async Task<Dictionary> CreateGroupWallPostAsync(long groupId, string body) =>
        await RequestAsync("POST", ApiRoot + $"/groups/{groupId}/wall", new Dictionary { ["body"] = body });
    public async Task<Dictionary> GetGroupAnnouncementsAsync(long groupId) => await RequestAsync("GET", ApiRoot + $"/groups/{groupId}/announcements", authenticated: false);
    public async Task<Dictionary> CreateGroupAnnouncementAsync(long groupId, string title, string body) =>
        await RequestAsync("POST", ApiRoot + $"/groups/{groupId}/announcements", new Dictionary { ["title"] = title, ["body"] = body });

    /// <summary>Creates or updates a group using local icon/cover uploads (multipart fields icon_file and cover_file).</summary>
    public async Task<Dictionary> SaveGroupWithImagesAsync(long groupId, Dictionary fields,
        byte[]? iconBytes, string iconFilename, byte[]? coverBytes, string coverFilename, bool create)
    {
        var files = new List<(string Field, string Filename, byte[] Bytes, string Mime)>();
        if (iconBytes is { Length: > 0 }) files.Add(("icon_file", SafeFilename(iconFilename), iconBytes, GuessImageMime(iconFilename)));
        if (coverBytes is { Length: > 0 }) files.Add(("cover_file", SafeFilename(coverFilename), coverBytes, GuessImageMime(coverFilename)));
        var (payload, boundary) = MakeMultipart(fields, files);
        var path = create ? ApiRoot + "/groups" : ApiRoot + $"/groups/{groupId}/settings";
        return await RequestRawAsync(create ? "POST" : "PATCH", path, payload, "multipart/form-data; boundary=" + boundary);
    }

    // Platform chat
    public async Task<Dictionary> ListChatsAsync() => await RequestAsync("GET", ApiRoot + "/chats");
    public async Task<Dictionary> OpenDirectMessageAsync(long userId) =>
        await RequestAsync("POST", ApiRoot + "/chats/dm", new Dictionary { ["user_id"] = userId });
    public async Task<Dictionary> CreateGroupChatAsync(Dictionary payload) => await RequestAsync("POST", ApiRoot + "/chats/group", payload);
    public async Task<Dictionary> InviteToGroupChatAsync(long chatId, long userId) =>
        await RequestAsync("POST", ApiRoot + $"/chats/{chatId}/invite", new Dictionary { ["user_id"] = userId });
    public async Task<Dictionary> GetChatMessagesAsync(long chatId, int limit = 100, long beforeId = 0)
    {
        var query = new List<string>();
        if (limit > 0) query.Add("limit=" + limit);
        if (beforeId > 0) query.Add("before_id=" + beforeId);
        var path = ApiRoot + $"/chats/{chatId}/messages";
        if (query.Count > 0) path += "?" + string.Join("&", query);
        return await RequestAsync("GET", path);
    }
    public async Task<Dictionary> SendChatMessageAsync(long chatId, string message) =>
        await RequestAsync("POST", ApiRoot + $"/chats/{chatId}/messages", new Dictionary { ["body"] = message });

    // Forums
    public async Task<Dictionary> ListForumsAsync() => await RequestAsync("GET", ApiRoot + "/forums", authenticated: false);
    public async Task<Dictionary> CreateForumAsync(Dictionary payload) => await RequestAsync("POST", ApiRoot + "/forums", payload);
    public async Task<Dictionary> ListForumPostsAsync(long forumId) => await RequestAsync("GET", ApiRoot + $"/forums/{forumId}/posts");
    public async Task<Dictionary> CreateForumPostAsync(long forumId, Dictionary payload) => await RequestAsync("POST", ApiRoot + $"/forums/{forumId}/posts", payload);
    public async Task<Dictionary> ReplyToForumPostAsync(long postId, Dictionary payload) => await RequestAsync("POST", ApiRoot + $"/posts/{postId}/replies", payload);
    public async Task<Dictionary> UpdateForumSettingsAsync(long forumId, Dictionary settings)
    {
        var payload = settings.ContainsKey("settings_json") ? settings : new Dictionary { ["settings_json"] = settings };
        return await RequestAsync("PATCH", ApiRoot + $"/forums/{forumId}/settings", payload);
    }

    // Bricks economy
    public async Task<Dictionary> GetWalletAsync() => await RequestAsync("GET", ApiRoot + "/economy/wallet");
    public async Task<Dictionary> GetTransactionsAsync() => await RequestAsync("GET", ApiRoot + "/economy/transactions");

    // Platform administration. Backend permissions are always revalidated server-side.
    public async Task<Dictionary> GetPlatformSettingsAsync() => await RequestAsync("GET", ApiRoot + "/admin/settings");
    public async Task<Dictionary> UpdatePlatformSettingsAsync(Dictionary payload) => await RequestAsync("PUT", ApiRoot + "/admin/settings", payload);
    public async Task<Dictionary> ListPlatformAdminsAsync() => await RequestAsync("GET", ApiRoot + "/admin/admins");
    public async Task<Dictionary> GrantPlatformAdminAsync(long userId) => await RequestAsync("POST", ApiRoot + $"/admin/admins/{userId}/grant", new Dictionary());
    public async Task<Dictionary> RevokePlatformAdminAsync(long userId) => await RequestAsync("POST", ApiRoot + $"/admin/admins/{userId}/revoke", new Dictionary());

    // The assistant API is a separate service namespace in the same Go process.
    public async Task<Dictionary> GetAssistantInfoAsync() => await RequestAsync("GET", "/ai-assistant-service/info", authenticated: false);
    public async Task<Dictionary> SendAssistantMessageAsync(string message, Dictionary? productInfo = null)
    {
        var body = new Dictionary { ["message"] = message };
        if (productInfo != null) body["product_info"] = productInfo;
        return await RequestAsync("POST", "/ai-assistant-service/chat", body, authenticated: false);
    }

    private static string SafeFilename(string fileName)
    {
        var name = Path.GetFileName(fileName ?? "upload.bin").Replace('"', '_').Replace('\r', '_').Replace('\n', '_');
        return string.IsNullOrWhiteSpace(name) ? "upload.bin" : name;
    }
    private static string GuessImageMime(string fileName) => Path.GetExtension(fileName ?? "").ToLowerInvariant() switch
    {
        ".png" => "image/png", ".jpg" or ".jpeg" => "image/jpeg", ".gif" => "image/gif", ".webp" => "image/webp", _ => "application/octet-stream"
    };

    private static (byte[] Payload, string Boundary) MakeMultipart(Dictionary fields,
        List<(string Field, string Filename, byte[] Bytes, string Mime)> files)
    {
        var boundary = "AltoriaBoundary" + Guid.NewGuid().ToString("N");
        using var stream = new MemoryStream();
        void WriteText(string value) { var bytes = Encoding.UTF8.GetBytes(value); stream.Write(bytes, 0, bytes.Length); }
        foreach (var key in fields.Keys)
        {
            WriteText($"--{boundary}\r\nContent-Disposition: form-data; name=\"{key}\"\r\n\r\n{fields[key]}\r\n");
        }
        foreach (var file in files)
        {
            WriteText($"--{boundary}\r\nContent-Disposition: form-data; name=\"{file.Field}\"; filename=\"{file.Filename}\"\r\nContent-Type: {file.Mime}\r\n\r\n");
            stream.Write(file.Bytes, 0, file.Bytes.Length);
            WriteText("\r\n");
        }
        WriteText($"--{boundary}--\r\n");
        return (stream.ToArray(), boundary);
    }
}

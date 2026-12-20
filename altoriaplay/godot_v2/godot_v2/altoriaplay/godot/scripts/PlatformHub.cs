using Godot;
using Godot.Collections;
using System.Globalization;
using System.Text;

namespace AltoriaPlay;

/// <summary>Functional C# front-end for AltoriaPlay social and platform services.</summary>
public partial class PlatformHub : Control
{
    private AltoriaPlayApi Api => GetNode<AltoriaPlayApi>("/root/AltoriaPlayApi");
    private VBoxContainer _page = null!;
    private Label _status = null!;
    private LineEdit _apiUrl = null!;
    private long _activeGroupId;
    private long _activeChatId;
    private long _activeForumId;
    private Callable _gameConnectionFailedCallable;

    public override void _Ready()
    {
        BuildChrome();
        _gameConnectionFailedCallable = Callable.From<string>(OnGameConnectionFailed);
        var gameNet = GetNode<Node>("/root/AltoriaGameNet");
        if (!gameNet.IsConnected("connection_failed", _gameConnectionFailedCallable))
            gameNet.Connect("connection_failed", _gameConnectionFailedCallable);
        if (Api.IsAuthenticated) ShowDashboard();
        else ShowAuthentication();
    }

    public override void _ExitTree()
    {
        var gameNet = GetNodeOrNull<Node>("/root/AltoriaGameNet");
        if (gameNet != null && gameNet.IsConnected("connection_failed", _gameConnectionFailedCallable))
            gameNet.Disconnect("connection_failed", _gameConnectionFailedCallable);
    }

    private void OnGameConnectionFailed(string reason)
    {
        Show();
        SetStatus("Could not join experience: " + reason);
    }

    private void ClearLegacyPlatformSession()
    {
        var legacyPlatform = GetNodeOrNull<Node>("/root/AltoriaPlatform");
        if (legacyPlatform == null) return;
        legacyPlatform.Set("token", string.Empty);
        legacyPlatform.Set("user", new Dictionary());
        legacyPlatform.Call("save_settings");
    }

    private void BuildChrome()
    {
        var background = new ColorRect { Color = new Color("#101522"), MouseFilter = Control.MouseFilterEnum.Ignore };
        background.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.FullRect);
        AddChild(background);

        var outer = new VBoxContainer { AnchorRight = 1, AnchorBottom = 1, OffsetLeft = 22, OffsetRight = -22, OffsetTop = 18, OffsetBottom = -18 };
        AddChild(outer);
        var header = new HBoxContainer();
        outer.AddChild(header);
        var title = new Label { Text = "ALTORIAPLAY  /  PLATFORM" };
        title.AddThemeFontSizeOverride("font_size", 24);
        header.AddChild(title);
        var spacer = new Control { SizeFlagsHorizontal = Control.SizeFlags.ExpandFill };
        header.AddChild(spacer);
        _status = new Label { Text = Api.IsAuthenticated ? "Authenticated" : "Signed out" };
        header.AddChild(_status);
        outer.AddChild(new HSeparator());

        var body = new HBoxContainer { SizeFlagsVertical = Control.SizeFlags.ExpandFill };
        outer.AddChild(body);
        var navigation = new VBoxContainer { CustomMinimumSize = new Vector2(190, 0) };
        body.AddChild(navigation);
        AddNavigationButton(navigation, "Dashboard", ShowDashboard);
        AddNavigationButton(navigation, "My profile", ShowProfile);
        AddNavigationButton(navigation, "Friends", ShowFriends);
        AddNavigationButton(navigation, "Groups", ShowGroups);
        AddNavigationButton(navigation, "Platform chat", ShowChats);
        AddNavigationButton(navigation, "Inventory / avatar", ShowInventory);
        AddNavigationButton(navigation, "Catalog / Bricks", ShowCatalog);
        AddNavigationButton(navigation, "Games", ShowGames);
        AddNavigationButton(navigation, "Forums", ShowForums);
        AddNavigationButton(navigation, "Account settings", ShowSettings);
        AddNavigationButton(navigation, "Administration", ShowAdministration);
        AddNavigationButton(navigation, "Sign out", async () => { await Api.LogoutAsync(); ClearLegacyPlatformSession(); ShowAuthentication(); });
        AddNavigationButton(navigation, "Return to launcher", ReturnToLauncher);

        var scroll = new ScrollContainer { SizeFlagsHorizontal = Control.SizeFlags.ExpandFill, SizeFlagsVertical = Control.SizeFlags.ExpandFill };
        body.AddChild(scroll);
        _page = new VBoxContainer { SizeFlagsHorizontal = Control.SizeFlags.ExpandFill, SizeFlagsVertical = Control.SizeFlags.ExpandFill };
        scroll.AddChild(_page);
    }

    private void AddNavigationButton(VBoxContainer parent, string text, Action action)
    {
        var button = new Button { Text = text, CustomMinimumSize = new Vector2(174, 36) };
        button.Pressed += action;
        parent.AddChild(button);
    }

    private void ClearPage()
    {
        foreach (var child in _page.GetChildren()) child.QueueFree();
    }

    private void Heading(string text, string? detail = null)
    {
        ClearPage();
        var title = new Label { Text = text };
        title.AddThemeFontSizeOverride("font_size", 28);
        _page.AddChild(title);
        if (!string.IsNullOrWhiteSpace(detail)) AddText(detail);
    }

    private void AddText(string text)
    {
        var label = new Label { Text = text, AutowrapMode = TextServer.AutowrapMode.WordSmart, SizeFlagsHorizontal = Control.SizeFlags.ExpandFill };
        _page.AddChild(label);
    }

    private LineEdit AddInput(string placeholder, bool secret = false)
    {
        var line = new LineEdit { PlaceholderText = placeholder, Secret = secret, SizeFlagsHorizontal = Control.SizeFlags.ExpandFill };
        _page.AddChild(line);
        return line;
    }

    private TextEdit AddEditor(string placeholder, string text = "", int minHeight = 120)
    {
        var editor = new TextEdit { PlaceholderText = placeholder, Text = text, CustomMinimumSize = new Vector2(0, minHeight), SizeFlagsHorizontal = Control.SizeFlags.ExpandFill };
        _page.AddChild(editor);
        return editor;
    }

    private Button AddButton(string text, Action action)
    {
        var button = new Button { Text = text, CustomMinimumSize = new Vector2(0, 34) };
        button.Pressed += action;
        _page.AddChild(button);
        return button;
    }

    private HBoxContainer AddRow() { var row = new HBoxContainer { SizeFlagsHorizontal = Control.SizeFlags.ExpandFill }; _page.AddChild(row); return row; }
    private static Button RowButton(Container parent, string text, Action action)
    {
        var button = new Button { Text = text };
        button.Pressed += action;
        parent.AddChild(button);
        return button;
    }

    private void SetStatus(string message)
    {
        _status.Text = message;
    }

    private static Dictionary Data(Dictionary result) => AltoriaPlayApi.UnwrapData(result);
    private static string TextValue(Dictionary data, string key, string fallback = "") =>
        data.ContainsKey(key) && data[key].VariantType != Variant.Type.Nil ? data[key].ToString() : fallback;
    private static long LongValue(Dictionary data, string key, long fallback = 0) =>
        data.ContainsKey(key) ? data[key].AsInt64() : fallback;
    private static string JsonText(Variant value) => Json.Stringify(value, "  ");
    private static Godot.Collections.Array Rows(Dictionary result, params string[] keys) => AltoriaPlayApi.GetRows(result["data"], keys);
    private static Dictionary AsDictionary(Variant item) => item.VariantType == Variant.Type.Dictionary ? item.AsGodotDictionary() : new Dictionary();
    private static string Error(Dictionary result) => result.ContainsKey("error") ? result["error"].AsString() : "Request failed";

    private void ShowAuthentication()
    {
        _status.Text = "Signed out";
        Heading("Welcome to AltoriaPlay", "Sign in or create your account to access friends, groups, inventory, chat and games.");
        var api = AddInput("Backend URL (for example https://api.example.com)");
        api.Text = Api.ApiBaseUrl;
        AddButton("Save backend URL", () => { Api.SetApiBaseUrl(api.Text); SetStatus("Backend URL saved"); });
        var username = AddInput("Username");
        var email = AddInput("Email (registration only)");
        var password = AddInput("Password", secret: true);
        var feedback = new Label { AutowrapMode = TextServer.AutowrapMode.WordSmart };
        _page.AddChild(feedback);
        AddButton("Sign in", async () =>
        {
            var result = await Api.LoginAsync(username.Text.Trim(), password.Text);
            feedback.Text = result["ok"].AsBool() ? "Signed in successfully." : Error(result);
            if (result["ok"].AsBool()) { _status.Text = "Authenticated"; ShowDashboard(); }
        });
        AddButton("Create account", async () =>
        {
            var result = await Api.RegisterAsync(username.Text.Trim(), password.Text, email.Text.Trim());
            feedback.Text = result["ok"].AsBool() ? "Account created. Sign in to continue." : Error(result);
        });
        AddButton("Return to launcher", ReturnToLauncher);
    }

    private async void ShowDashboard()
    {
        Heading("Your AltoriaPlay", "A single C# client for the documented AltoriaPlay backend. Account permissions, visibility and transactions are enforced by the server.");
        if (!Api.IsAuthenticated)
        {
            AddButton("Sign in", ShowAuthentication);
            return;
        }
        _status.Text = "Authenticated";
        AddText("Signed in as: " + TextValue(Api.CurrentUser, "username", "AltoriaPlay user"));
        AddButton("Refresh account", async () =>
        {
            var result = await Api.RefreshCurrentUserAsync();
            if (result["ok"].AsBool()) { SetStatus("Account refreshed"); ShowDashboard(); }
            else SetStatus(Error(result));
        });
        var wallet = await Api.GetWalletAsync();
        AddText("Wallet: " + (wallet["ok"].AsBool() ? JsonText(wallet["data"]) : Error(wallet)));
        var features = await Api.GetFeatureFlagsAsync();
        AddText("Feature flags: " + (features["ok"].AsBool() ? JsonText(features["data"]) : Error(features)));
    }

    private void ShowProfile()
    {
        _ = LoadProfileAsync();
    }
    private async Task LoadProfileAsync()
    {
        Heading("My profile", "Extended profile data includes privacy-filtered statistics, friends and groups.");
        var result = await Api.GetMyProfileAsync();
        var data = Data(result);
        if (!result["ok"].AsBool()) { AddText(Error(result)); return; }
        AddText(JsonText(result["data"]));
        var displayName = AddInput("Display name"); displayName.Text = TextValue(data, "display_name");
        var bio = AddEditor("Biography", TextValue(data, "bio"), 100);
        var avatar = AddInput("Avatar URL"); avatar.Text = TextValue(data, "avatar_url");
        var banner = AddInput("Profile banner URL"); banner.Text = TextValue(data, "profile_banner_url");
        var website = AddInput("Website"); website.Text = TextValue(data, "website");
        AddButton("Save profile", async () =>
        {
            var update = await Api.UpdateMyProfileAsync(new Dictionary
            {
                ["display_name"] = displayName.Text, ["bio"] = bio.Text,
                ["avatar_url"] = avatar.Text, ["profile_banner_url"] = banner.Text, ["website"] = website.Text
            });
            SetStatus(update["ok"].AsBool() ? "Profile saved" : Error(update));
            if (update["ok"].AsBool()) await LoadProfileAsync();
        });
    }

    private void ShowFriends() => _ = LoadFriendsAsync();
    private async Task LoadFriendsAsync()
    {
        Heading("Friends and friend requests", "Presence and visibility shown here follow each account's privacy settings.");
        var userId = AddInput("User ID to add as a friend / view profile");
        AddButton("View public profile", async () =>
        {
            if (long.TryParse(userId.Text, out var publicId) && publicId > 0) await ShowPublicProfileAsync(publicId);
            else SetStatus("Enter a valid user ID");
        });
        AddButton("Send friend request", async () =>
        {
            if (!long.TryParse(userId.Text, out var id) || id <= 0) { SetStatus("Enter a valid user ID"); return; }
            var sent = await Api.SendFriendRequestAsync(id);
            SetStatus(sent["ok"].AsBool() ? "Friend request sent" : Error(sent));
        });
        AddButton("Reload friends and requests", () => _ = LoadFriendsAsync());
        AddText("Friends");
        var friends = await Api.ListFriendsAsync();
        if (!friends["ok"].AsBool()) AddText(Error(friends));
        foreach (var item in Rows(friends, "friends", "data"))
        {
            var person = AsDictionary(item);
            var row = AddRow();
            row.AddChild(new Label { Text = $"{TextValue(person, "display_name", TextValue(person, "username", "User"))}  ·  presence {TextValue(person, "presence", "unknown")}", SizeFlagsHorizontal = Control.SizeFlags.ExpandFill });
            var id = LongValue(person, "id", LongValue(person, "user_id"));
            RowButton(row, "Profile", () => _ = ShowPublicProfileAsync(id));
        }
        AddText("Incoming requests");
        var requests = await Api.ListFriendRequestsAsync();
        if (!requests["ok"].AsBool()) AddText(Error(requests));
        foreach (var item in Rows(requests, "requests", "friend_requests", "data"))
        {
            var request = AsDictionary(item);
            var id = LongValue(request, "id");
            var row = AddRow();
            row.AddChild(new Label { Text = TextValue(request, "from_username", TextValue(request, "username", "User request")), SizeFlagsHorizontal = Control.SizeFlags.ExpandFill });
            RowButton(row, "Accept", async () => { var r = await Api.AcceptFriendRequestAsync(id); SetStatus(r["ok"].AsBool() ? "Request accepted" : Error(r)); await LoadFriendsAsync(); });
            RowButton(row, "Decline", async () => { var r = await Api.DeclineFriendRequestAsync(id); SetStatus(r["ok"].AsBool() ? "Request declined" : Error(r)); await LoadFriendsAsync(); });
        }
    }

    private async Task ShowPublicProfileAsync(long userId)
    {
        Heading("Public profile");
        var result = await Api.GetUserProfileAsync(userId);
        AddText(result["ok"].AsBool() ? JsonText(result["data"]) : Error(result));
    }

    private void ShowGroups() => _ = LoadGroupsAsync();
    private async Task LoadGroupsAsync()
    {
        Heading("Groups", "Create groups, manage membership and roles, invite members, write on group walls and publish announcements.");
        var name = AddInput("New group name");
        var description = AddInput("Group description");
        AddButton("Create group", async () =>
        {
            var created = await Api.CreateGroupAsync(new Dictionary { ["name"] = name.Text, ["description"] = description.Text });
            SetStatus(created["ok"].AsBool() ? "Group created" : Error(created));
            if (created["ok"].AsBool()) await LoadGroupsAsync();
        });
        AddButton("My group invitations", async () =>
        {
            var invites = await Api.GetMyGroupInvitesAsync();
            if (!invites["ok"].AsBool()) { AddText(Error(invites)); return; }
            foreach (var inviteVariant in Rows(invites, "invites", "groups"))
            {
                var invite = AsDictionary(inviteVariant);
                var inviteGroupId = LongValue(invite, "group_id", LongValue(invite, "id"));
                var inviteRow = AddRow();
                inviteRow.AddChild(new Label { Text = TextValue(invite, "group_name", $"Group #{inviteGroupId}"), SizeFlagsHorizontal = Control.SizeFlags.ExpandFill });
                RowButton(inviteRow, "Accept", async () => { var accepted = await Api.AcceptGroupInviteAsync(inviteGroupId); SetStatus(accepted["ok"].AsBool() ? "Group invitation accepted" : Error(accepted)); await LoadGroupsAsync(); });
            }
            AddText("Invitations: " + JsonText(invites["data"]));
        });
        var result = await Api.ListGroupsAsync();
        if (!result["ok"].AsBool()) AddText(Error(result));
        foreach (var item in Rows(result, "groups", "data"))
        {
            var group = AsDictionary(item);
            var id = LongValue(group, "id");
            var row = AddRow();
            row.AddChild(new Label { Text = $"{TextValue(group, "name", "Group")}  ·  ID {id}", SizeFlagsHorizontal = Control.SizeFlags.ExpandFill });
            RowButton(row, "Open", () => _ = LoadGroupAsync(id));
        }
    }

    private async Task LoadGroupAsync(long groupId)
    {
        _activeGroupId = groupId;
        Heading($"Group #{groupId}", "Group details, roles, membership, wall and announcements.");
        var details = await Api.GetGroupAsync(groupId);
        AddText(details["ok"].AsBool() ? JsonText(details["data"]) : Error(details));
        var controls = AddRow();
        RowButton(controls, "Join", async () => { var r = await Api.JoinGroupAsync(groupId); SetStatus(r["ok"].AsBool() ? "Joined group" : Error(r)); });
        RowButton(controls, "Leave", async () => { var r = await Api.LeaveGroupAsync(groupId); SetStatus(r["ok"].AsBool() ? "Left group" : Error(r)); });
        RowButton(controls, "Roles", async () => { var r = await Api.ListGroupRolesAsync(groupId); AddText("Roles: " + (r["ok"].AsBool() ? JsonText(r["data"]) : Error(r))); });
        var target = AddInput("User ID for invite / moderation");
        AddButton("Invite member", async () => { if (long.TryParse(target.Text, out var id)) { var r = await Api.InviteGroupMemberAsync(groupId, id); SetStatus(r["ok"].AsBool() ? "Invitation sent" : Error(r)); } });
        var assignRole = AddInput("Role name for the selected user");
        AddButton("Assign member role", async () => { if (long.TryParse(target.Text, out var id)) { var r = await Api.SetGroupMemberRoleAsync(groupId, id, assignRole.Text.Trim()); SetStatus(r["ok"].AsBool() ? "Member role updated" : Error(r)); } });
        AddButton("Remove member", async () => { if (long.TryParse(target.Text, out var id)) { var r = await Api.RemoveGroupMemberAsync(groupId, id); SetStatus(r["ok"].AsBool() ? "Member removed" : Error(r)); } });
        var banReason = AddInput("Ban reason (optional)");
        AddButton("Ban member", async () => { if (long.TryParse(target.Text, out var id)) { var r = await Api.BanGroupMemberAsync(groupId, id, new Dictionary { ["reason"] = banReason.Text }); SetStatus(r["ok"].AsBool() ? "Member banned" : Error(r)); } });
        AddButton("Unban member", async () => { if (long.TryParse(target.Text, out var id)) { var r = await Api.UnbanGroupMemberAsync(groupId, id); SetStatus(r["ok"].AsBool() ? "Member unbanned" : Error(r)); } });
        AddButton("Transfer ownership to selected member", async () => { if (long.TryParse(target.Text, out var id)) { var r = await Api.TransferGroupOwnershipAsync(groupId, id); SetStatus(r["ok"].AsBool() ? "Group ownership transferred" : Error(r)); } });
        var roleName = AddInput("New custom role name");
        var rolePermissions = AddEditor("Role permissions JSON", "{\"invite_members\":true}", 75);
        AddButton("Create custom role", async () => { var p = Json.ParseString(rolePermissions.Text); if (p.VariantType != Variant.Type.Dictionary) { SetStatus("Permissions must be a JSON object"); return; } var r = await Api.CreateGroupRoleAsync(groupId, new Dictionary { ["name"] = roleName.Text, ["permissions"] = p.AsGodotDictionary() }); SetStatus(r["ok"].AsBool() ? "Role created" : Error(r)); });
        var joinPolicy = AddInput("Group join policy: open / invite_only / closed");
        var maxMembers = AddInput("Maximum members (optional)");
        AddButton("Update group config", async () =>
        {
            var cfg = new Dictionary();
            if (!string.IsNullOrWhiteSpace(joinPolicy.Text)) cfg["join_policy"] = joinPolicy.Text.Trim();
            if (int.TryParse(maxMembers.Text, out var max) && max >= 0) cfg["max_members"] = max;
            if (cfg.Count == 0) { SetStatus("Enter a join policy and/or maximum member count"); return; }
            var r = await Api.UpdateGroupConfigAsync(groupId, cfg);
            SetStatus(r["ok"].AsBool() ? "Group configuration updated" : Error(r));
        });
        var groupName = AddInput("New group name (optional)");
        var groupDescription = AddInput("New group description (optional)");
        AddButton("Update group details", async () =>
        {
            var changes = new Dictionary();
            if (!string.IsNullOrWhiteSpace(groupName.Text)) changes["name"] = groupName.Text.Trim();
            if (!string.IsNullOrWhiteSpace(groupDescription.Text)) changes["description"] = groupDescription.Text;
            if (changes.Count == 0) { SetStatus("Enter a group name and/or description"); return; }
            var r = await Api.UpdateGroupSettingsAsync(groupId, changes);
            SetStatus(r["ok"].AsBool() ? "Group details updated" : Error(r));
        });
        AddButton("Refresh wall and announcements", () => _ = LoadGroupContentAsync(groupId));
        var wallText = AddEditor("Write a group wall post", "", 90);
        AddButton("Post to wall", async () => { var r = await Api.CreateGroupWallPostAsync(groupId, wallText.Text); SetStatus(r["ok"].AsBool() ? "Wall post created" : Error(r)); await LoadGroupContentAsync(groupId); });
        var announcementTitle = AddInput("Announcement title");
        var announcementBody = AddEditor("Announcement body", "", 90);
        AddButton("Publish announcement", async () => { var r = await Api.CreateGroupAnnouncementAsync(groupId, announcementTitle.Text, announcementBody.Text); SetStatus(r["ok"].AsBool() ? "Announcement published" : Error(r)); await LoadGroupContentAsync(groupId); });
        await LoadGroupContentAsync(groupId);
        AddButton("Back to groups", ShowGroups);
    }

    private async Task LoadGroupContentAsync(long groupId)
    {
        var wall = await Api.GetGroupWallAsync(groupId);
        AddText("Group wall: " + (wall["ok"].AsBool() ? JsonText(wall["data"]) : Error(wall)));
        var announcements = await Api.GetGroupAnnouncementsAsync(groupId);
        AddText("Announcements: " + (announcements["ok"].AsBool() ? JsonText(announcements["data"]) : Error(announcements)));
    }

    private void ShowChats() => _ = LoadChatsAsync();
    private async Task LoadChatsAsync()
    {
        Heading("Platform chat", "Direct messages and group conversations are authorized by backend friendship and privacy rules.");
        var target = AddInput("User ID for direct message");
        AddButton("Open direct message", async () =>
        {
            if (!long.TryParse(target.Text, out var id) || id <= 0) { SetStatus("Enter a valid user ID"); return; }
            var opened = await Api.OpenDirectMessageAsync(id);
            if (!opened["ok"].AsBool()) { SetStatus(Error(opened)); return; }
            var data = Data(opened); var chatId = LongValue(data, "id", LongValue(data, "chat_id"));
            if (chatId > 0) await LoadChatAsync(chatId);
        });
        var groupName = AddInput("New group chat name");
        var memberIds = AddInput("Member user IDs (comma-separated)");
        AddButton("Create group chat", async () =>
        {
            var members = new Godot.Collections.Array();
            foreach (var token in memberIds.Text.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
                if (long.TryParse(token, out var id) && id > 0) members.Add(id);
            var created = await Api.CreateGroupChatAsync(new Dictionary { ["name"] = groupName.Text, ["members"] = members });
            SetStatus(created["ok"].AsBool() ? "Group chat created" : Error(created));
            if (created["ok"].AsBool()) { var data = Data(created); await LoadChatAsync(LongValue(data, "id")); }
        });
        var result = await Api.ListChatsAsync();
        if (!result["ok"].AsBool()) AddText(Error(result));
        foreach (var item in Rows(result, "chats", "data"))
        {
            var chat = AsDictionary(item); var id = LongValue(chat, "id");
            var row = AddRow();
            row.AddChild(new Label { Text = $"Chat #{id} · {TextValue(chat, "name", TextValue(chat, "kind", "Conversation"))}", SizeFlagsHorizontal = Control.SizeFlags.ExpandFill });
            RowButton(row, "Open", () => _ = LoadChatAsync(id));
        }
    }

    private async Task LoadChatAsync(long chatId)
    {
        _activeChatId = chatId;
        Heading($"Conversation #{chatId}");
        var messages = await Api.GetChatMessagesAsync(chatId);
        AddText(messages["ok"].AsBool() ? JsonText(messages["data"]) : Error(messages));
        var composer = AddInput("Write a message");
        AddButton("Send message", async () =>
        {
            if (string.IsNullOrWhiteSpace(composer.Text)) return;
            var sent = await Api.SendChatMessageAsync(chatId, composer.Text);
            SetStatus(sent["ok"].AsBool() ? "Message sent" : Error(sent));
            if (sent["ok"].AsBool()) await LoadChatAsync(chatId);
        });
        var inviteUser = AddInput("User ID to invite to this group chat");
        AddButton("Invite friend", async () =>
        {
            if (long.TryParse(inviteUser.Text, out var id)) { var r = await Api.InviteToGroupChatAsync(chatId, id); SetStatus(r["ok"].AsBool() ? "Invitation sent" : Error(r)); }
        });
        AddButton("Back to chats", ShowChats);
    }

    private void ShowInventory() => _ = LoadInventoryAsync();
    private async Task LoadInventoryAsync()
    {
        Heading("Inventory and avatar", "Inventory ownership and equipped items are managed by the backend.");
        var userId = LongValue(Api.CurrentUser, "id");
        var inventory = await Api.GetUserInventoryAsync(userId);
        AddText("Inventory: " + (inventory["ok"].AsBool() ? JsonText(inventory["data"]) : Error(inventory)));
        var categories = await Api.GetInventoryCategoriesAsync();
        AddText("Inventory categories: " + (categories["ok"].AsBool() ? JsonText(categories["data"]) : Error(categories)));
        var avatarCategories = await Api.GetAvatarCategoriesAsync();
        AddText("Avatar categories: " + (avatarCategories["ok"].AsBool() ? JsonText(avatarCategories["data"]) : Error(avatarCategories)));
        var avatar = await Api.GetMyAvatarAsync();
        AddText("Current avatar: " + (avatar["ok"].AsBool() ? JsonText(avatar["data"]) : Error(avatar)));
        var itemId = AddInput("Owned catalog item ID to wear");
        AddButton("Wear item", async () => { if (long.TryParse(itemId.Text, out var id)) { var r = await Api.WearAvatarItemAsync(id); SetStatus(r["ok"].AsBool() ? "Item equipped" : Error(r)); } });
        AddButton("Remove worn item", async () => { if (long.TryParse(itemId.Text, out var id)) { var r = await Api.RemoveAvatarItemAsync(id); SetStatus(r["ok"].AsBool() ? "Item removed" : Error(r)); } });
        var colors = AddEditor("Body color changes as JSON object", "{}", 90);
        AddButton("Save body colors", async () =>
        {
            var parsed = Json.ParseString(colors.Text);
            if (parsed.VariantType != Variant.Type.Dictionary) { SetStatus("Body colors must be a JSON object"); return; }
            var r = await Api.UpdateBodyColorsAsync(parsed.AsGodotDictionary()); SetStatus(r["ok"].AsBool() ? "Body colors updated" : Error(r));
        });
    }

    private void ShowCatalog() => _ = LoadCatalogAsync();
    private async Task LoadCatalogAsync()
    {
        Heading("Catalog and Bricks", "Catalog purchases are priced, authorized and committed by the platform backend.");
        var wallet = await Api.GetWalletAsync();
        AddText("Wallet: " + (wallet["ok"].AsBool() ? JsonText(wallet["data"]) : Error(wallet)));
        AddButton("Transaction history", async () => { var t = await Api.GetTransactionsAsync(); AddText("Transactions: " + (t["ok"].AsBool() ? JsonText(t["data"]) : Error(t))); });
        var code = AddInput("Redeem code");
        AddButton("Redeem code", async () => { var r = await Api.RedeemCodeAsync(code.Text.Trim()); SetStatus(r["ok"].AsBool() ? "Code redeemed" : Error(r)); });
        var catalog = await Api.ListCatalogAsync();
        if (!catalog["ok"].AsBool()) AddText(Error(catalog));
        foreach (var item in Rows(catalog, "items", "catalog", "data"))
        {
            var rowData = AsDictionary(item); var id = LongValue(rowData, "id");
            var row = AddRow();
            row.AddChild(new Label { Text = $"{TextValue(rowData, "name", "Catalog item")} · {TextValue(rowData, "price", "price unavailable")}", SizeFlagsHorizontal = Control.SizeFlags.ExpandFill });
            RowButton(row, "Details", async () => { var r = await Api.GetCatalogItemAsync(id); AddText(r["ok"].AsBool() ? JsonText(r["data"]) : Error(r)); });
            RowButton(row, "Purchase", async () => { var r = await Api.PurchaseCatalogItemAsync(id); SetStatus(r["ok"].AsBool() ? "Purchase completed" : Error(r)); });
        }
    }

    private void ShowGames() => _ = LoadGamesAsync();
    private async Task LoadGamesAsync()
    {
        Heading("Games", "Discover published games, create experiences and request matchmaking. The backend returns a short-lived, single-use join ticket.");
        var name = AddInput("New game name");
        var description = AddInput("Game description");
        AddButton("Create game", async () => { var r = await Api.CreateGameAsync(name.Text, description.Text); SetStatus(r["ok"].AsBool() ? "Game created" : Error(r)); await LoadGamesAsync(); });
        AddButton("My games", async () => { var r = await Api.ListMyGamesAsync(); AddText(r["ok"].AsBool() ? JsonText(r["data"]) : Error(r)); });
        var result = await Api.ListGamesAsync();
        if (!result["ok"].AsBool()) AddText(Error(result));
        foreach (var item in Rows(result, "games", "data"))
        {
            var game = AsDictionary(item); var id = LongValue(game, "id");
            var row = AddRow();
            row.AddChild(new Label { Text = $"{TextValue(game, "name", "Experience")}  ·  #{id}", SizeFlagsHorizontal = Control.SizeFlags.ExpandFill });
            RowButton(row, "Details", async () => { var r = await Api.GetGameAsync(id); AddText(r["ok"].AsBool() ? JsonText(r["data"]) : Error(r)); });
            RowButton(row, "Play", async () => await PlayGameAsync(id));
        }
    }

    private async Task PlayGameAsync(long gameId)
    {
        SetStatus("Requesting an ENet matchmaking ticket...");
        var joined = await Api.RequestGameJoinAsync(gameId, "enet");
        if (!joined["ok"].AsBool())
        {
            SetStatus(Error(joined));
            return;
        }

        var matchData = Data(joined);
        if (!matchData.ContainsKey("ticket") || !matchData.ContainsKey("server"))
        {
            SetStatus("The backend response did not contain a server and join ticket.");
            return;
        }

        // The current 3D/ENet runtime is retained from the supplied project. Pass the
        // in-memory C# session to its GDScript presence adapter without persisting it.
        var legacyPlatform = GetNode<Node>("/root/AltoriaPlatform");
        legacyPlatform.Set("api_base", Api.ApiBaseUrl);
        legacyPlatform.Set("token", Api.Token);
        var runtimeUser = Api.CurrentUser.Duplicate(true);
        runtimeUser["current_game_id"] = gameId;
        legacyPlatform.Set("user", runtimeUser);

        var gameNet = GetNode<Node>("/root/AltoriaGameNet");
        var connectError = (Error)gameNet.Call("connect_to_match", matchData).AsInt64();
        if (connectError != Error.Ok)
        {
            SetStatus("ENet connection could not start: " + connectError);
            return;
        }

        SetStatus("Connecting to the dedicated server. The game presence lease starts after the server redeems the ticket.");
        Hide();
    }

    private void ShowForums() => _ = LoadForumsAsync();
    private async Task LoadForumsAsync()
    {
        Heading("Forums", "Community forums, posts and replies.");
        var result = await Api.ListForumsAsync();
        if (!result["ok"].AsBool()) AddText(Error(result));
        foreach (var item in Rows(result, "forums", "data"))
        {
            var forum = AsDictionary(item); var id = LongValue(forum, "id");
            var row = AddRow();
            row.AddChild(new Label { Text = $"{TextValue(forum, "name", "Forum")} · #{id}", SizeFlagsHorizontal = Control.SizeFlags.ExpandFill });
            RowButton(row, "Posts", async () => { _activeForumId = id; var posts = await Api.ListForumPostsAsync(id); AddText(posts["ok"].AsBool() ? JsonText(posts["data"]) : Error(posts)); });
        }
        var newTitle = AddInput("New forum title (admin)");
        var newForumDescription = AddInput("New forum description");
        AddButton("Create forum", async () => { var r = await Api.CreateForumAsync(new Dictionary { ["name"] = newTitle.Text, ["description"] = newForumDescription.Text }); SetStatus(r["ok"].AsBool() ? "Forum created" : Error(r)); });
        var postTitle = AddInput("Post title");
        var postBody = AddEditor("Post body", "", 100);
        AddButton("Create post in selected forum", async () => { if (_activeForumId <= 0) { SetStatus("Select a forum first"); return; } var r = await Api.CreateForumPostAsync(_activeForumId, new Dictionary { ["title"] = postTitle.Text, ["body"] = postBody.Text }); SetStatus(r["ok"].AsBool() ? "Post created" : Error(r)); });
        var replyId = AddInput("Post ID to reply to");
        var replyBody = AddInput("Reply text");
        AddButton("Reply to post", async () => { if (long.TryParse(replyId.Text, out var id)) { var r = await Api.ReplyToForumPostAsync(id, new Dictionary { ["body"] = replyBody.Text }); SetStatus(r["ok"].AsBool() ? "Reply created" : Error(r)); } });
    }

    private void ShowSettings() => _ = LoadSettingsAsync();
    private async Task LoadSettingsAsync()
    {
        Heading("Account and privacy settings", "The backend accepts partial updates. Use the supported enums described in altoriaplay/README.md.");
        var result = await Api.GetMySettingsAsync();
        var editor = AddEditor("Settings JSON", result["ok"].AsBool() ? JsonText(result["data"]) : "{}", 280);
        if (!result["ok"].AsBool()) AddText(Error(result));
        AddButton("Save settings JSON", async () =>
        {
            var parsed = Json.ParseString(editor.Text);
            if (parsed.VariantType != Variant.Type.Dictionary) { SetStatus("Settings must be a JSON object"); return; }
            var r = await Api.UpdateMySettingsAsync(parsed.AsGodotDictionary()); SetStatus(r["ok"].AsBool() ? "Settings saved" : Error(r));
        });
        AddText("Account details");
        var currentPasswordForAccount = AddInput("Current password to change username/email", secret: true);
        var newUsername = AddInput("New username (optional)");
        var newEmail = AddInput("New email (optional)");
        AddButton("Update account", async () =>
        {
            var r = await Api.UpdateAccountAsync(currentPasswordForAccount.Text, newUsername.Text.Trim(), newEmail.Text.Trim());
            SetStatus(r["ok"].AsBool() ? "Account updated" : Error(r));
        });
        var currentPassword = AddInput("Current password", secret: true);
        var newPassword = AddInput("New password", secret: true);
        AddButton("Change password", async () =>
        {
            var r = await Api.ChangePasswordAsync(currentPassword.Text, newPassword.Text);
            if (r["ok"].AsBool()) { Api.ClearSession(); ClearLegacyPlatformSession(); ShowAuthentication(); SetStatus("Password changed. Sign in again because existing sessions were revoked."); }
            else SetStatus(Error(r));
        });
    }

    private void ShowAdministration() => _ = LoadAdministrationAsync();
    private async Task LoadAdministrationAsync()
    {
        Heading("Platform administration", "These controls are shown to authenticated users, but only server-authorized administrators can use them.");
        var settings = await Api.GetPlatformSettingsAsync();
        AddText("Platform settings: " + (settings["ok"].AsBool() ? JsonText(settings["data"]) : Error(settings)));
        var editor = AddEditor("Platform settings JSON", settings["ok"].AsBool() ? JsonText(settings["data"]) : "{}", 160);
        AddButton("Update platform settings", async () => { var p = Json.ParseString(editor.Text); if (p.VariantType != Variant.Type.Dictionary) { SetStatus("Settings must be a JSON object"); return; } var r = await Api.UpdatePlatformSettingsAsync(p.AsGodotDictionary()); SetStatus(r["ok"].AsBool() ? "Platform settings updated" : Error(r)); });
        var admins = await Api.ListPlatformAdminsAsync();
        AddText("Administrators: " + (admins["ok"].AsBool() ? JsonText(admins["data"]) : Error(admins)));
        var adminId = AddInput("User ID to grant/revoke admin");
        var row = AddRow();
        RowButton(row, "Grant", async () => { if (long.TryParse(adminId.Text, out var id)) { var r = await Api.GrantPlatformAdminAsync(id); SetStatus(r["ok"].AsBool() ? "Admin granted" : Error(r)); } });
        RowButton(row, "Revoke", async () => { if (long.TryParse(adminId.Text, out var id)) { var r = await Api.RevokePlatformAdminAsync(id); SetStatus(r["ok"].AsBool() ? "Admin revoked" : Error(r)); } });
    }

    private void ReturnToLauncher()
    {
        var launcher = GetTree().Root.GetNodeOrNull<Control>("AltoriaPlay");
        if (launcher != null) launcher.Show();
        QueueFree();
    }
}

#nullable enable
using Godot;
using System;
using System.Collections.Generic;
using System.Text.Json;
using System.Threading.Tasks;

namespace AltoriaPlay;

public partial class Main
{
    private string _publicProfilesLastQuery = "";

    private async Task BuildOwnProfilePageAsync()
    {
        ClearPage();
        var result = await GetMyProfileAsync();
        if (!result.Ok)
        {
            var fallback = await GetMeAsync();
            if (!fallback.Ok)
            {
                AddSectionHeader("Mi perfil");
                AddError("No se pudo cargar tu perfil: " + result.Error);
                return;
            }
            result = fallback;
        }

        var account = await GetMeAsync();
        await RenderProfileDetailsAsync(result.Data, true, account.Ok ? account.Data : User);
    }

    private Task BuildPublicProfilesNavPage() => BuildPublicProfilesPage(_publicProfilesLastQuery);

    private async Task BuildPublicProfilesPage(string query)
    {
        _publicProfilesLastQuery = query ?? "";
        ClearPage();
        AddSectionHeader("Perfiles públicos");
        if (_pageContainer == null) return;

        _pageContainer.AddChild(new Label
        {
            Text = "Busca por nombre de usuario o introduce directamente un ID. Al abrir una ficha, el cliente consulta GET /users/{id}/profile.",
            AutowrapMode = TextServer.AutowrapMode.WordSmart
        });
        var search = new LineEdit
        {
            Text = query,
            PlaceholderText = "@usuario o ID de usuario",
            SizeFlagsHorizontal = SizeFlags.ExpandFill
        };
        _pageContainer.AddChild(search);
        var searchButton = new Button { Text = "🔎 Buscar perfil" };
        searchButton.Pressed += async () => await BuildPublicProfilesPage(search.Text.Trim());
        _pageContainer.AddChild(searchButton);
        AddInfoRow("Compatibilidad API", "El backend Go no incluye /users/search. Para nombres se filtra GET /presence en el cliente; para IDs se consulta el perfil directamente. Importante: /presence no aplica profile_search_visibility por usuario, por lo que esa preferencia no puede garantizarse en el descubrimiento sin un filtro del lado Go.");

        var normalized = (query ?? string.Empty).Trim().TrimStart('@');
        if (normalized.Length == 0)
        {
            AddEmpty("Escribe un nombre de usuario o un ID para buscar.");
            return;
        }
        if (long.TryParse(normalized, out var directId) && directId > 0)
        {
            await ShowPublicProfileAsync(directId);
            return;
        }

        var directory = await GetPublicProfileDirectoryAsync();
        if (!directory.Ok)
        {
            AddError("No se pudo consultar el listado de usuarios de /presence: " + directory.Error + ". También puedes buscar por ID.");
            return;
        }
        var users = FindArray(directory.Data, "users", "items", "presence");
        if (users.ValueKind != JsonValueKind.Array)
        {
            AddError("La ruta /presence no devolvió un listado de usuarios reconocible. Prueba con un ID.");
            return;
        }

        var matches = 0;
        foreach (var entry in users.EnumerateArray())
        {
            var username = Str(entry, "username", "");
            if (username.Length == 0 || username.IndexOf(normalized, StringComparison.OrdinalIgnoreCase) < 0)
                continue;
            var id = Long(entry, "user_id", Long(entry, "id", 0));
            if (id <= 0) continue;
            var presence = entry.TryGetProperty("presence", out _)
                ? PresenceLabel(Int(entry, "presence", 0))
                : "Presencia no visible";
            AddCard("@" + username, $"ID: {id} · {presence}",
                ("Ver perfil", async () => await ShowPublicProfileAsync(id)));
            matches++;
            if (matches >= 60) break;
        }
        if (matches == 0) AddEmpty("No se encontraron coincidencias. Comprueba el nombre o busca mediante ID.");
        else AddInfoRow("Resultados", matches >= 60 ? "Se muestran los primeros 60 resultados coincidentes." : matches.ToString());
    }

    private async Task ShowPublicProfileAsync(long userId)
    {
        if (userId <= 0) { AddError("El ID de usuario no es válido."); return; }
        ClearPage();
        AddSectionHeader("Perfil público");
        var result = await GetUserProfileAsync(userId);
        if (!result.Ok)
        {
            AddError("No se pudo cargar el perfil público: " + result.Error);
            AddBackButton();
            return;
        }
        await RenderProfileDetailsAsync(result.Data, false);
        AddBackButton();
    }

    private async Task RenderProfileDetailsAsync(JsonElement data, bool isOwnProfile, JsonElement account = default)
    {
        ClearPage();
        var id = Long(data, "id", Long(data, "user_id", Long(account, "id", 0)));
        var username = Str(data, "username", Str(account, "username", "usuario"));
        var displayName = Str(data, "display_name", "");
        var avatarUrl = Str(data, "avatar_url", "");
        var bannerUrl = Str(data, "profile_banner_url", "");
        var website = Str(data, "website", "");

        AddSectionHeader(isOwnProfile ? "Mi perfil" : "Perfil de @" + username);
        if (!string.IsNullOrWhiteSpace(bannerUrl))
        {
            var fullBannerUrl = bannerUrl.StartsWith("http", StringComparison.OrdinalIgnoreCase)
                ? bannerUrl : ApiBase.TrimEnd('/') + bannerUrl;
            var bannerTexture = await DownloadTextureAsync(fullBannerUrl, false);
            if (bannerTexture != null && _pageContainer != null)
            {
                var banner = new TextureRect
                {
                    Texture = bannerTexture,
                    CustomMinimumSize = new Vector2(0, 150),
                    SizeFlagsHorizontal = SizeFlags.ExpandFill,
                    ExpandMode = TextureRect.ExpandModeEnum.IgnoreSize,
                    StretchMode = TextureRect.StretchModeEnum.KeepAspectCovered
                };
                _pageContainer.AddChild(banner);
            }
        }

        if (_pageContainer != null)
        {
            var heading = new HBoxContainer();
            heading.AddThemeConstantOverride("separation", 14);
            _pageContainer.AddChild(heading);
            heading.AddChild(await CreateImageBoxAsync(avatarUrl, 104));
            var identity = new VBoxContainer { SizeFlagsHorizontal = SizeFlags.ExpandFill };
            heading.AddChild(identity);
            var title = new Label { Text = string.IsNullOrWhiteSpace(displayName) ? "@" + username : displayName };
            title.AddThemeFontSizeOverride("font_size", 22);
            identity.AddChild(title);
            identity.AddChild(new Label { Text = "@" + username });
            identity.AddChild(new Label { Text = "ID: " + id });
        }

        AddSectionHeader("Información");
        AddInfoRow("Nombre de usuario", username);
        AddInfoRow("Display name", string.IsNullOrWhiteSpace(displayName) ? "No configurado" : displayName);
        AddInfoRow("Descripción", Str(data, "bio", "Sin descripción"));
        AddInfoRow("Fecha de creación", FormatCreatedAt(data));
        AddInfoRow("Estado de presencia", data.TryGetProperty("presence", out var presenceValue) && presenceValue.ValueKind == JsonValueKind.Number
            ? PresenceLabel(Int(data, "presence", 0)) : "Oculto por privacidad o no disponible");
        AddInfoRow("URL del avatar", string.IsNullOrWhiteSpace(avatarUrl) ? "No configurada" : avatarUrl);
        AddInfoRow("URL del banner", string.IsNullOrWhiteSpace(bannerUrl) ? "No configurada" : bannerUrl);
        AddInfoRow("Página web", string.IsNullOrWhiteSpace(website) ? "No configurada" : website);
        if (isOwnProfile)
            AddInfoRow("Correo electrónico", Str(account, "email", Str(User, "email", "No disponible")));

        if (!string.IsNullOrWhiteSpace(website) && website.StartsWith("http", StringComparison.OrdinalIgnoreCase))
            AddCard("Página web", website, ("Abrir web", () => { OS.ShellOpen(website); return Task.CompletedTask; }));
        if (!string.IsNullOrWhiteSpace(avatarUrl) && avatarUrl.StartsWith("http", StringComparison.OrdinalIgnoreCase))
            AddCard("Avatar", avatarUrl, ("Abrir imagen", () => { OS.ShellOpen(avatarUrl); return Task.CompletedTask; }));
        if (!string.IsNullOrWhiteSpace(bannerUrl) && bannerUrl.StartsWith("http", StringComparison.OrdinalIgnoreCase))
            AddCard("Banner", bannerUrl, ("Abrir imagen", () => { OS.ShellOpen(bannerUrl); return Task.CompletedTask; }));

        var statistics = data.ValueKind == JsonValueKind.Object && data.TryGetProperty("statistics", out var stats)
            ? stats : default;
        var hasFriendsCount = data.TryGetProperty("friends_count", out var friendsCountValue) && friendsCountValue.ValueKind == JsonValueKind.Number;
        var friendsCount = hasFriendsCount ? friendsCountValue.ToString() : Str(statistics, "friends", "No disponible por privacidad");
        AddSectionHeader("Amigos");
        AddInfoRow("Número de amigos", friendsCount);
        var friends = data.TryGetProperty("friends", out var friendsValue) && friendsValue.ValueKind == JsonValueKind.Array
            ? friendsValue : default;
        if (friends.ValueKind == JsonValueKind.Array)
        {
            if (friends.GetArrayLength() == 0) AddEmpty("Este usuario no tiene amigos visibles.");
            else
            {
                foreach (var friend in friends.EnumerateArray())
                {
                    var friendId = Long(friend, "id", Long(friend, "user_id", 0));
                    var friendName = Str(friend, "display_name", Str(friend, "username", "Usuario"));
                    var friendUsername = Str(friend, "username", friendName);
                    var friendPresence = friend.TryGetProperty("presence", out _)
                        ? PresenceLabel(Int(friend, "presence", 0)) : "Presencia oculta";
                    if (friendId > 0)
                        AddCard(friendName + " · @" + friendUsername, $"ID: {friendId} · {friendPresence}",
                            ("Ver perfil", async () => await ShowPublicProfileAsync(friendId)));
                    else AddCard(friendName, friendPresence);
                }
            }
        }
        else AddEmpty("La lista de amigos está oculta o no está disponible para esta cuenta.");

        AddSectionHeader("Grupos");
        var groups = data.TryGetProperty("groups", out var groupsValue) && groupsValue.ValueKind == JsonValueKind.Array
            ? groupsValue : default;
        if (groups.ValueKind == JsonValueKind.Array)
        {
            AddInfoRow("Número de grupos visibles", groups.GetArrayLength().ToString());
            if (groups.GetArrayLength() == 0) AddEmpty("No hay grupos visibles.");
            else
            {
                foreach (var group in groups.EnumerateArray())
                {
                    var groupId = Long(group, "id", Long(group, "group_id", 0));
                    var groupName = Str(group, "name", "Grupo " + groupId);
                    var role = Str(group, "role", "miembro");
                    var description = Str(group, "description", "");
                    if (groupId > 0)
                        AddCard(groupName, role + (description.Length > 0 ? " · " + description : ""),
                            ("Ver grupo", async () => await ShowGroupDetailAsync(groupId)));
                    else AddCard(groupName, description);
                }
            }
        }
        else AddEmpty("La lista de grupos está oculta o no está disponible.");

        AddSectionHeader("Acciones");
        if (id > 0)
            AddCard("Inventario de @" + username, "El servidor comprobará inventory_visibility antes de devolver los artículos.",
                ("Ver inventario", async () => await BuildUserInventoryPage(id, username)));
        if (isOwnProfile)
        {
            AddCard("Editar perfil", "Actualiza tu nombre visible, descripción, avatar, banner y página web.",
                ("Editar", async () => await OpenMyProfileEditor(data)));
            AddCard("Ajustes de cuenta y privacidad", "Administra la visibilidad, presencia, invitaciones, idioma y tema.",
                ("Abrir ajustes", async () => await BuildUserSettingsPage()));
        }
    }

    private Task OpenMyProfileEditor(JsonElement data)
    {
        var dialog = new AcceptDialog { Title = "Editar perfil público" };
        var form = new VBoxContainer();
        form.AddChild(new Label { Text = "Nombre visible" });
        var displayName = new LineEdit { Text = Str(data, "display_name", ""), PlaceholderText = "Display name" };
        form.AddChild(displayName);
        form.AddChild(new Label { Text = "Descripción" });
        var bio = new TextEdit
        {
            Text = Str(data, "bio", ""),
            CustomMinimumSize = new Vector2(0, 100),
            SizeFlagsHorizontal = SizeFlags.ExpandFill
        };
        form.AddChild(bio);
        form.AddChild(new Label { Text = "URL del avatar (HTTP(S) o ruta local permitida)" });
        var avatar = new LineEdit { Text = Str(data, "avatar_url", ""), PlaceholderText = "https://…" };
        form.AddChild(avatar);
        form.AddChild(new Label { Text = "URL del banner de perfil" });
        var banner = new LineEdit { Text = Str(data, "profile_banner_url", ""), PlaceholderText = "https://…" };
        form.AddChild(banner);
        form.AddChild(new Label { Text = "Página web (HTTP(S))" });
        var website = new LineEdit { Text = Str(data, "website", ""), PlaceholderText = "https://ejemplo.com" };
        form.AddChild(website);
        dialog.AddChild(form);
        dialog.Confirmed += async () =>
        {
            var payload = new Dictionary<string, object?>
            {
                ["display_name"] = displayName.Text.Trim(),
                ["bio"] = bio.Text,
                ["avatar_url"] = avatar.Text.Trim(),
                ["profile_banner_url"] = banner.Text.Trim(),
                ["website"] = website.Text.Trim()
            };
            var updated = await UpdateMyProfileAsync(payload);
            if (updated.Ok)
            {
                Toast("El servidor ha actualizado tu perfil público.");
                var refreshed = await GetMyProfileAsync();
                if (refreshed.Ok)
                {
                    var account = await GetMeAsync();
                    await RenderProfileDetailsAsync(refreshed.Data, true, account.Ok ? account.Data : User);
                }
                else await BuildOwnProfilePageAsync();
            }
            else Toast($"El servidor rechazó la actualización (HTTP {updated.StatusCode}): {updated.Error}", true);
            dialog.QueueFree();
        };
        dialog.Canceled += () => dialog.QueueFree();
        AddChild(dialog);
        dialog.PopupCentered(new Vector2I(620, 520));
        return Task.CompletedTask;
    }

    private async Task BuildUserInventoryPage(long userId, string username, string categoryFilter = "")
    {
        ClearPage();
        AddSectionHeader("Inventario público de @" + username);
        AddInfoRow("Propietario", $"{username} · ID {userId}");
        AddInfoRow("Permisos", "El inventario solo se muestra si el backend autoriza al usuario actual según inventory_visibility.");
        AddCard("Perfil del propietario", "Consultar la ficha pública completa.",
            ("Ver perfil", async () => await ShowPublicProfileAsync(userId)));

        var categories = await GetInventoryCategoriesAsync();
        if (categories.Ok)
        {
            AddSectionHeader("Filtrar por categoría");
            AddCard("Todas las categorías", "Mostrar todos los artículos visibles.",
                ("Mostrar todo", async () => await BuildUserInventoryPage(userId, username, "")));
            AddPublicInventoryCategoryTree(categories.Data, userId, username);
        }

        AddSectionHeader(string.IsNullOrWhiteSpace(categoryFilter) ? "Artículos visibles" : "Artículos · " + categoryFilter);
        var result = await GetUserInventoryAsync(userId, categoryFilter);
        if (!result.Ok)
        {
            AddError("No se pudo consultar el inventario de este usuario: " + result.Error + ". Puede estar oculto por sus ajustes de privacidad.");
            AddBackButton();
            return;
        }
        var items = FindArray(result.Data, "items", "inventory");
        if (items.ValueKind != JsonValueKind.Array || items.GetArrayLength() == 0)
            AddEmpty("No hay artículos visibles en este inventario.");
        else
        {
            foreach (var item in items.EnumerateArray())
            {
                var name = Str(item, "name", "Artículo");
                var description = Str(item, "description", "");
                var category = Str(item, "category_display_name", Str(item, "category", Str(item, "asset_type", "Artículo")));
                var subcategory = Str(item, "subcategory", "");
                var equipped = item.TryGetProperty("equipped", out var isEquipped) && isEquipped.ValueKind == JsonValueKind.True;
                var inventoryInfo = category + (string.IsNullOrWhiteSpace(subcategory) ? "" : " · " + subcategory) + (equipped ? " · Equipado" : "");
                AddCard(name, inventoryInfo + (description.Length > 0 ? "\n" + description : ""));
            }
        }
        AddBackButton();
    }

    private void AddPublicInventoryCategoryTree(JsonElement responseData, long userId, string username)
    {
        var categories = FindArray(responseData, "categories", "items");
        if (categories.ValueKind != JsonValueKind.Array) return;
        void AddNodes(JsonElement nodes, int depth = 0)
        {
            if (nodes.ValueKind != JsonValueKind.Array) return;
            foreach (var category in nodes.EnumerateArray())
            {
                var name = Str(category, "name", Str(category, "display_name", "Categoría"));
                var display = Str(category, "displayName", Str(category, "display_name", name));
                var filter = depth == 0 ? name : Str(category, "category_type", name);
                AddCard(new string(' ', depth * 2) + display, "Filtrar inventario de @" + username,
                    ("Filtrar", async () => await BuildUserInventoryPage(userId, username, filter)));
                AddNodes(FindArray(category, "items", "subcategories", "children"), depth + 1);
            }
        }
        AddNodes(categories);
    }

    private static string FormatCreatedAt(JsonElement data)
    {
        var createdAt = Long(data, "created_at", 0);
        if (createdAt <= 0) return "No disponible";
        try { return DateTimeOffset.FromUnixTimeSeconds(createdAt).ToLocalTime().ToString("dd/MM/yyyy HH:mm"); }
        catch (ArgumentOutOfRangeException) { return "Fecha no válida"; }
    }

    private static string PresenceLabel(int presence) => presence switch
    {
        0 => "Desconectado",
        1 => "En línea",
        2 => "Ausente",
        3 => "Ocupado",
        _ => "Desconocido"
    };
}

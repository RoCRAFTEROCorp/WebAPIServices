#nullable enable
using Godot;
using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Threading.Tasks;

namespace AltoriaPlay;

public partial class Main
{
    private readonly Dictionary<string, MeshInstance3D> _avatarPreviewParts = new();
    private readonly Dictionary<string, string> _avatarBodyColorHex = new()
    {
        ["head"] = "#D9A47F",
        ["torso"] = "#3D6DA8",
        ["left_arm"] = "#D9A47F",
        ["right_arm"] = "#D9A47F",
        ["left_leg"] = "#30343B",
        ["right_leg"] = "#30343B"
    };

    private Node3D? _avatarPreviewRoot;

    private async Task BuildAvatarEditorPage()
    {
        ClearPage();
        AddSectionHeader("🎨 Editor de avatar 3D");
        if (!IsAuthenticated()) { AddError("Inicia sesión para editar tu avatar."); return; }
        if (_pageContainer == null) return;

        var avatarResult = await GetMyAvatarAsync();
        if (!avatarResult.Ok) { AddError("No se pudo cargar el avatar: " + avatarResult.Error); return; }

        var userId = Long(avatarResult.Data, "user_id", Long(User, "id", Long(User, "user_id", 0)));
        if (userId <= 0)
        {
            var me = await GetMeAsync();
            if (me.Ok) userId = Long(me.Data, "id", Long(me.Data, "user_id", 0));
        }

        var savedColors = GetJsonProperty(avatarResult.Data, "body_colors");
        if (savedColors.ValueKind == System.Text.Json.JsonValueKind.Object)
        {
            foreach (var part in new[] { "head", "torso", "left_arm", "right_arm", "left_leg", "right_leg" })
            {
                var value = Str(savedColors, part, "");
                if (!string.IsNullOrWhiteSpace(value)) _avatarBodyColorHex[part] = NormalizeAvatarHex(value, _avatarBodyColorHex[part]);
            }
        }

        var layout = new HBoxContainer { SizeFlagsHorizontal = SizeFlags.ExpandFill, SizeFlagsVertical = SizeFlags.ExpandFill };
        layout.AddThemeConstantOverride("separation", 12);
        _pageContainer.AddChild(layout);

        var categoriesBox = new VBoxContainer { CustomMinimumSize = new Vector2(220, 0) };
        layout.AddChild(categoriesBox);
        categoriesBox.AddChild(new Label { Text = "Categorías" });
        var categorySelect = new OptionButton { SizeFlagsHorizontal = SizeFlags.ExpandFill };
        categoriesBox.AddChild(categorySelect);

        var center = new VBoxContainer { SizeFlagsHorizontal = SizeFlags.ExpandFill, SizeFlagsVertical = SizeFlags.ExpandFill };
        layout.AddChild(center);

        var viewport = CreateStudio3DViewport("AvatarEditor", out _, out var worldRoot, out var camera, new Vector3(3.2f, 2.4f, 4.2f));
        viewport.CustomMinimumSize = new Vector2(520, 450);
        _avatarPreviewRoot = worldRoot;
        _avatarPreviewParts.Clear();
        BuildAvatarBlockout(worldRoot);
        var modelStatus = new Label { Text = "Cargando modelos 3D de artículos equipados…" };
        center.AddChild(modelStatus);
        await MountEquippedAvatarModelsAsync(avatarResult.Data, userId, worldRoot, modelStatus);
        center.AddChild(viewport);

        var cameraBar = new HBoxContainer();
        center.AddChild(cameraBar);
        var resetCamera = new Button { Text = "Centrar cámara" };
        resetCamera.Pressed += () =>
        {
            camera.Position = new Vector3(3.2f, 2.4f, 4.2f);
            camera.LookAt(new Vector3(0, 0.9f, 0), Vector3.Up);
        };
        cameraBar.AddChild(resetCamera);

        var tools = new VBoxContainer { CustomMinimumSize = new Vector2(260, 0) };
        layout.AddChild(tools);
        tools.AddChild(new Label { Text = "Colores corporales" });
        tools.AddChild(new Label { Text = "Cada región se puede personalizar por separado." });

        var colorLabels = new Dictionary<string, string>
        {
            ["head"] = "Cabeza", ["torso"] = "Torso",
            ["left_arm"] = "Brazo izquierdo", ["right_arm"] = "Brazo derecho",
            ["left_leg"] = "Pierna izquierda", ["right_leg"] = "Pierna derecha"
        };
        foreach (var kv in colorLabels)
        {
            var row = new HBoxContainer();
            row.AddChild(new Label { Text = kv.Value, SizeFlagsHorizontal = SizeFlags.ExpandFill });
            var picker = new ColorPickerButton { Color = ParseAvatarColor(_avatarBodyColorHex[kv.Key]) };
            picker.CustomMinimumSize = new Vector2(72, 30);
            var part = kv.Key;
            picker.ColorChanged += color =>
            {
                _avatarBodyColorHex[part] = AvatarColorToHex(color);
                SetAvatarPartColor(part, color);
            };
            row.AddChild(picker);
            tools.AddChild(row);
        }

        var saveColors = new Button { Text = "Guardar colores del avatar" };
        saveColors.Pressed += async () =>
        {
            var response = await UpdateAvatarBodyColorsAsync(new { colors = _avatarBodyColorHex });
            if (response.Ok) Toast("Colores del avatar guardados");
            else Toast("No se pudieron guardar los colores: " + response.Error, true);
        };
        tools.AddChild(saveColors);

        tools.AddChild(new HSeparator());
        tools.AddChild(new Label { Text = "Ropa y accesorios del inventario" });
        tools.AddChild(new Label
        {
            Text = "Compra y equipa artículos compatibles. Los modelos GLB/glTF se importan en la vista previa; ATPM/ATXM y ropa basada en texturas necesitan importadores/renderizadores adicionales.",
            AutowrapMode = TextServer.AutowrapMode.WordSmart
        });

        var ownedCatalogItemIds = new HashSet<long>();
        var inventoryList = new VBoxContainer();
        var inventoryScroll = new ScrollContainer
        {
            CustomMinimumSize = new Vector2(250, 260),
            SizeFlagsVertical = SizeFlags.ExpandFill
        };
        inventoryScroll.AddChild(inventoryList);
        tools.AddChild(inventoryScroll);

        if (userId <= 0)
        {
            inventoryList.AddChild(new Label { Text = "No se pudo identificar la cuenta para consultar el inventario." });
        }
        else
        {
            var categoryFilters = new List<string> { "" };
            categorySelect.AddItem("Todas las categorías");
            var catResult = await GetAvatarCategoriesAsync();
            if (catResult.Ok)
            {
                var cats = FindArray(catResult.Data, "categories", "items");
                void AddAvatarCategoryOptions(JsonElement nodes, string prefix = "")
                {
                    if (nodes.ValueKind != JsonValueKind.Array) return;
                    foreach (var cat in nodes.EnumerateArray())
                    {
                        var catName = Str(cat, "name", Str(cat, "display_name", ""));
                        var displayName = Str(cat, "displayName", Str(cat, "display_name", catName));
                        var catType = Str(cat, "categoryType", Str(cat, "category_type", catName));
                        if (!string.IsNullOrWhiteSpace(catName))
                        {
                            categorySelect.AddItem(string.IsNullOrWhiteSpace(prefix) ? displayName : prefix + " / " + displayName);
                            categoryFilters.Add(catType);
                        }
                        var children = FindArray(cat, "items", "subcategories", "children");
                        AddAvatarCategoryOptions(children, string.IsNullOrWhiteSpace(prefix) ? displayName : prefix + " / " + displayName);
                    }
                }
                AddAvatarCategoryOptions(cats);
            }
            else
            {
                Toast("No se pudieron cargar las categorías de avatar: " + catResult.Error, true);
            }

            async Task LoadInventory(string category)
            {
                foreach (Node child in inventoryList.GetChildren()) { inventoryList.RemoveChild(child); child.QueueFree(); }
                var inv = await GetMyInventoryAsync(category);
                if (!inv.Ok) { inventoryList.AddChild(new Label { Text = "Error: " + inv.Error }); return; }
                var items = FindArray(inv.Data, "items", "inventory");
                if (items.ValueKind == System.Text.Json.JsonValueKind.Array)
                {
                    foreach (var ownedItem in items.EnumerateArray())
                    {
                        var ownedId = Long(ownedItem, "catalog_item_id", Long(ownedItem, "item_id", 0));
                        if (ownedId > 0) ownedCatalogItemIds.Add(ownedId);
                    }
                }
                if (items.ValueKind != System.Text.Json.JsonValueKind.Array || items.GetArrayLength() == 0)
                {
                    inventoryList.AddChild(new Label { Text = "No hay artículos en esta categoría." });
                    return;
                }
                var avatarItems = FindArray(avatarResult.Data, "items", "worn_items");
                var equippedIds = new HashSet<long>();
                if (avatarItems.ValueKind == System.Text.Json.JsonValueKind.Array)
                    foreach (var worn in avatarItems.EnumerateArray())
                        equippedIds.Add(Long(worn, "catalog_item_id", Long(worn, "id", 0)));

                foreach (var item in items.EnumerateArray())
                {
                    var itemId = Long(item, "catalog_item_id", Long(item, "item_id", Long(item, "id", 0)));
                    var itemName = Str(item, "name", "Artículo " + itemId);
                    var itemType = Str(item, "asset_type", Str(item, "category", "Item"));
                    var row = new VBoxContainer();
                    row.AddChild(new Label { Text = itemName + " · " + itemType });
                    var action = new Button { Text = equippedIds.Contains(itemId) ? "Quitar del avatar" : "Equipar en avatar" };
                    action.Pressed += async () =>
                    {
                        var changed = equippedIds.Contains(itemId)
                            ? await RemoveAvatarItemAsync(itemId)
                            : await WearAvatarItemAsync(itemId);
                        if (changed.Ok) { Toast(equippedIds.Contains(itemId) ? "Artículo quitado" : "Artículo equipado"); await BuildAvatarEditorPage(); }
                        else Toast("No se pudo cambiar el equipamiento: " + changed.Error, true);
                    };
                    row.AddChild(action);
                    inventoryList.AddChild(row);
                    inventoryList.AddChild(new HSeparator());
                }
            }

            categorySelect.ItemSelected += async index =>
            {
                var selectedIndex = (int)index;
                var category = selectedIndex >= 0 && selectedIndex < categoryFilters.Count ? categoryFilters[selectedIndex] : "";
                await LoadInventory(category);
            };
            if (categorySelect.ItemCount > 0) categorySelect.Select(0);
            await LoadInventory("");
        }

        AddSectionHeader("Artículos del catálogo");
        AddInfoRow("Compra", "Compra artículos publicados con Bricks. Después aparecerán en tu inventario y podrás equiparlos si son compatibles con avatares.");
        var catalogResult = await GetCatalogAsync();
        if (!catalogResult.Ok)
        {
            AddError("No se pudo consultar el catálogo: " + catalogResult.Error);
        }
        else
        {
            var catalogItems = FindArray(catalogResult.Data, "items", "catalog", "products");
            if (catalogItems.ValueKind == System.Text.Json.JsonValueKind.Array)
            {
                foreach (var catalogItem in catalogItems.EnumerateArray())
                {
                    var catalogItemId = Long(catalogItem, "id", 0);
                    if (catalogItemId <= 0) continue;
                    var catalogName = Str(catalogItem, "name", "Artículo " + catalogItemId);
                    var catalogType = Str(catalogItem, "asset_type", "asset");
                    var creatorId = Long(catalogItem, "creator_id", 0);
                    var price = Long(catalogItem, "price_bricks", 0);
                    var detail = Str(catalogItem, "description", "");
                    detail += $" · {catalogType} · {price} Bricks";
                    var currentUserId = userId > 0 ? userId : Long(User, "id", Long(User, "user_id", 0));
                    var ownItem = creatorId > 0 && creatorId == currentUserId;
                    if (ownedCatalogItemIds.Contains(catalogItemId))
                    {
                        var ownershipLabel = ownItem ? " · Ya está en tu inventario · Creado por ti" : " · Ya está en tu inventario";
                        AddCard(catalogName, detail + ownershipLabel, ("Ver inventario", async () => await BuildAvatarEditorPage()));
                    }
                    else if (ownItem)
                    {
                        AddCard(catalogName, detail + " · Creado por ti (no está en tu inventario)", ("Gestionar en Catálogo", async () => await BuildCatalogPage()));
                    }
                    else
                    {
                        var purchaseInProgress = false;
                        AddCard(catalogName, detail,
                            ("Comprar", async () =>
                            {
                                if (purchaseInProgress) return;
                                purchaseInProgress = true;
                                try
                                {
                                    var purchase = await PurchaseCatalogItemAsync(catalogItemId);
                                    if (purchase.Ok)
                                    {
                                        var alreadyOwned = GetJsonProperty(purchase.Data, "already_owned").ValueKind == System.Text.Json.JsonValueKind.True;
                                        Toast(alreadyOwned
                                            ? "Este artículo ya estaba en tu inventario. No se realizó ningún cobro."
                                            : "Artículo comprado. Ya está disponible en tu inventario.");
                                        await BuildAvatarEditorPage();
                                    }
                                    else if (purchase.StatusCode == 409)
                                    {
                                        Toast("Este artículo ya está en tu inventario. No se ha realizado ningún cobro.", true);
                                        await BuildAvatarEditorPage();
                                    }
                                    else Toast("No se pudo comprar: " + purchase.Error, true);
                                }
                                finally
                                {
                                    purchaseInProgress = false;
                                }
                            })
                        );
                    }
                }
            }
        }

        AddSectionHeader("Apariencia guardada");
        var wornItems = FindArray(avatarResult.Data, "items", "worn_items");
        if (wornItems.ValueKind == System.Text.Json.JsonValueKind.Array && wornItems.GetArrayLength() > 0)
            foreach (var item in wornItems.EnumerateArray())
                AddInfoRow(Str(item, "name", "Artículo"), "ID catálogo: " + Long(item, "catalog_item_id", 0));
        else AddEmpty("No hay artículos equipados.");
    }

    private async Task MountEquippedAvatarModelsAsync(JsonElement avatarData, long userId, Node3D previewRoot, Label statusLabel)
    {
        var wornItems = FindArray(avatarData, "items", "worn_items");
        if (wornItems.ValueKind != JsonValueKind.Array || wornItems.GetArrayLength() == 0)
        {
            statusLabel.Text = "Sin artículos 3D equipados. El cuerpo base se muestra como referencia.";
            return;
        }
        if (userId <= 0)
        {
            statusLabel.Text = "No se pueden descargar los modelos: falta el ID de usuario.";
            return;
        }

        var rendered = 0;
        var unsupported = 0;
        var directory = Path.Combine(OS.GetUserDataDir(), "avatar-assets");
        Directory.CreateDirectory(directory);
        foreach (var worn in wornItems.EnumerateArray())
        {
            try
            {
                var itemId = Long(worn, "catalog_item_id", Long(worn, "item_id", Long(worn, "id", 0)));
                if (itemId <= 0) continue;
                var target = Path.Combine(directory, $"avatar_{itemId}.asset");
                var downloaded = await DownloadAvatarItemAssetAsync(userId, itemId, target);
                if (!downloaded.Ok) { unsupported++; continue; }
    
                var bytes = await File.ReadAllBytesAsync(target);
                string extension;
                if (bytes.Length >= 4 && System.Text.Encoding.ASCII.GetString(bytes, 0, 4) == "glTF")
                    extension = ".glb";
                else
                {
                    var first = Array.FindIndex(bytes, b => !char.IsWhiteSpace((char)b));
                    var looksLikeJson = first >= 0 && bytes[first] == (byte)'{';
                    if (looksLikeJson)
                    {
                        try
                        {
                            using var json = JsonDocument.Parse(bytes);
                            extension = json.RootElement.TryGetProperty("asset", out _) ? ".gltf" : "";
                        }
                        catch { extension = ""; }
                    }
                    else extension = "";
                }
    
                if (extension.Length == 0)
                {
                    unsupported++;
                    continue;
                }
    
                var modelPath = Path.Combine(directory, $"avatar_{itemId}{extension}");
                await File.WriteAllBytesAsync(modelPath, bytes);
                var gltf = new GltfDocument();
                var state = new GltfState();
                var error = gltf.AppendFromFile(modelPath, state);
                if (error != Error.Ok)
                {
                    unsupported++;
                    continue;
                }
    
                var scene = gltf.GenerateScene(state);
                if (scene == null) { unsupported++; continue; }
                scene.Name = "CatalogItem_" + itemId;
                previewRoot.AddChild(scene);
                rendered++;
            }
            catch { unsupported++; }
        }
        statusLabel.Text = rendered > 0
            ? $"Modelos 3D renderizados: {rendered}. Artículos sin importador compatible: {unsupported}."
            : $"Cuerpo base mostrado. No se pudieron importar los blobs de los artículos ({unsupported}); este visor importa GLB/glTF. ATPM/ATXM y formatos de ropa 2D necesitan sus importadores específicos.";
    }

    private void BuildAvatarBlockout(Node3D root)
    {
        AddAvatarPart(root, "head", new Vector3(0, 1.78f, 0), new Vector3(0.52f, 0.52f, 0.48f));
        AddAvatarPart(root, "torso", new Vector3(0, 1.02f, 0), new Vector3(0.82f, 0.95f, 0.42f));
        AddAvatarPart(root, "left_arm", new Vector3(-0.57f, 1.05f, 0), new Vector3(0.28f, 0.9f, 0.32f));
        AddAvatarPart(root, "right_arm", new Vector3(0.57f, 1.05f, 0), new Vector3(0.28f, 0.9f, 0.32f));
        AddAvatarPart(root, "left_leg", new Vector3(-0.22f, 0.33f, 0), new Vector3(0.34f, 0.68f, 0.38f));
        AddAvatarPart(root, "right_leg", new Vector3(0.22f, 0.33f, 0), new Vector3(0.34f, 0.68f, 0.38f));
    }

    private void AddAvatarPart(Node3D root, string key, Vector3 position, Vector3 size)
    {
        var mesh = new MeshInstance3D
        {
            Name = "Avatar_" + key,
            Mesh = new BoxMesh { Size = size },
            Position = position,
            MaterialOverride = new StandardMaterial3D
            {
                AlbedoColor = ParseAvatarColor(_avatarBodyColorHex[key]),
                Roughness = 0.82f
            }
        };
        _avatarPreviewParts[key] = mesh;
        root.AddChild(mesh);
    }

    private void SetAvatarPartColor(string key, Color color)
    {
        if (!_avatarPreviewParts.TryGetValue(key, out var mesh)) return;
        mesh.MaterialOverride = new StandardMaterial3D { AlbedoColor = color, Roughness = 0.82f };
    }

    private static Color ParseAvatarColor(string hex)
    {
        var text = hex.Trim().TrimStart('#');
        if (text.Length != 6 || !uint.TryParse(text, System.Globalization.NumberStyles.HexNumber,
            System.Globalization.CultureInfo.InvariantCulture, out var rgb))
            return new Color(0.8f, 0.8f, 0.8f);
        return new Color(((rgb >> 16) & 255) / 255f, ((rgb >> 8) & 255) / 255f, (rgb & 255) / 255f);
    }

    private static string NormalizeAvatarHex(string value, string fallback)
    {
        var color = ParseAvatarColor(value);
        return value.Trim().StartsWith("#", StringComparison.Ordinal) && value.Trim().Length == 7 ? value.Trim().ToUpperInvariant() : fallback;
    }

    private static string AvatarColorToHex(Color color) =>
        $"#{(int)Math.Round(color.R * 255):X2}{(int)Math.Round(color.G * 255):X2}{(int)Math.Round(color.B * 255):X2}";
}

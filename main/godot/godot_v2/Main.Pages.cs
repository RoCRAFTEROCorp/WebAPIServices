#nullable enable
using Godot;
using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Threading.Tasks;
using File = System.IO.File;

namespace AltoriaPlay;

public partial class Main
{
	// =================================================================
	// Perfil / Amigos / Catálogo / Cartera / Inventario / Avatar / Juegos
	// =================================================================

	private async Task BuildProfilePage() => await BuildOwnProfilePageAsync();

	private async Task BuildUserSettingsPage()
	{
		var result = await GetUserSettingsAsync();
		if (!result.Ok)
		{
			Toast("No se pudieron cargar los ajustes: " + result.Error, true);
			return;
		}

		// The Go API returns { data: { settings: { ... } } }. Accept the
		// older flat shape as well, but never render the wrapper as a setting.
		var settings = result.Data;
		if (settings.ValueKind == JsonValueKind.Object && settings.TryGetProperty("settings", out var nested))
			settings = nested;
		if (settings.ValueKind != JsonValueKind.Object)
		{
			Toast("El servidor devolvió un formato de ajustes no válido.", true);
			return;
		}

		ClearPage();
		AddSectionHeader("Ajustes de cuenta y privacidad");
		if (_pageContainer == null) return;
		_pageContainer.AddChild(new Label
		{
			Text = "Configura quién puede ver tus secciones, cómo pueden contactarte y las preferencias del cliente. Los perfiles públicos siguen siendo accesibles mediante su URL; la privacidad controla el descubrimiento y las secciones compatibles.",
			AutowrapMode = TextServer.AutowrapMode.WordSmart
		});

		var edits = new Dictionary<string, Func<object?>>();
		string ReadString(string key, string fallback)
		{
			return settings.TryGetProperty(key, out var value) && value.ValueKind == JsonValueKind.String
				? value.GetString() ?? fallback
				: fallback;
		}
		bool ReadBool(string key, bool fallback)
		{
			return settings.TryGetProperty(key, out var value) &&
				(value.ValueKind == JsonValueKind.True || value.ValueKind == JsonValueKind.False)
				? value.GetBoolean()
				: fallback;
		}
		void AddToggle(string key, string label, string hint, bool fallback)
		{
			var block = new VBoxContainer();
			var toggle = new CheckButton { Text = label, ButtonPressed = ReadBool(key, fallback) };
			block.AddChild(toggle);
			block.AddChild(new Label
			{
				Text = hint,
				AutowrapMode = TextServer.AutowrapMode.WordSmart,
				Modulate = new Color(0.7f, 0.7f, 0.75f)
			});
			_pageContainer.AddChild(block);
			edits[key] = () => toggle.ButtonPressed;
		}
		void AddChoice(string key, string label, string hint, string current, (string Label, string Value)[] choices)
		{
			var block = new VBoxContainer();
			block.AddChild(new Label { Text = label });
			var selector = new OptionButton { SizeFlagsHorizontal = SizeFlags.ExpandFill };
			var values = new List<string>();
			foreach (var choice in choices)
			{
				selector.AddItem(choice.Label);
				values.Add(choice.Value);
			}
			// Preserve a value introduced by a newer backend instead of silently
			// replacing it with the first option when this client is older.
			if (!values.Contains(current))
			{
				selector.AddItem(current);
				values.Add(current);
			}
			var selected = values.FindIndex(value => string.Equals(value, current, StringComparison.Ordinal));
			selector.Select(Math.Max(0, selected));
			block.AddChild(selector);
			block.AddChild(new Label
			{
				Text = hint,
				AutowrapMode = TextServer.AutowrapMode.WordSmart,
				Modulate = new Color(0.7f, 0.7f, 0.75f)
			});
			_pageContainer.AddChild(block);
			edits[key] = () =>
			{
				var index = selector.GetSelected();
				return index >= 0 && index < values.Count ? values[index] : current;
			};
		}

		var visibilityChoices = new (string Label, string Value)[]
		{
			("Público", "public"), ("Solo amigos", "friends"), ("Nadie", "nobody")
		};
		var contactChoices = new (string Label, string Value)[]
		{
			("Todos", "everyone"), ("Solo amigos", "friends"), ("Nadie", "nobody")
		};

		AddSectionHeader("Privacidad y visibilidad");
		AddChoice("profile_search_visibility", "Aparición en búsquedas", "Controla quién puede encontrar tu perfil mediante búsquedas y listados.", ReadString("profile_search_visibility", "public"), visibilityChoices);
		AddChoice("games_visibility", "Visibilidad de tus juegos", "Quién puede ver la sección de juegos de tu perfil.", ReadString("games_visibility", "public"), visibilityChoices);
		AddChoice("friends_visibility", "Visibilidad de tus amigos", "Quién puede consultar tu lista de amigos.", ReadString("friends_visibility", "public"), visibilityChoices);
		AddChoice("inventory_visibility", "Visibilidad de tu inventario", "Quién puede ver los artículos que tienes.", ReadString("inventory_visibility", "public"), visibilityChoices);
		AddChoice("groups_visibility", "Visibilidad de tus grupos", "Quién puede ver los grupos asociados a tu perfil.", ReadString("groups_visibility", "public"), visibilityChoices);
		AddChoice("forums_visibility", "Visibilidad de tu actividad en foros", "Quién puede consultar la sección de foros compatible con privacidad.", ReadString("forums_visibility", "public"), visibilityChoices);
		AddChoice("chat_visibility", "Visibilidad de chats", "Controla la visibilidad de la sección de chats.", ReadString("chat_visibility", "friends"), visibilityChoices);

		AddSectionHeader("Contacto, presencia e invitaciones");
		AddChoice("friend_request_privacy", "Quién puede enviarte solicitudes de amistad", "Puedes permitir a todos, solo a amigos o a nadie.", ReadString("friend_request_privacy", "everyone"), contactChoices);
		AddChoice("message_privacy", "Quién puede enviarte mensajes", "Regula quién puede iniciar o enviarte mensajes directos.", ReadString("message_privacy", "friends"), contactChoices);
		AddChoice("presence_visibility", "Quién puede ver tu presencia", "Elige quién puede consultar tu estado en línea.", ReadString("presence_visibility", "everyone"), contactChoices);
		AddChoice("activity_visibility", "Quién puede ver tu actividad", "Controla la visibilidad de tu actividad reciente.", ReadString("activity_visibility", "friends"), contactChoices);
		AddToggle("show_online_status", "Mostrar estado en línea", "Desactívalo para ocultar tu presencia aunque la visibilidad esté configurada para otros.", true);
		AddToggle("allow_group_invites", "Permitir invitaciones a grupos", "Permite que otros miembros te inviten a grupos.", true);

		AddSectionHeader("Notificaciones");
		AddToggle("email_notifications", "Notificaciones por correo electrónico", "Activa o desactiva las notificaciones por email compatibles con el servicio.", true);
		AddToggle("push_notifications", "Notificaciones push", "Preferencia para notificaciones push compatibles con el servicio.", true);

		AddSectionHeader("Apariencia e idioma");
		AddChoice("theme", "Tema preferido", "Preferencia de apariencia guardada en tu cuenta.", ReadString("theme", "system"), new (string, string)[]
		{
			("Según el sistema", "system"), ("Claro", "light"), ("Oscuro", "dark")
		});
		AddChoice("language", "Idioma de la cuenta", "Preferencia de idioma guardada en tu cuenta.", ReadString("language", "en"), new (string, string)[]
		{
			("English", "en"), ("Español", "es")
		});

		var saveSettings = new Button { Text = "💾 Guardar preferencias" };
		var serverResponse = new Label
		{
			Text = "Los cambios se enviarán a la API de AltoriaPlay y se mostrarán aquí cuando el servidor responda.",
			AutowrapMode = TextServer.AutowrapMode.WordSmart,
			SizeFlagsHorizontal = SizeFlags.ExpandFill,
			Modulate = new Color(0.72f, 0.76f, 0.82f)
		};
		saveSettings.Pressed += async () =>
		{
			var payload = new Dictionary<string, object?>();
			foreach (var setting in edits) payload[setting.Key] = setting.Value();
			saveSettings.Disabled = true;
			saveSettings.Text = "Guardando…";
			serverResponse.Text = "Enviando preferencias al servidor…";
			serverResponse.Modulate = new Color(0.78f, 0.82f, 0.9f);
			var saved = await UpdateUserSettingsAsync(payload);
			if (saved.Ok)
			{
				var accepted = saved.Data;
				if (accepted.ValueKind == JsonValueKind.Object && accepted.TryGetProperty("settings", out var returnedSettings))
					accepted = returnedSettings;
				var lines = new List<string> { "✓ El servidor ha guardado tus preferencias." };
				var confirmationFields = new (string Key, string Label)[]
				{
					("profile_search_visibility", "Quién puede encontrarte"),
					("friends_visibility", "Visibilidad de amigos"),
					("games_visibility", "Visibilidad de juegos"),
					("presence_visibility", "Visibilidad de presencia"),
					("show_online_status", "Mostrar estado en línea"),
					("allow_group_invites", "Permitir invitaciones a grupos"),
					("theme", "Tema")
				};
				foreach (var field in confirmationFields)
				{
					if (accepted.ValueKind != JsonValueKind.Object || !accepted.TryGetProperty(field.Key, out var value)) continue;
					var displayValue = value.ValueKind switch
					{
						JsonValueKind.True => "Sí",
						JsonValueKind.False => "No",
						JsonValueKind.String => value.GetString() ?? "",
						_ => value.ToString()
					};
					lines.Add($"{field.Label}: {displayValue}");
				}
				serverResponse.Text = string.Join("\n", lines);
				serverResponse.Modulate = new Color(0.55f, 0.9f, 0.62f);
				saveSettings.Text = "✓ Preferencias guardadas";
				Toast("Preferencias guardadas en el servidor.");
			}
			else
			{
				serverResponse.Text = $"✕ El servidor no ha aceptado los cambios (HTTP {saved.StatusCode}).\n{saved.Error}";
				serverResponse.Modulate = new Color(1f, 0.55f, 0.55f);
				saveSettings.Text = "Reintentar guardado";
				Toast("No se pudieron guardar las preferencias: " + saved.Error, true);
			}
			saveSettings.Disabled = false;
		};
		_pageContainer.AddChild(saveSettings);
		_pageContainer.AddChild(serverResponse);
		var reloadSettings = new Button { Text = "↻ Recargar ajustes desde el servidor" };
		reloadSettings.Pressed += async () => await BuildUserSettingsPage();
		_pageContainer.AddChild(reloadSettings);

		AddSectionHeader("Datos de la cuenta");
		var meResult = await GetMeAsync();
		var account = meResult.Ok ? meResult.Data : User;
		var oldUsername = Str(account, "username", Str(User, "username", ""));
		var oldEmail = Str(account, "email", "");
		var usernameInput = new LineEdit { Text = oldUsername, PlaceholderText = "Nombre de usuario", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var emailInput = new LineEdit { Text = oldEmail, PlaceholderText = "Correo electrónico", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var accountPassword = new LineEdit { PlaceholderText = "Contraseña actual (obligatoria)", Secret = true, SizeFlagsHorizontal = SizeFlags.ExpandFill };
		AddInfoRow("Nombre actual", oldUsername);
		AddInfoRow("Correo actual", string.IsNullOrWhiteSpace(oldEmail) ? "No configurado" : oldEmail);
		_pageContainer.AddChild(new Label { Text = "Nuevo nombre de usuario" });
		_pageContainer.AddChild(usernameInput);
		_pageContainer.AddChild(new Label { Text = "Nuevo correo electrónico" });
		_pageContainer.AddChild(emailInput);
		_pageContainer.AddChild(new Label { Text = "Confirma los cambios con tu contraseña actual" });
		_pageContainer.AddChild(accountPassword);
		var saveAccount = new Button { Text = "Guardar datos de la cuenta" };
		saveAccount.Pressed += async () =>
		{
			if (string.IsNullOrWhiteSpace(accountPassword.Text)) { Toast("Introduce tu contraseña actual.", true); return; }
			var payload = new Dictionary<string, object?> { ["current_password"] = accountPassword.Text };
			var newUsername = usernameInput.Text.Trim();
			var newEmail = emailInput.Text.Trim();
			if (!string.Equals(newUsername, oldUsername, StringComparison.Ordinal)) payload["username"] = newUsername;
			if (!string.Equals(newEmail, oldEmail, StringComparison.OrdinalIgnoreCase)) payload["email"] = newEmail;
			if (payload.Count == 1) { Toast("No has cambiado ningún dato de la cuenta.", true); return; }
			var updated = await UpdateAccountAsync(payload);
			if (!updated.Ok) { Toast("No se pudo actualizar la cuenta: " + updated.Error, true); return; }
			accountPassword.Clear();
			var refreshed = await GetMeAsync();
			if (refreshed.Ok)
			{
				CacheAuthenticatedUser(refreshed.Data);
				if (_sidebarUser != null) _sidebarUser.Text = "👤  " + Str(User, "username", "jugador");
			}
			Toast("Datos de la cuenta actualizados.");
			await BuildUserSettingsPage();
		};
		_pageContainer.AddChild(saveAccount);

		AddSectionHeader("Seguridad: cambiar contraseña");
		var currentPasswordInput = new LineEdit { PlaceholderText = "Contraseña actual", Secret = true, SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var newPasswordInput = new LineEdit { PlaceholderText = "Nueva contraseña (8-72 caracteres)", Secret = true, SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var confirmPasswordInput = new LineEdit { PlaceholderText = "Repite la nueva contraseña", Secret = true, SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddChild(currentPasswordInput);
		_pageContainer.AddChild(newPasswordInput);
		_pageContainer.AddChild(confirmPasswordInput);
		var changePassword = new Button { Text = "Cambiar contraseña" };
		changePassword.Pressed += async () =>
		{
			if (string.IsNullOrEmpty(currentPasswordInput.Text) || newPasswordInput.Text.Length < 8 || newPasswordInput.Text.Length > 72)
			{
				Toast("La contraseña actual es obligatoria y la nueva debe tener entre 8 y 72 caracteres.", true);
				return;
			}
			if (!string.Equals(newPasswordInput.Text, confirmPasswordInput.Text, StringComparison.Ordinal))
			{
				Toast("Las nuevas contraseñas no coinciden.", true);
				return;
			}
			var changed = await ChangePasswordAsync(currentPasswordInput.Text, newPasswordInput.Text);
			if (!changed.Ok) { Toast("No se pudo cambiar la contraseña: " + changed.Error, true); return; }
			// The backend revokes every active session after a password change.
			await LogoutAsync();
			ShowLoginScreen();
			Toast("Contraseña cambiada. Inicia sesión con la nueva contraseña.");
		};
		_pageContainer.AddChild(changePassword);
		_pageContainer.AddChild(new Label
		{
			Text = "Por seguridad, el cambio de contraseña cierra las sesiones activas y tendrás que volver a iniciar sesión.",
			AutowrapMode = TextServer.AutowrapMode.WordSmart,
			Modulate = new Color(0.75f, 0.7f, 0.6f)
		});

		AddBackButton();
	}

	private async Task BuildFriendsPage()
	{
		ClearPage();
		var pageGeneration = _pageGeneration;
		AddSectionHeader("Amigos");

		var result = await ListFriendsAsync();
		if (!IsPageGenerationCurrent(pageGeneration)) return;
		if (!result.Ok)
		{
			AddError("No se pudieron cargar los amigos: " + result.Error);
			return;
		}

		var friends = FindArray(result.Data, "friends", "items", "users");
		if (friends.ValueKind != JsonValueKind.Array || friends.GetArrayLength() == 0)
		{
			AddEmpty("Todavía no tienes amigos.");
		}
		else
		{
			foreach (var friend in friends.EnumerateArray())
			{
				var userId = Long(friend, "user_id", Long(friend, "id", 0));
				var username = Str(friend, "username", Str(friend, "display_name", $"Usuario {userId}"));
				var status = Int(friend, "presence", Int(friend, "status", 0));
				var statusText = status switch
				{
					1 => "🟢 En línea",
					2 => "🛠️ En Studio",
					3 => "🎮 En Juego",
					_ => "⚫ Desconectado"
				};

				AddCard(username, statusText,
					("Ver perfil", async () => await ShowPublicProfileAsync(userId)),
					("💬 Enviar DM", async () =>
					{
						var dm = await OpenDirectMessageAsync(userId);
						if (dm.Ok) Toast("Chat DM abierto");
						else Toast("Error: " + dm.Error, true);
					}),
					("Eliminar amigo", async () =>
					{
						var removed = await RemoveFriendAsync(userId);
						if (removed.Ok)
						{
							Toast($"Has eliminado a {username} de tus amigos.");
							await BuildFriendsPage();
						}
						else Toast("No se pudo eliminar al amigo: " + removed.Error, true);
					})
				);
			}
		}

		AddSectionHeader("Solicitudes de amistad");
		var requestsResult = await GetFriendRequestsAsync();
		if (!IsPageGenerationCurrent(pageGeneration)) return;
		if (!requestsResult.Ok)
		{
			AddError("No se pudieron cargar las solicitudes: " + requestsResult.Error);
		}
		else
		{
			var requests = FindArray(requestsResult.Data, "requests", "friend_requests", "items");
			if (requests.ValueKind != JsonValueKind.Array || requests.GetArrayLength() == 0)
			{
				AddEmpty("No tienes solicitudes pendientes.");
			}
			else
			{
				foreach (var request in requests.EnumerateArray())
				{
					var requestId = Long(request, "id", Long(request, "request_id", 0));
					var requester = Str(request, "username", Str(request, "from_username", "Usuario"));
					AddCard(requester, "Solicitud de amistad",
						("Aceptar", async () =>
						{
							var accepted = await AcceptFriendRequestAsync(requestId);
							if (accepted.Ok) { Toast("Solicitud aceptada"); await BuildFriendsPage(); }
							else Toast("Error: " + accepted.Error, true);
						}),
						("Rechazar", async () =>
						{
							var declined = await DeclineFriendRequestAsync(requestId);
							if (declined.Ok) { Toast("Solicitud rechazada"); await BuildFriendsPage(); }
							else Toast("Error: " + declined.Error, true);
						})
					);
				}
			}
		}
	}


	private async Task BuildCatalogPage()
	{
		ClearPage();
		AddSectionHeader("Catálogo");

		AddSectionHeader("Crear artículo del catálogo");
		AddCatalogItemCreationForm();

		AddSectionHeader("Artículos publicados");
		var result = await GetCatalogAsync();
		if (!result.Ok)
		{
			AddError("No se pudo cargar el catálogo: " + result.Error);
		}
		else
		{
			var currentUserId = Long(User, "id", Long(User, "user_id", 0));
			if (currentUserId <= 0)
			{
				var me = await GetMeAsync();
				if (me.Ok)
				{
					CacheAuthenticatedUser(me.Data);
					currentUserId = Long(me.Data, "id", Long(me.Data, "user_id", 0));
				}
			}

			var ownedItemIds = new HashSet<long>();
			var inventoryReadable = false;
			if (currentUserId > 0)
			{
				var inventory = await GetUserInventoryAsync(currentUserId);
				if (inventory.Ok)
				{
					inventoryReadable = true;
					var ownedItems = FindArray(inventory.Data, "items", "inventory");
					if (ownedItems.ValueKind == JsonValueKind.Array)
					{
						foreach (var ownedItem in ownedItems.EnumerateArray())
						{
							var ownedId = Long(ownedItem, "catalog_item_id", Long(ownedItem, "item_id", 0));
							if (ownedId > 0) ownedItemIds.Add(ownedId);
						}
					}
				}
			}
			if (!inventoryReadable)
				AddInfoRow("Inventario", "No se pudo verificar la propiedad de todos los artículos. El servidor seguirá comprobándolo antes de cobrar.");

			var arr = FindArray(result.Data, "items", "catalog", "products");
			if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
			{
				foreach (var item in arr.EnumerateArray())
				{
					var id = Long(item, "id", 0);
					var name = Str(item, "name", "?");
					var price = Long(item, "price_bricks", Long(item, "price", 0));
					var desc = Str(item, "description", "");
					var assetType = Str(item, "asset_type", "asset");
					var creatorId = Long(item, "creator_id", 0);
					if (currentUserId > 0 && creatorId == currentUserId)
					{
						AddCard($"{name} — {price} Bricks", $"{desc} · Tipo: {assetType} · Es tu artículo", ("Gestionar", async () => await ShowMyCatalogItemsAsync()));
						continue;
					}
					if (ownedItemIds.Contains(id))
					{
						AddCard($"{name} — {price} Bricks", $"{desc} · Tipo: {assetType} · Ya está en tu inventario", ("Ver inventario", async () => await BuildInventoryPage()));
						continue;
					}

					var purchaseInProgress = false;
					AddCard($"{name} — {price} Bricks", $"{desc} · Tipo: {assetType}",
						("Comprar", async () =>
						{
							if (purchaseInProgress) return;
							purchaseInProgress = true;
							try
							{
								var purchase = await PurchaseCatalogItemAsync(id);
								if (purchase.Ok)
								{
									Toast($"Compraste {name}");
									await BuildCatalogPage();
								}
								else if (purchase.StatusCode == 409)
								{
									Toast("Este artículo ya está en tu inventario. No se ha realizado ningún cobro.", true);
									await BuildCatalogPage();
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
			else AddEmpty("El catálogo está vacío.");
		}

		AddSectionHeader("Mis artículos");
		if (_pageContainer == null) return;
		var mineBtn = new Button { Text = "Ver mis artículos y borradores" };
		mineBtn.Pressed += async () => await ShowMyCatalogItemsAsync();
		_pageContainer.AddChild(mineBtn);
	}

	private void AddCatalogItemCreationForm()
	{
		if (_pageContainer == null) return;

		var nameInput = new LineEdit
		{
			PlaceholderText = "Nombre del artículo (obligatorio)",
			SizeFlagsHorizontal = SizeFlags.ExpandFill
		};
		_pageContainer.AddChild(nameInput);

		var descriptionInput = new TextEdit
		{
			PlaceholderText = "Descripción (máximo 4000 caracteres)",
			CustomMinimumSize = new Vector2(0, 90),
			SizeFlagsHorizontal = SizeFlags.ExpandFill
		};
		_pageContainer.AddChild(descriptionInput);

		var priceInput = new SpinBox
		{
			MinValue = 0,
			MaxValue = 1000000000,
			Step = 1,
			Value = 0,
			SizeFlagsHorizontal = SizeFlags.ExpandFill
		};
		_pageContainer.AddChild(priceInput);

		var typeLabel = new Label { Text = "Tipo de recurso" };
		_pageContainer.AddChild(typeLabel);

		var assetTypeInput = new OptionButton { SizeFlagsHorizontal = SizeFlags.ExpandFill };
		string[] assetTypes =
		{
			"model", "mesh", "xml", "game", "atpf", "atpm", "atml", "atxm",
			"Decal", "Plugin", "Animation", "Audio", "MeshPart", "DynamicHead",
			"Video", "Bundle", "Accessories", "Hat", "FaceAccessory", "NeckAccessory",
			"ShoulderAccessory", "FrontAccessory", "BackAccessory", "WaistAccessory",
			"Gear", "ClassicClothing", "TShirt", "Shirt", "Pants", "HairAccessory",
			"Tops", "TShirtAccessory", "ShirtAccessory", "SweaterAccessory",
			"JacketAccessory", "Bottoms", "PantsAccessory", "ShortsAccessory",
			"SkirtsAccessory", "Shoes", "LeftShoeAccessory", "RightShoeAccessory",
			"EmoteAnimation", "Faces", "Place", "Badge", "GamePass",
			"AvatarAnimations", "BodyParts"
		};
		foreach (var assetType in assetTypes) assetTypeInput.AddItem(assetType);
		assetTypeInput.Selected = 0;
		_pageContainer.AddChild(assetTypeInput);

		string selectedAssetPath = "";
		var fileLabel = new Label
		{
			Text = "Ningún archivo seleccionado.",
			AutowrapMode = TextServer.AutowrapMode.WordSmart
		};
		_pageContainer.AddChild(fileLabel);

		var chooseFileButton = new Button { Text = "Seleccionar archivo del artículo" };
		chooseFileButton.Pressed += async () =>
		{
			var path = await PickFileAsync("Seleccionar archivo del artículo de catálogo");
			if (string.IsNullOrWhiteSpace(path)) return;
			selectedAssetPath = path;
			fileLabel.Text = $"Archivo: {Path.GetFileName(path)}";
		};
		_pageContainer.AddChild(chooseFileButton);

		var createButton = new Button { Text = "Crear borrador del artículo" };
		createButton.Pressed += async () =>
		{
			var itemName = nameInput.Text.Trim();
			var description = descriptionInput.Text.Trim();

			if (string.IsNullOrWhiteSpace(itemName))
			{
				Toast("Escribe un nombre para el artículo.", true);
				return;
			}
			if (itemName.Length > 100)
			{
				Toast("El nombre no puede superar 100 caracteres.", true);
				return;
			}
			if (description.Length > 4000)
			{
				Toast("La descripción no puede superar 4000 caracteres.", true);
				return;
			}
			if (string.IsNullOrWhiteSpace(selectedAssetPath) || !File.Exists(selectedAssetPath))
			{
				Toast("Selecciona un archivo válido para el artículo.", true);
				return;
			}

			try
			{
				var info = new FileInfo(selectedAssetPath);
				const long maxCatalogAssetBytes = 50L * 1024L * 1024L;
				if (info.Length <= 0 || info.Length > maxCatalogAssetBytes)
				{
					Toast("El archivo debe tener contenido y no superar 50 MiB.", true);
					return;
				}

				var bytes = File.ReadAllBytes(selectedAssetPath);
				var assetType = assetTypeInput.GetItemText(assetTypeInput.Selected);
				if (string.Equals(Path.GetExtension(selectedAssetPath), ".atpf", StringComparison.OrdinalIgnoreCase))
				{
					var normalized = AtpfCodec.NormalizeForPublishing(bytes, Path.GetFileNameWithoutExtension(selectedAssetPath));
					if (!normalized.ok) { Toast("El archivo ATPF no es válido: " + normalized.error, true); return; }
					bytes = normalized.bytes;
					assetType = "atpf";
					if (bytes.Length > maxCatalogAssetBytes)
					{ Toast("El ATPF normalizado supera el límite de 50 MiB.", true); return; }
				}
				var payload = new
				{
					name = itemName,
					description,
					price_bricks = (long)Math.Round(priceInput.Value),
					asset_type = assetType,
					asset_data_b64 = Convert.ToBase64String(bytes)
				};

				var created = await CreateCatalogItemAsync(payload);
				if (!created.Ok)
				{
					Toast("No se pudo crear el artículo: " + created.Error, true);
					return;
				}

				var itemId = Long(created.Data, "id", 0);
				Toast(itemId > 0
					? $"Borrador creado correctamente (ID {itemId})."
					: "Borrador creado correctamente.");
				await BuildCatalogPage();
			}
			catch (Exception ex)
			{
				Toast("Error leyendo o enviando el archivo: " + ex.Message, true);
			}
		};
		_pageContainer.AddChild(createButton);

		var note = new Label
		{
			Text = "La creación genera un borrador privado. Puedes publicarlo después desde «Mis artículos». El backend valida el tipo y el contenido del archivo.",
			AutowrapMode = TextServer.AutowrapMode.WordSmart
		};
		note.Modulate = new Color(0.72f, 0.72f, 0.78f);
		_pageContainer.AddChild(note);
	}

	private async Task ShowMyCatalogItemsAsync()
	{
		var result = await GetCatalogMineAsync();
		if (!result.Ok)
		{
			Toast("No se pudieron cargar tus artículos: " + result.Error, true);
			return;
		}

		ClearPage();
		AddSectionHeader("Mis artículos y borradores");
		var arr = FindArray(result.Data, "items", "catalog", "products");
		if (arr.ValueKind != JsonValueKind.Array || arr.GetArrayLength() == 0)
		{
			AddEmpty("Todavía no has creado artículos.");
			AddBackButton();
			return;
		}

		foreach (var item in arr.EnumerateArray())
		{
			var id = Long(item, "id", 0);
			var name = Str(item, "name", $"Artículo {id}");
			var description = Str(item, "description", "");
			var price = Long(item, "price_bricks", 0);
			var assetType = Str(item, "asset_type", "desconocido");
			var isPublished = string.Equals(Str(item, "published", "false"), "true", StringComparison.OrdinalIgnoreCase);
			var status = isPublished ? "Publicado" : "Borrador privado";

			if (isPublished)
			{
				AddCard($"{name} · {status}", $"{description} · {price} Bricks · {assetType}",
					("Eliminar", async () =>
					{
						var deleted = await DeleteCatalogItemAsync(id);
						if (deleted.Ok) { Toast("Artículo eliminado."); await ShowMyCatalogItemsAsync(); }
						else Toast("No se pudo eliminar: " + deleted.Error, true);
					})
				);
			}
			else
			{
				AddCard($"{name} · {status}", $"{description} · {price} Bricks · {assetType}",
					("Publicar", async () =>
					{
						var published = await PublishCatalogItemAsync(id);
						if (published.Ok) { Toast("Artículo publicado."); await ShowMyCatalogItemsAsync(); }
						else Toast("No se pudo publicar: " + published.Error, true);
					}),
					("Eliminar", async () =>
					{
						var deleted = await DeleteCatalogItemAsync(id);
						if (deleted.Ok) { Toast("Borrador eliminado."); await ShowMyCatalogItemsAsync(); }
						else Toast("No se pudo eliminar: " + deleted.Error, true);
					})
				);
			}
		}

		AddBackButton();
	}

	private async Task BuildWalletPage()
	{
		ClearPage();
		AddSectionHeader("Cartera");

		var result = await GetWalletAsync();
		if (result.Ok)
		{
			AddInfoRow("Saldo", Long(result.Data, "balance", 0) + " monedas");
			AddInfoRow("Moneda", Str(result.Data, "currency", "coins"));
		}
		else AddError("No se pudo cargar la cartera: " + result.Error);

		AddSectionHeader("Transacciones recientes");
		var txResult = await GetTransactionsAsync();
		if (txResult.Ok)
		{
			var arr = FindArray(txResult.Data, "transactions", "items", "history");
			if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
			{
				foreach (var tx in arr.EnumerateArray())
				{
					var amount = Long(tx, "amount", 0);
					var kind = Str(tx, "type", Str(tx, "kind", "?"));
					var reason = Str(tx, "description", Str(tx, "reason", ""));
					var sign = amount >= 0 ? "+" : "";
					AddCard($"{kind}: {sign}{amount}", reason);
				}
			}
			else AddEmpty("Sin transacciones.");
		}

		AddSectionHeader("Canjear código");
		if (_pageContainer == null) return;
		var codeInput = new LineEdit { PlaceholderText = "Código", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddChild(codeInput);
		var redeemBtn = new Button { Text = "Canjear" };
		redeemBtn.Pressed += async () =>
		{
			var r = await RedeemCodeAsync(codeInput.Text);
			if (r.Ok) { Toast("Código canjeado"); await BuildWalletPage(); }
			else Toast("Error: " + r.Error, true);
		};
		_pageContainer.AddChild(redeemBtn);
	}

	private Task BuildInventoryPage() => BuildInventoryPageFiltered("");

	private async Task BuildInventoryPageFiltered(string categoryFilter)
	{
		ClearPage();
		var pageGeneration = _pageGeneration;
		AddSectionHeader("Inventario");
		AddInfoRow("Tu inventario", "Consulta y administra tus artículos. También puedes abrir el inventario público de otro usuario si su privacidad lo permite.");
		var otherUserInput = new LineEdit { PlaceholderText = "Nombre de usuario o ID de otro usuario", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer?.AddChild(otherUserInput);
		var otherInventoryButton = new Button { Text = "Ver inventario de otro usuario" };
		otherInventoryButton.Pressed += async () => await OpenUserInventoryLookupAsync(otherUserInput.Text.Trim());
		_pageContainer?.AddChild(otherInventoryButton);

		var categoriesResult = await GetInventoryCategoriesAsync();
		if (!IsPageGenerationCurrent(pageGeneration)) return;
		if (categoriesResult.Ok)
		{
			AddSectionHeader("Categorías de inventario");
			AddCard("Todas las categorías", "Mostrar todos los artículos.",
				("Mostrar todo", async () => await BuildInventoryPageFiltered(""))
			);
			AddCategoryTree(categoriesResult.Data, true);
		}
		else
		{
			AddError("No se pudieron cargar las categorías de inventario: " + categoriesResult.Error);
		}

		AddSectionHeader(string.IsNullOrWhiteSpace(categoryFilter)
			? "Tus artículos"
			: "Tus artículos · " + categoryFilter);

		var userId = Long(User, "id", 0);
		if (userId == 0)
		{
			var me = await GetMeAsync();
			if (!IsPageGenerationCurrent(pageGeneration)) return;
			if (me.Ok) userId = Long(me.Data, "id", Long(me.Data, "user_id", 0));
		}
		if (userId == 0) { AddError("No se pudo determinar el ID del usuario."); return; }

		var result = await GetUserInventoryAsync(userId, categoryFilter);
		if (!IsPageGenerationCurrent(pageGeneration)) return;
		if (!result.Ok)
		{
			AddError("No se pudo cargar el inventario: " + result.Error);
			return;
		}

		var arr = FindArray(result.Data, "items", "inventory");
		if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
		{
			foreach (var item in arr.EnumerateArray())
			{
				var name = Str(item, "name", "?");
				var cat = Str(item, "category", Str(item, "category_type", "?"));
				var subcategory = Str(item, "subcategory", "");
				var qty = Int(item, "quantity", 1);
				var itemId = Long(item, "id", Long(item, "catalog_item_id", 0));
				var categoryInfo = string.IsNullOrWhiteSpace(subcategory)
					? $"Categoría: {cat}"
					: $"Categoría: {cat} · Subcategoría: {subcategory}";
				AddCard($"{name} (x{qty})", categoryInfo,
					("Equipar", async () =>
					{
						var r = await WearAvatarItemAsync(itemId);
						if (r.Ok) { Toast("Equipado"); await BuildInventoryPageFiltered(categoryFilter); }
						else Toast("No se pudo equipar (puede no ser un artículo compatible con avatar): " + r.Error, true);
					})
				);
			}
		}
		else AddEmpty(string.IsNullOrWhiteSpace(categoryFilter)
			? "Tu inventario está vacío."
			: "No hay artículos en esta categoría.");
	}

		private async Task BuildAvatarPage() => await BuildAvatarEditorPage();

	private void AddCategoryTree(JsonElement responseData, bool allowInventoryFilter)
	{
		var categories = FindArray(responseData, "categories", "items");
		if (categories.ValueKind != JsonValueKind.Array || categories.GetArrayLength() == 0)
		{
			AddEmpty("El servidor no ha devuelto categorías.");
			return;
		}

		void AddNodes(JsonElement nodes, string parentName = "", int depth = 0)
		{
			if (nodes.ValueKind != JsonValueKind.Array) return;
			foreach (var category in nodes.EnumerateArray())
			{
				var categoryName = Str(category, "name", Str(category, "display_name", "Categoría"));
				var displayName = Str(category, "displayName", Str(category, "display_name", categoryName));
				var categoryType = Str(category, "categoryType", Str(category, "category_type", categoryName));
				var filterValue = depth == 0 ? categoryName : categoryType;
				var prefix = depth == 0 ? "" : new string(' ', depth * 3);
				var description = depth == 0
					? $"Categoría: {categoryName} · Tipo: {categoryType}"
					: $"Subcategoría de {parentName} · Tipo: {categoryType}";

				if (allowInventoryFilter)
				{
					AddCard(prefix + displayName, description,
						("Filtrar", async () => await BuildInventoryPageFiltered(filterValue)));
				}
				else AddCard(prefix + displayName, description);

				var children = FindArray(category, "items", "subcategories", "children");
				AddNodes(children, displayName, depth + 1);
			}
		}

		AddNodes(categories);
	}

	private async Task BuildGamesPage()
	{
		ClearPage();
		AddSectionHeader("Mis juegos");

		var result = await GetMyGamesAsync();
		if (result.Ok)
		{
			var arr = FindArray(result.Data, "games", "items");
			if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
			{
				foreach (var game in arr.EnumerateArray())
				{
					var id = Long(game, "id", 0);
					var name = Str(game, "name", "?");
					var desc = Str(game, "description", "");
					AddCard(name, desc,
						("Estado", async () =>
						{
							var r = await GetPublishStatusAsync(id);
							if (r.Ok)
							{
								ClearPage();
								AddSectionHeader($"Publicación: {name}");
								ShowJsonTree(r.Data);
								AddBackButton();
							}
							else Toast("Error: " + r.Error, true);
						}),
						("Borrar", async () =>
						{
							var r = await DeleteGameAsync(id);
							if (r.Ok) { Toast("Juego eliminado"); await BuildGamesPage(); }
							else Toast("Error: " + r.Error, true);
						})
					);
				}
			}
			else AddEmpty("No tienes juegos publicados.");
		}
		else AddError("No se pudo cargar tus juegos: " + result.Error);

		AddSectionHeader("Crear nuevo juego");
		if (_pageContainer == null) return;
		var nameInput = new LineEdit { PlaceholderText = "Nombre del juego", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var descInput = new LineEdit { PlaceholderText = "Descripción", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddChild(nameInput);
		_pageContainer.AddChild(descInput);
		var createBtn = new Button { Text = "Crear" };
		createBtn.Pressed += async () =>
		{
			if (string.IsNullOrWhiteSpace(nameInput.Text)) { Toast("Nombre requerido", true); return; }
			var r = await CreateGameAsync(nameInput.Text, descInput.Text);
			if (r.Ok) { Toast("Juego creado"); await BuildGamesPage(); }
			else Toast("Error: " + r.Error, true);
		};
		_pageContainer.AddChild(createBtn);

		AddSectionHeader("Todos los juegos");
		var all = await GetGamesAsync();
		if (all.Ok)
		{
			var arr = FindArray(all.Data, "games", "items");
			if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
			{
				foreach (var game in arr.EnumerateArray())
				{
					var id = Long(game, "id", 0);
					var name = Str(game, "name", "?");
					AddCard(name, Str(game, "description", ""),
						("Unirse", async () =>
						{
							await NavigateTo("player", BuildPlayerPage);
							await StartPlayerJoinAsync(id, name);
						})
					);
				}
			}
			else AddEmpty("Sin juegos disponibles.");
		}
	}

	// =================================================================
	// Grupos / Chats / Foros / Presencia / Admin
	// =================================================================

			private async Task BuildGroupsPage()
	{
		ClearPage();
		AddSectionHeader("Grupos");

		var result = await GetGroupsAsync();
		if (result.Ok)
		{
			var arr = FindArray(result.Data, "groups", "items");
			if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
			{
				foreach (var group in arr.EnumerateArray())
				{
					var id = Long(group, "id", 0);
					var name = Str(group, "name", "?");
					var desc = Str(group, "description", "");
					var joinPolicy = Str(group, "join_policy", "open");
					var membersCount = Int(group, "members_count", Int(group, "member_count", 0));

					var subtitle = string.IsNullOrEmpty(desc)
						? $"{joinPolicy} · {membersCount} miembros"
						: $"{desc} · {joinPolicy} · {membersCount} miembros";

					AddCard(name, subtitle,
						("Ver ficha", async () => await ShowGroupDetailAsync(id)),
						("⚙️ Configurar", async () => await BuildGroupSettingsPage(id)),
						("👥 Miembros", async () => await BuildGroupMembersPage(id)),
						("🛡️ Roles", async () => await BuildGroupRolesPage(id)),
						("📢 Anuncios", async () => await BuildGroupAnnouncementsPage(id)),
						("Unirse", async () =>
						{
							var r = await JoinGroupAsync(id);
							if (r.Ok) { Toast("Te uniste al grupo"); await BuildGroupsPage(); }
							else Toast("Error: " + r.Error, true);
						})
					);
				}
			}
			else AddEmpty("No hay grupos.");
		}
		else AddError("No se pudo cargar grupos: " + result.Error);

		AddSectionHeader("Crear grupo de comunidad");
		if (_pageContainer == null) return;

		var nameInput = new LineEdit { PlaceholderText = "Nombre del grupo", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var descInput = new LineEdit { PlaceholderText = "Descripción", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var policyInput = new OptionButton();
		policyInput.AddItem("open", 0);
		policyInput.AddItem("invite_only", 1);
		policyInput.AddItem("closed", 2);
		var maxInput = new LineEdit { PlaceholderText = "Máx. miembros (opcional)", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var iconInput = new LineEdit { PlaceholderText = "URL icono (opcional)", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var coverInput = new LineEdit { PlaceholderText = "URL cover (opcional)", SizeFlagsHorizontal = SizeFlags.ExpandFill };

		_pageContainer.AddChild(new Label { Text = "Nombre:" });
		_pageContainer.AddChild(nameInput);
		_pageContainer.AddChild(new Label { Text = "Descripción:" });
		_pageContainer.AddChild(descInput);
		_pageContainer.AddChild(new Label { Text = "Política de ingreso:" });
		_pageContainer.AddChild(policyInput);
		_pageContainer.AddChild(new Label { Text = "Máximo de miembros:" });
		_pageContainer.AddChild(maxInput);
		_pageContainer.AddChild(new Label { Text = "URL del icono:" });
		_pageContainer.AddChild(iconInput);
		_pageContainer.AddChild(new Label { Text = "URL del cover:" });
		_pageContainer.AddChild(coverInput);

		var createBtn = new Button { Text = "Crear grupo" };
		createBtn.Pressed += async () =>
		{
			if (string.IsNullOrWhiteSpace(nameInput.Text)) { Toast("Nombre requerido", true); return; }
			var payload = new Dictionary<string, object?>
			{
				["name"] = nameInput.Text,
				["description"] = descInput.Text,
				["join_policy"] = policyInput.GetItemText(policyInput.Selected),
				["max_members"] = string.IsNullOrWhiteSpace(maxInput.Text) ? 0 : int.Parse(maxInput.Text),
				["icon_url"] = iconInput.Text,
				["cover_url"] = coverInput.Text
			};
			var r = await CreateGroupAsync(payload);
			if (r.Ok) { Toast("Grupo creado"); await BuildGroupsPage(); }
			else Toast("Error: " + r.Error, true);
		};
		_pageContainer.AddChild(createBtn);

		AddSectionHeader("Invitaciones pendientes");
		var inv = await GetMyGroupInvitesAsync();
		if (inv.Ok)
		{
			var arr = FindArray(inv.Data, "invites", "groups", "items");
			if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
			{
				foreach (var invite in arr.EnumerateArray())
				{
					var gid = Long(invite, "group_id", Long(invite, "id", 0));
					var gname = Str(invite, "group_name", Str(invite, "name", "?"));
					AddCard(gname, "Invitación pendiente",
						("Aceptar", async () =>
						{
							var r = await AcceptGroupInviteAsync(gid);
							if (r.Ok) { Toast("Invitación aceptada"); await BuildGroupsPage(); }
							else Toast("Error: " + r.Error, true);
						}),
						("Rechazar", async () =>
						{
							Toast("Invitación rechazada");
							await BuildGroupsPage();
						})
					);
				}
			}
			else AddEmpty("Sin invitaciones pendientes.");
		}

		AddBackButton();
	}

	/// <summary>Ficha detallada de un grupo: cabecera, imagen, descripción y acciones.</summary>
	private async Task ShowGroupDetailAsync(long groupId)
	{
		ClearPage();
		var pageGeneration = _pageGeneration;
		AddSectionHeader("Ficha del grupo");

		var resp = await GetGroupAsync(groupId);
		if (!IsPageGenerationCurrent(pageGeneration)) return;
		if (!resp.Ok) { AddError("No se pudo cargar el grupo: " + resp.Error); return; }

		var g = resp.Data;
		var name = Str(g, "name", "?");
		var desc = Str(g, "description", "");
		var policy = Str(g, "join_policy", "open");
		var maxMembers = Int(g, "max_members", 0);
		var memberCount = Int(g, "members_count", Int(g, "member_count", 0));
		var owner = Str(g, "owner_username", Str(g, "owner", "?"));
		var iconUrl = Str(g, "group_icon", Str(g, "icon_url", ""));
		var coverUrl = Str(g, "cover_url", "");

		if (_pageContainer == null) return;

		// Cabecera visual: icono + título + subtítulo
		var header = new HBoxContainer();
		header.AddThemeConstantOverride("separation", 16);
		_pageContainer.AddChild(header);

		await AddImageBoxAsync(header, iconUrl, 100, pageGeneration);
		if (!IsPageGenerationCurrent(pageGeneration)) return;

		var headerText = new VBoxContainer { SizeFlagsHorizontal = SizeFlags.ExpandFill };
		headerText.AddThemeConstantOverride("separation", 4);
		header.AddChild(headerText);

		var titleLabel = new Label { Text = name };
		titleLabel.AddThemeFontSizeOverride("font_size", 22);
		headerText.AddChild(titleLabel);

		var metaLabel = new Label
		{
			Text = $"{memberCount}" + (maxMembers > 0 ? $" / {maxMembers}" : "") + $" miembros · {policy} · dueño: {owner}",
			Modulate = new Color(0.75f, 0.75f, 0.8f),
			AutowrapMode = TextServer.AutowrapMode.WordSmart
		};
		headerText.AddChild(metaLabel);

		// Cover (si existe)
		if (!string.IsNullOrEmpty(coverUrl))
		{
			await AddImageBoxAsync(_pageContainer, coverUrl, 160, pageGeneration, expandHorizontal: true);
			if (!IsPageGenerationCurrent(pageGeneration)) return;
		}

		if (!string.IsNullOrEmpty(desc))
		{
			AddSectionHeader("Descripción");
			var descLabel = new Label
			{
				Text = desc,
				AutowrapMode = TextServer.AutowrapMode.WordSmart,
				SizeFlagsHorizontal = SizeFlags.ExpandFill
			};
			_pageContainer.AddChild(descLabel);
		}

		AddSectionHeader("Acciones");
		var actions = new HFlowContainer();
		actions.AddThemeConstantOverride("h_separation", 8);
		actions.AddThemeConstantOverride("v_separation", 8);
		_pageContainer.AddChild(actions);

		AddActionButton(actions, "⚙️ Configurar", async () => await BuildGroupSettingsPage(groupId));
		AddActionButton(actions, "👥 Miembros", async () => await BuildGroupMembersPage(groupId));
		AddActionButton(actions, "🛡️ Roles", async () => await BuildGroupRolesPage(groupId));
		AddActionButton(actions, "📢 Anuncios", async () => await BuildGroupAnnouncementsPage(groupId));
		AddActionButton(actions, "🚪 Unirse", async () =>
		{
			var r = await JoinGroupAsync(groupId);
			if (r.Ok) Toast("Te uniste al grupo");
			else Toast("Error: " + r.Error, true);
		});
		AddActionButton(actions, "🚶 Salir", async () =>
		{
			var r = await LeaveGroupAsync(groupId);
			if (r.Ok) { Toast("Saliste del grupo"); await BuildGroupsPage(); }
			else Toast("Error: " + r.Error, true);
		});

		AddBackButton();
	}

	/// <summary>Botón con acción async y manejo de errores comunes.</summary>
	private void AddActionButton(Container parent, string label, Func<Task> action)
	{
		var btn = new Button { Text = label };
		btn.Pressed += async () =>
		{
			try { await action(); }
			catch (Exception ex) { Toast("Error: " + ex.Message, true); }
		};
		parent.AddChild(btn);
	}

	private long CurrentChatUserId() => Long(User, "id", Long(User, "user_id", 0));

	private string CurrentChatUsername()
	{
		var username = Str(User, "username", "").Trim();
		return string.IsNullOrWhiteSpace(username) ? "Tú" : username;
	}

	private static string ChatMemberUsername(JsonElement member)
	{
		return Str(member, "username", Str(member, "user_name", "")).Trim();
	}

	private string ResolveChatTitle(JsonElement chat, long chatId)
	{
		var kind = Str(chat, "kind", Str(chat, "type", "")).Trim().ToLowerInvariant();
		var configuredName = Str(chat, "name", Str(chat, "title", "")).Trim();
		if (kind is "dm" or "direct" or "direct_message")
		{
			var members = FindArray(chat, "members", "participants", "users");
			if (members.ValueKind == JsonValueKind.Array)
			{
				var currentUserId = CurrentChatUserId();
				foreach (var member in members.EnumerateArray())
				{
					var memberId = Long(member, "user_id", Long(member, "id", 0));
					if (memberId > 0 && memberId != currentUserId)
					{
						var username = ChatMemberUsername(member);
						if (!string.IsNullOrWhiteSpace(username)) return username;
					}
				}
			}
			return string.IsNullOrWhiteSpace(configuredName) ? $"Chat directo #{chatId}" : configuredName;
		}

		if (!string.IsNullOrWhiteSpace(configuredName)) return configuredName;
		return kind == "group" ? $"Chat grupal #{chatId}" : $"Chat #{chatId}";
	}

	private string ResolveChatMessageSender(JsonElement message, JsonElement chat)
	{
		var username = Str(message, "sender_username",
			Str(message, "sender_name", Str(message, "username", ""))).Trim();
		if (!string.IsNullOrWhiteSpace(username)) return username;

		if (message.TryGetProperty("sender", out var senderObject) && senderObject.ValueKind == JsonValueKind.Object)
		{
			username = Str(senderObject, "username", Str(senderObject, "name", "")).Trim();
			if (!string.IsNullOrWhiteSpace(username)) return username;
		}
		var legacySender = Str(message, "sender", Str(message, "from", "")).Trim();
		if (!string.IsNullOrWhiteSpace(legacySender) && legacySender != "?") return legacySender;

		var senderId = Long(message, "sender_id", Long(message, "user_id", Long(message, "from_user_id", 0)));
		if (senderId > 0)
		{
			if (senderId == CurrentChatUserId()) return CurrentChatUsername();
			var members = FindArray(chat, "members", "participants", "users");
			if (members.ValueKind == JsonValueKind.Array)
			{
				foreach (var member in members.EnumerateArray())
				{
					var memberId = Long(member, "user_id", Long(member, "id", 0));
					if (memberId == senderId)
					{
						username = ChatMemberUsername(member);
						if (!string.IsNullOrWhiteSpace(username)) return username;
					}
				}
			}
			return $"Usuario #{senderId}";
		}
		return "Usuario desconocido";
	}

	private async Task BuildChatsPage()
	{
		ClearPage();
		AddSectionHeader("Chats de la plataforma");

		var result = await GetChatsAsync();
		if (result.Ok)
		{
			var arr = FindArray(result.Data, "chats", "items");
			if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
			{
				foreach (var chat in arr.EnumerateArray())
				{
					var id = Long(chat, "id", 0);
					var name = ResolveChatTitle(chat, id);
					var kind = Str(chat, "kind", Str(chat, "type", "chat")).Trim().ToLowerInvariant();
					var kindLabel = kind is "dm" or "direct" or "direct_message" ? "DM" : kind == "group" ? "Grupal" : kind;
					AddCard($"{name} ({kindLabel})", null,
						("Abrir", async () =>
						{
							var r = await GetChatMessagesAsync(id);
							if (!r.Ok) { Toast("Error: " + r.Error, true); return; }
							ClearPage();
							AddSectionHeader(name);
							var msgs = FindArray(r.Data, "messages", "items");
							if (msgs.ValueKind == JsonValueKind.Array && msgs.GetArrayLength() > 0)
							{
								foreach (var msg in msgs.EnumerateArray())
								{
									var body = Str(msg, "body", Str(msg, "message", ""));
									var sender = ResolveChatMessageSender(msg, chat);
									AddCard(sender, body);
								}
							}
							else AddEmpty("Sin mensajes.");

							if (_pageContainer == null) return;
							var msgInput = new LineEdit { PlaceholderText = "Escribe un mensaje...", SizeFlagsHorizontal = SizeFlags.ExpandFill };
							_pageContainer.AddChild(msgInput);
							var sendBtn = new Button { Text = "Enviar" };
							sendBtn.Pressed += async () =>
							{
								var text = msgInput.Text.Trim();
								if (string.IsNullOrWhiteSpace(text)) return;
								var sr = await SendChatMessageAsync(id, text);
								if (sr.Ok)
								{
									msgInput.Text = "";
									Toast("Mensaje enviado");
								}
								else Toast("Error: " + sr.Error, true);
							};
							_pageContainer.AddChild(sendBtn);
							AddBackButton();
						})
					);
				}
			}
			else AddEmpty("No tienes chats.");
		}
		else AddError("No se pudo cargar chats: " + result.Error);

		AddSectionHeader("Crear chat grupal");
		if (_pageContainer == null) return;
		var chatName = new LineEdit { PlaceholderText = "Nombre del grupo de chat", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var memberIds = new LineEdit { PlaceholderText = "IDs de miembros separados por coma (ej: 2,3,4)", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddChild(new Label { Text = "Nombre:" });
		_pageContainer.AddChild(chatName);
		_pageContainer.AddChild(new Label { Text = "Miembros:" });
		_pageContainer.AddChild(memberIds);

		var createGroupChatBtn = new Button { Text = "Crear chat grupal" };
		createGroupChatBtn.Pressed += async () =>
		{
			if (string.IsNullOrWhiteSpace(chatName.Text)) { Toast("Nombre requerido", true); return; }
			var rawIds = memberIds.Text.Trim();
			if (string.IsNullOrWhiteSpace(rawIds)) { Toast("Añade al menos un ID de amigo.", true); return; }
			var ids = rawIds.Split(',', StringSplitOptions.TrimEntries);
			var list = new List<long>();
			foreach (var rawId in ids)
			{
				if (!long.TryParse(rawId, out var userId) || userId <= 0)
				{
					Toast($"ID de miembro no válido: '{rawId}'. No se ha creado el chat.", true);
					return;
				}
				if (!list.Contains(userId)) list.Add(userId);
			}
			if (list.Count > 50) { Toast("Puedes añadir como máximo 50 miembros.", true); return; }
			createGroupChatBtn.Disabled = true;
			var r = await CreateGroupChatAsync(new { name = chatName.Text.Trim(), member_ids = list.ToArray() });
			createGroupChatBtn.Disabled = false;
			if (r.Ok) { Toast("Chat grupal creado"); await BuildChatsPage(); }
			else Toast("Error: " + r.Error, true);
		};
		_pageContainer.AddChild(createGroupChatBtn);

		AddSectionHeader("Abrir chat directo (DM)");
		var dmInput = new LineEdit { PlaceholderText = "ID del usuario", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddChild(dmInput);
		var dmBtn = new Button { Text = "Abrir DM" };
		dmBtn.Pressed += async () =>
		{
			if (!long.TryParse(dmInput.Text, out var uid)) { Toast("ID inválido", true); return; }
			var r = await OpenDirectMessageAsync(uid);
			if (r.Ok) { Toast("Chat abierto"); await BuildChatsPage(); }
			else Toast("Error: " + r.Error, true);
		};
		_pageContainer.AddChild(dmBtn);
	}

	private async Task BuildForumsPage()
	{
		ClearPage();
		AddSectionHeader("Foros");

		// Determinar permisos consultando al backend. GET /admin/admins solo
		// responde correctamente a una sesión administradora; no confiar en
		// un role enviado o almacenado únicamente en el cliente.
		var isAdmin = false;
		if (IsAuthenticated())
		{
			var me = await GetMeAsync();
			if (me.Ok)
				CacheAuthenticatedUser(me.Data);

			// is_admin viene del perfil autenticado del backend. Si el servidor no
			// lo incluye, verificamos el permiso mediante el endpoint admin-only.
			isAdmin = ReadForumSetting(User, "is_admin", false);
			if (!isAdmin)
			{
				var adminProbe = await ListAdminsAsync();
				isAdmin = adminProbe.Ok;
			}
		}

		var result = await GetForumsAsync();
		if (!result.Ok)
		{
			AddError("No se pudo cargar foros: " + result.Error);
		}
		else
		{
			var arr = FindArray(result.Data, "forums", "items");
			if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
			{
				foreach (var forum in arr.EnumerateArray())
				{
					var id = Long(forum, "id", 0);
					var name = Str(forum, "name", Str(forum, "title", "?"));
					var desc = Str(forum, "description", "");
					var settings = forum.ValueKind == JsonValueKind.Object &&
						forum.TryGetProperty("settings", out var forumSettings)
							? forumSettings : default;
					var locked = ReadForumSetting(settings, "locked", false);
					var allowReplies = ReadForumSetting(settings, "allow_replies", true);
					var status = locked ? "Bloqueado" : (allowReplies ? "Abierto" : "Respuestas desactivadas");
					var subtitle = string.IsNullOrWhiteSpace(desc)
						? $"Foro #{id} · {status}"
						: $"{desc} · {status}";

					if (isAdmin)
					{
						AddCard(name, subtitle,
							("Ver posts", async () => await ShowForumPostsAsync(id, name)),
						("⚙ Configurar", async () => await ShowForumSettingsAsync(id, name, locked, allowReplies))
						);
					}
					else
					{
						AddCard(name, subtitle,
							("Ver posts", async () => await ShowForumPostsAsync(id, name))
						);
					}
				}
			}
			else AddEmpty("No hay foros todavía.");
		}

		if (isAdmin)
		{
			AddSectionHeader("Administración · Crear foro");
			if (_pageContainer == null) return;

			var forumName = new LineEdit
			{
				PlaceholderText = "Nombre del foro (máximo 80 caracteres)",
				MaxLength = 80,
				SizeFlagsHorizontal = SizeFlags.ExpandFill
			};
			var forumDesc = new TextEdit
			{
				PlaceholderText = "Descripción (máximo 2000 caracteres)",
				CustomMinimumSize = new Vector2(0, 90),
				SizeFlagsHorizontal = SizeFlags.ExpandFill
			};
			_pageContainer.AddChild(new Label { Text = "Nombre:" });
			_pageContainer.AddChild(forumName);
			_pageContainer.AddChild(new Label { Text = "Descripción:" });
			_pageContainer.AddChild(forumDesc);

			var createForumBtn = new Button { Text = "Crear foro" };
			createForumBtn.Pressed += async () =>
			{
				var name = forumName.Text.Trim();
				var description = forumDesc.Text.Trim();
				if (name.Length == 0) { Toast("El nombre del foro es obligatorio.", true); return; }
				if (System.Text.Encoding.UTF8.GetByteCount(name) > 80) { Toast("El nombre admite como máximo 80 bytes UTF-8.", true); return; }
				if (System.Text.Encoding.UTF8.GetByteCount(description) > 2000) { Toast("La descripción admite como máximo 2000 bytes UTF-8.", true); return; }

				createForumBtn.Disabled = true;
				var created = await CreateForumAsync(new { name, description });
				createForumBtn.Disabled = false;
				if (created.Ok)
				{
					Toast("Foro creado correctamente.");
					await BuildForumsPage();
				}
				else
					Toast("No se pudo crear el foro: " + created.Error, true);
			};
			_pageContainer.AddChild(createForumBtn);

			AddSectionHeader("Categorías");
			var categoryInfo = new Label
			{
				Text = "La API Go conectada actualmente no implementa categorías independientes para los foros. Solo define GET/POST /forums y PATCH /forums/{id}/settings; no existe un endpoint ni un modelo persistente para crear/listar categorías. Para que las categorías se sincronicen entre usuarios hay que añadir primero ese recurso al backend.",
				AutowrapMode = TextServer.AutowrapMode.WordSmart,
				SizeFlagsHorizontal = SizeFlags.ExpandFill
			};
			categoryInfo.AddThemeColorOverride("font_color", new Color(0.78f, 0.78f, 0.82f));
			_pageContainer.AddChild(categoryInfo);
		}

		AddBackButton();
	}

	private static bool ReadForumSetting(JsonElement settings, string key, bool fallback)
	{
		if (settings.ValueKind == JsonValueKind.Object &&
			settings.TryGetProperty(key, out var value) &&
			(value.ValueKind == JsonValueKind.True || value.ValueKind == JsonValueKind.False))
			return value.GetBoolean();
		return fallback;
	}

	private Task ShowForumSettingsAsync(long forumId, string forumName, bool currentLocked, bool currentAllowReplies)
	{
		var dialog = new AcceptDialog { Title = "Configurar foro · " + forumName };
		var layout = new VBoxContainer();
		layout.AddThemeConstantOverride("separation", 10);

		var lockedToggle = new CheckButton
		{
			Text = "Foro bloqueado (solo administradores pueden publicar/responder)",
			ButtonPressed = currentLocked
		};
		var repliesToggle = new CheckButton
		{
			Text = "Permitir respuestas",
			ButtonPressed = currentAllowReplies
		};
		layout.AddChild(lockedToggle);
		layout.AddChild(repliesToggle);
		dialog.AddChild(layout);

		dialog.Confirmed += async () =>
		{
			var payload = new
			{
				settings_json = new
				{
					locked = lockedToggle.ButtonPressed,
					allow_replies = repliesToggle.ButtonPressed
				}
			};
			var updated = await UpdateForumSettingsAsync(forumId, payload);
			if (updated.Ok)
			{
				Toast("Ajustes del foro guardados.");
				await BuildForumsPage();
			}
			else
				Toast("No se pudieron guardar los ajustes: " + updated.Error, true);
			dialog.QueueFree();
		};
		dialog.Canceled += () => dialog.QueueFree();
		AddChild(dialog);
		dialog.PopupCentered(new Vector2I(560, 190));
		return Task.CompletedTask;
	}

	private async Task ShowForumPostsAsync(long forumId, string forumName)
	{
		ClearPage();
		AddSectionHeader($"📰 {forumName}");

		var r = await GetForumPostsAsync(forumId);
		if (!r.Ok) { AddError("No se pudieron cargar los posts: " + r.Error); AddBackButton(); return; }

		var posts = FindArray(r.Data, "posts", "items");
		if (posts.ValueKind == JsonValueKind.Array && posts.GetArrayLength() > 0)
		{
			foreach (var post in posts.EnumerateArray())
			{
				var pid = Long(post, "id", 0);
				var title = Str(post, "title", "(sin título)");
				var body = Str(post, "body", Str(post, "content", ""));
				var author = Str(post, "author", Str(post, "author_username", Str(post, "username", "?")));
				var replies = Int(post, "replies_count", Int(post, "reply_count", 0));
				var createdAt = Str(post, "created_at", "");

				// Tarjeta custom con más jerarquía visual que AddCard
				if (_pageContainer == null) return;
				var card = new PanelContainer();
				var style = new StyleBoxFlat
				{
					BgColor = new Color(0.18f, 0.18f, 0.22f),
					BorderColor = new Color(0.28f, 0.28f, 0.34f),
					BorderWidthLeft = 3,
					ContentMarginLeft = 14, ContentMarginRight = 14, ContentMarginTop = 10, ContentMarginBottom = 10,
					CornerRadiusTopLeft = 4, CornerRadiusTopRight = 4, CornerRadiusBottomLeft = 4, CornerRadiusBottomRight = 4
				};
				card.AddThemeStyleboxOverride("panel", style);
				_pageContainer.AddChild(card);

				var vbox = new VBoxContainer { SizeFlagsHorizontal = SizeFlags.ExpandFill };
				vbox.AddThemeConstantOverride("separation", 4);
				card.AddChild(vbox);

				var titleLabel = new Label { Text = title };
				titleLabel.AddThemeFontSizeOverride("font_size", 16);
				vbox.AddChild(titleLabel);

				var metaLabel = new Label
				{
					Text = $"por {author}" + (string.IsNullOrEmpty(createdAt) ? "" : $" · {createdAt}") + $" · {replies} respuestas",
					Modulate = new Color(0.7f, 0.7f, 0.75f)
				};
				metaLabel.AddThemeFontSizeOverride("font_size", 12);
				vbox.AddChild(metaLabel);

				if (!string.IsNullOrEmpty(body))
				{
					var bodyLabel = new Label
					{
						Text = body,
						AutowrapMode = TextServer.AutowrapMode.WordSmart,
						SizeFlagsHorizontal = SizeFlags.ExpandFill
					};
					vbox.AddChild(bodyLabel);
				}

				var actions = new HBoxContainer();
				actions.AddThemeConstantOverride("separation", 8);
				vbox.AddChild(actions);

				var replyBtn = new Button { Text = "💬 Responder" };
				replyBtn.Pressed += () =>
				{
					var dialog = new AcceptDialog { Title = $"Responder a: {title}" };
					var dvbox = new VBoxContainer();
					var bodyIn = new LineEdit
					{
						PlaceholderText = "Tu respuesta...",
						SizeFlagsHorizontal = SizeFlags.ExpandFill
					};
					dvbox.AddChild(bodyIn);
					dialog.AddChild(dvbox);
					dialog.Confirmed += async () =>
					{
						if (string.IsNullOrWhiteSpace(bodyIn.Text)) { dialog.QueueFree(); return; }
						var rr = await CreatePostReplyAsync(pid, new { body = bodyIn.Text });
						if (rr.Ok) { Toast("Respuesta enviada"); await ShowForumPostsAsync(forumId, forumName); }
						else Toast("Error: " + rr.Error, true);
						dialog.QueueFree();
					};
					dialog.Canceled += () => dialog.QueueFree();
					AddChild(dialog);
					dialog.PopupCentered(new Vector2I(500, 140));
				};
				actions.AddChild(replyBtn);
			}
		}
		else AddEmpty("Sin posts todavía.");

		AddSectionHeader("Crear nuevo post");
		if (_pageContainer == null) return;
		var titleInput = new LineEdit { PlaceholderText = "Título del post", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var bodyInput = new LineEdit { PlaceholderText = "Contenido", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddChild(new Label { Text = "Título:" });
		_pageContainer.AddChild(titleInput);
		_pageContainer.AddChild(new Label { Text = "Contenido:" });
		_pageContainer.AddChild(bodyInput);
		var createPost = new Button { Text = "Crear post" };
		createPost.Pressed += async () =>
		{
			if (string.IsNullOrWhiteSpace(titleInput.Text)) { Toast("Título requerido", true); return; }
			var pr = await CreateForumPostAsync(forumId, new { title = titleInput.Text, body = bodyInput.Text });
			if (pr.Ok) { Toast("Post creado"); await ShowForumPostsAsync(forumId, forumName); }
			else Toast("Error: " + pr.Error, true);
		};
		_pageContainer.AddChild(createPost);

		var back = new Button { Text = "←  Volver a foros" };
		back.Pressed += async () => await BuildForumsPage();
		_pageContainer.AddChild(back);
	}

	private async Task BuildPresencePage()
	{
		ClearPage();
		AddSectionHeader("Estado de presencia");
		AddInfoRow("Estado actual", PresenceStatus switch
		{
			0 => "⚫ Offline",
			1 => "🟢 Online",
			2 => "🛠️ En Studio",
			3 => "🎮 En Juego",
			_ => "Desconocido"
		});
		AddInfoRow("Sesiones con heartbeat", _presenceSessions.Count.ToString());
		AddInfoRow("Valores", "0 = Offline · 1 = Online · 2 = En Studio · 3 = En Juego");

		AddSectionHeader("Cambiar estado");
		if (_pageContainer == null) return;
		var onlineBtn = new Button { Text = "🟢  Volver a Online" };
		onlineBtn.Pressed += async () =>
		{
			var result = await StartPresenceAsync("online");
			if (result.Ok) { Toast("Presencia actualizada: Online"); await BuildPresencePage(); }
			else Toast("No se pudo actualizar la presencia: " + result.Error, true);
		};
		_pageContainer.AddChild(onlineBtn);

		var studioBtn = new Button { Text = "🛠️  Iniciar sesión de Studio" };
		studioBtn.Pressed += async () =>
		{
			var result = await StartPresenceAsync("studio");
			if (result.Ok) { Toast("Presencia actualizada: En Studio"); await BuildPresencePage(); }
			else Toast("No se pudo iniciar Studio: " + result.Error, true);
		};
		_pageContainer.AddChild(studioBtn);

		var endActivitiesBtn = new Button { Text = "⏹️  Finalizar sesiones de Studio y Juego" };
		endActivitiesBtn.Pressed += async () =>
		{
			await EndPresenceAsync("studio");
			await EndPresenceAsync("game");
			Toast("Actividad finalizada. La presencia base sigue Online.");
			await BuildPresencePage();
		};
		_pageContainer.AddChild(endActivitiesBtn);

		var logoutBtn = new Button { Text = "⚫  Cerrar sesión y pasar a Offline" };
		logoutBtn.Pressed += async () =>
		{
			var logout = await LogoutAsync();
			if (logout.Ok)
			{
				Toast("Sesión cerrada. La presencia será Offline si no hay otros dispositivos activos.");
				ShowLoginScreen();
			}
			else Toast("No se pudo cerrar sesión: " + logout.Error, true);
		};
		_pageContainer.AddChild(logoutBtn);
		await Task.CompletedTask;
	}

	private async Task BuildAdminPage()
	{
		ClearPage();
		AddSectionHeader("Administración");

		var result = await GetAdminSettingsAsync();
		if (!result.Ok)
		{
			AddError("No tienes acceso de administrador o el servidor no responde: " + result.Error);
			AddBackButton();
			return;
		}

		AddSectionHeader("Ajustes de la plataforma");
		if (_pageContainer == null) return;

		// Fila de acción: editar ajustes
		var editBtn = new Button { Text = "✏️ Editar ajustes de la plataforma" };
		editBtn.Pressed += () =>
		{
			var dialog = new AcceptDialog { Title = "Editar ajustes" };
			var v = new VBoxContainer();
			var input = new TextEdit
			{
				Text = JsonSerializer.Serialize(result.Data, new JsonSerializerOptions { WriteIndented = true }),
				CustomMinimumSize = new Vector2(500, 300)
			};
			v.AddChild(new Label { Text = "Pega el JSON de ajustes actualizado:" });
			v.AddChild(input);
			dialog.AddChild(v);
			dialog.Confirmed += async () =>
			{
				try
				{
					using var doc = JsonDocument.Parse(input.Text);
					var sr = await SetAdminSettingsAsync(doc.RootElement.Clone());
					if (sr.Ok) { Toast("Ajustes guardados"); await BuildAdminPage(); }
					else Toast("Error: " + sr.Error, true);
				}
				catch (Exception ex) { Toast("JSON inválido: " + ex.Message, true); }
				dialog.QueueFree();
			};
			dialog.Canceled += () => dialog.QueueFree();
			AddChild(dialog);
			dialog.PopupCentered(new Vector2I(600, 400));
		};
		_pageContainer.AddChild(editBtn);

		ShowJsonAsKeyValue(result.Data, 240);

		AddSectionHeader("Administradores");
		var admins = await ListAdminsAsync();
		if (admins.Ok)
		{
			var arr = FindArray(admins.Data, "admins", "items");
			if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
			{
				foreach (var admin in arr.EnumerateArray())
				{
					var id = Long(admin, "user_id", Long(admin, "id", 0));
					var username = Str(admin, "username", "?");
					AddCard(username, $"ID: {id}",
						("Revocar", async () =>
						{
							var r = await RevokeAdminAsync(id);
							if (r.Ok) { Toast("Admin revocado"); await BuildAdminPage(); }
							else Toast("Error: " + r.Error, true);
						})
					);
				}
			}
			else AddEmpty("Sin administradores.");
		}

		AddSectionHeader("Conceder admin");
		if (_pageContainer == null) return;
		var userIdInput = new LineEdit { PlaceholderText = "ID de usuario", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddChild(userIdInput);
		var grantBtn = new Button { Text = "Conceder" };
		grantBtn.Pressed += async () =>
		{
			if (!long.TryParse(userIdInput.Text, out var uid)) { Toast("ID inválido", true); return; }
			var r = await GrantAdminAsync(uid);
			if (r.Ok) { Toast("Admin concedido"); await BuildAdminPage(); }
			else Toast("Error: " + r.Error, true);
		};
		_pageContainer.AddChild(grantBtn);

		AddBackButton();
	}
	// =================================================================
	// Configuración de grupo: icono, cover, miembros, roles, anuncios
	// =================================================================

	private async Task BuildGroupSettingsPage(long groupId)
	{
		ClearPage();
		var pageGeneration = _pageGeneration;
		AddSectionHeader("⚙️ Configuración del grupo");

		var groupResp = await GetGroupAsync(groupId);
		if (!IsPageGenerationCurrent(pageGeneration)) return;
		if (!groupResp.Ok)
		{
			AddError("No se pudo cargar el grupo: " + groupResp.Error);
			return;
		}

		var g = groupResp.Data;
		var currentName = Str(g, "name", "");
		var currentDesc = Str(g, "description", "");
		var currentJoin = Str(g, "join_policy", "open");
		var currentMax = Int(g, "max_members", 0);
		var currentIconUrl = Str(g, "group_icon", Str(g, "icon_url", ""));
		var currentCoverUrl = Str(g, "cover_url", "");

		if (_pageContainer == null) return;

		var previewRow = new HBoxContainer();
		previewRow.AddThemeConstantOverride("separation", 16);
		_pageContainer.AddChild(previewRow);

		await AddImageBoxAsync(previewRow, currentIconUrl, 80, pageGeneration);
		if (!IsPageGenerationCurrent(pageGeneration)) return;
		await AddImageBoxAsync(previewRow, currentCoverUrl, 80, pageGeneration);
		if (!IsPageGenerationCurrent(pageGeneration)) return;

		_pageContainer.AddChild(new Label { Text = "Nombre:" });
		var nameInput = new LineEdit { Text = currentName, SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddChild(nameInput);

		_pageContainer.AddChild(new Label { Text = "Descripción:" });
		var descInput = new LineEdit { Text = currentDesc, SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddChild(descInput);

		_pageContainer.AddChild(new Label { Text = "Política de ingreso:" });
		var policyInput = new OptionButton();
		policyInput.AddItem("open", 0);
		policyInput.AddItem("invite_only", 1);
		policyInput.AddItem("closed", 2);
		for (int i = 0; i < policyInput.GetItemCount(); i++)
			if (policyInput.GetItemText(i) == currentJoin) { policyInput.Selected = i; break; }
		_pageContainer.AddChild(policyInput);

		_pageContainer.AddChild(new Label { Text = "Máximo de miembros:" });
		var maxInput = new LineEdit { Text = currentMax.ToString(), SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddChild(maxInput);

		byte[]? iconBytes = null;
		byte[]? coverBytes = null;

		var iconRow = new HBoxContainer();
		_pageContainer.AddChild(iconRow);
		var iconLabel = new Label { Text = "Icono: (sin archivo)", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		iconRow.AddChild(iconLabel);
		var iconPick = new Button { Text = "Seleccionar archivo" };
		iconPick.Pressed += async () =>
		{
			var path = await PickFileAsync("Selecciona una imagen para el icono (PNG/JPG/GIF/WebP)");
			if (string.IsNullOrEmpty(path)) return;
			iconBytes = File.ReadAllBytes(path);
			iconLabel.Text = $"Icono: {Path.GetFileName(path)} ({iconBytes.Length} bytes)";
		};
		iconRow.AddChild(iconPick);

		var coverRow = new HBoxContainer();
		_pageContainer.AddChild(coverRow);
		var coverLabel = new Label { Text = "Cover: (sin archivo)", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		coverRow.AddChild(coverLabel);
		var coverPick = new Button { Text = "Seleccionar archivo" };
		coverPick.Pressed += async () =>
		{
			var path = await PickFileAsync("Selecciona una imagen para el cover (PNG/JPG/GIF/WebP)");
			if (string.IsNullOrEmpty(path)) return;
			coverBytes = File.ReadAllBytes(path);
			coverLabel.Text = $"Cover: {Path.GetFileName(path)} ({coverBytes.Length} bytes)";
		};
		coverRow.AddChild(coverPick);

		var saveBtn = new Button { Text = "💾 Guardar cambios" };
		saveBtn.Pressed += async () =>
		{
			var fields = new Dictionary<string, string>
			{
				["name"] = nameInput.Text.Trim(),
				["description"] = descInput.Text.Trim(),
				["join_policy"] = policyInput.GetItemText(policyInput.Selected),
				["max_members"] = maxInput.Text.Trim()
			};

			var files = new Dictionary<string, byte[]>();
			if (iconBytes != null) files["icon_file"] = iconBytes;
			if (coverBytes != null) files["cover_file"] = coverBytes;

			var r = await PatchMultipartAsync(
				$"{ApiRoot}/groups/{groupId}/settings",
				fields, files);

			if (r.Ok)
			{
				Toast("Configuración del grupo actualizada");
				await BuildGroupSettingsPage(groupId);
			}
			else Toast("Error: " + r.Error, true);
		};
		_pageContainer.AddChild(saveBtn);

		AddBackButton();
	}

	private async Task BuildGroupMembersPage(long groupId)
	{
		ClearPage();
		AddSectionHeader("👥 Miembros del grupo");

		var resp = await GetGroupAsync(groupId);
		if (!resp.Ok)
		{
			AddError("No se pudo cargar el grupo: " + resp.Error);
			return;
		}

		var members = FindArray(resp.Data, "members", "items");
		if (members.ValueKind != JsonValueKind.Array || members.GetArrayLength() == 0)
		{
			AddEmpty("El grupo no tiene miembros.");
			AddBackButton();
			return;
		}

		foreach (var m in members.EnumerateArray())
		{
			var userId = Long(m, "user_id", Long(m, "id", 0));
			var username = Str(m, "username", "?");
			var role = Str(m, "role", "member");

			AddCard($"{username} — {role}", $"ID: {userId}",
				("Cambiar rol", async () =>
				{
					var dialog = new AcceptDialog { Title = "Cambiar rol" };
					var v = new VBoxContainer();
					var roleInput = new LineEdit { Text = role, PlaceholderText = "Nombre del rol" };
					v.AddChild(roleInput);
					dialog.AddChild(v);
					dialog.Confirmed += async () =>
					{
						var r = await SetGroupMemberRoleAsync(groupId, userId, roleInput.Text.Trim());
						if (r.Ok) { Toast("Rol actualizado"); await BuildGroupMembersPage(groupId); }
						else Toast("Error: " + r.Error, true);
						dialog.QueueFree();
					};
					dialog.Canceled += () => dialog.QueueFree();
					AddChild(dialog);
					dialog.PopupCentered(new Vector2I(320, 120));
				}),
				("Expulsar", async () =>
				{
					var r = await RemoveGroupMemberAsync(groupId, userId);
					if (r.Ok) { Toast("Miembro expulsado"); await BuildGroupMembersPage(groupId); }
					else Toast("Error: " + r.Error, true);
				}),
				("Banear", async () =>
				{
					var r = await BanGroupMemberAsync(groupId, userId);
					if (r.Ok) { Toast("Miembro baneado"); await BuildGroupMembersPage(groupId); }
					else Toast("Error: " + r.Error, true);
				})
			);
		}

		AddBackButton();
	}

	private async Task BuildGroupRolesPage(long groupId)
	{
		ClearPage();
		AddSectionHeader("🛡️ Roles del grupo");

		var resp = await GetGroupRolesAsync(groupId);
		if (resp.Ok)
		{
			var roles = FindArray(resp.Data, "roles", "items");
			if (roles.ValueKind == JsonValueKind.Array && roles.GetArrayLength() > 0)
			{
				foreach (var role in roles.EnumerateArray())
				{
					var rName = Str(role, "name", "?");
					AddCard(rName, Str(role, "description", ""),
						("Editar", async () =>
						{
							var dialog = new AcceptDialog { Title = "Editar rol" };
							var v = new VBoxContainer();
							var nameIn = new LineEdit { Text = rName };
							var descIn = new LineEdit { Text = Str(role, "description", "") };
							v.AddChild(new Label { Text = "Nombre:" }); v.AddChild(nameIn);
							v.AddChild(new Label { Text = "Descripción:" }); v.AddChild(descIn);
							dialog.AddChild(v);
							dialog.Confirmed += async () =>
							{
								var r = await UpdateGroupRoleAsync(groupId, rName,
									new { name = nameIn.Text, description = descIn.Text });
								if (r.Ok) { Toast("Rol actualizado"); await BuildGroupRolesPage(groupId); }
								else Toast("Error: " + r.Error, true);
								dialog.QueueFree();
							};
							dialog.Canceled += () => dialog.QueueFree();
							AddChild(dialog);
							dialog.PopupCentered(new Vector2I(360, 180));
						}),
						("Eliminar", async () =>
						{
							var r = await DeleteGroupRoleAsync(groupId, rName);
							if (r.Ok) { Toast("Rol eliminado"); await BuildGroupRolesPage(groupId); }
							else Toast("Error: " + r.Error, true);
						})
					);
				}
			}
			else AddEmpty("Sin roles definidos.");
		}
		else AddError("No se pudieron cargar los roles: " + resp.Error);

		AddSectionHeader("Crear nuevo rol");
		if (_pageContainer == null) return;
		var newName = new LineEdit { PlaceholderText = "Nombre del rol" };
		var newDesc = new LineEdit { PlaceholderText = "Descripción" };
		_pageContainer.AddChild(newName);
		_pageContainer.AddChild(newDesc);
		var createBtn = new Button { Text = "Crear rol" };
		createBtn.Pressed += async () =>
		{
			if (string.IsNullOrWhiteSpace(newName.Text)) { Toast("Nombre requerido", true); return; }
			var r = await CreateGroupRoleAsync(groupId,
				new { name = newName.Text.Trim(), description = newDesc.Text.Trim() });
			if (r.Ok) { Toast("Rol creado"); await BuildGroupRolesPage(groupId); }
			else Toast("Error: " + r.Error, true);
		};
		_pageContainer.AddChild(createBtn);

		AddBackButton();
	}

	private async Task BuildGroupAnnouncementsPage(long groupId)
	{
		ClearPage();
		AddSectionHeader("📢 Anuncios del grupo");

		var resp = await GetGroupAnnouncementsAsync(groupId);
		if (resp.Ok)
		{
			var arr = FindArray(resp.Data, "announcements", "items");
			if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
			{
				foreach (var ann in arr.EnumerateArray())
				{
					AddCard(Str(ann, "title", "(sin título)"),
							Str(ann, "body", Str(ann, "content", "")));
				}
			}
			else AddEmpty("Sin anuncios.");
		}
		else AddError("No se pudieron cargar los anuncios: " + resp.Error);

		AddSectionHeader("Publicar anuncio");
		if (_pageContainer == null) return;
		var titleIn = new LineEdit { PlaceholderText = "Título del anuncio" };
		var bodyIn = new LineEdit { PlaceholderText = "Contenido del anuncio" };
		_pageContainer.AddChild(titleIn);
		_pageContainer.AddChild(bodyIn);
		var postBtn = new Button { Text = "Publicar" };
		postBtn.Pressed += async () =>
		{
			if (string.IsNullOrWhiteSpace(titleIn.Text)) { Toast("Título requerido", true); return; }
			var r = await PostGroupAnnouncementAsync(groupId,
				new { title = titleIn.Text.Trim(), body = bodyIn.Text.Trim() });
			if (r.Ok) { Toast("Anuncio publicado"); await BuildGroupAnnouncementsPage(groupId); }
			else Toast("Error: " + r.Error, true);
		};
		_pageContainer.AddChild(postBtn);

		AddBackButton();
	}
}

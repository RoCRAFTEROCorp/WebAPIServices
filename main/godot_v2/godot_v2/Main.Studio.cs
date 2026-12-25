#nullable enable
using Godot;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Security.Cryptography;
using System.Threading.Tasks;
using AltoriaPlay.Formats;
using File = System.IO.File;

namespace AltoriaPlay;

public partial class Main
{
	// =================================================================
	// STUDIO — barra de sub-navegación
	// =================================================================

	private void AddSubNavButton(HBoxContainer parent, string text, Func<Task> builder)
	{
		var btn = new Button { Text = text };
		btn.Pressed += async () =>
		{
			try { await builder(); }
			catch (Exception ex) { Toast("Error: " + ex.Message, true); }
		};
		parent.AddChild(btn);
	}

	private void AddStudioNavigation()
	{
		if (_pageContainer == null) return;
		var subNav = new HBoxContainer { SizeFlagsHorizontal = SizeFlags.ExpandFill };
		subNav.AddThemeConstantOverride("separation", 6);
		_pageContainer.AddChild(subNav);
		AddSubNavButton(subNav, "🎮 Juegos", BuildStudioGamesPage);
		AddSubNavButton(subNav, "📦 Assets", BuildStudioAssetsPage);
		AddSubNavButton(subNav, "⬆️ Subir", BuildStudioUploadPage);
		AddSubNavButton(subNav, "📝 ATPF", BuildStudioEditorPage);
		AddSubNavButton(subNav, "🧊 3D", BuildStudio3DEditorPage);
		AddSubNavButton(subNav, "▶ Preview", BuildStudio3DClientPage);
		AddSubNavButton(subNav, "⌨ Luau", BuildStudioLuauPage);
		AddSubNavButton(subNav, "🟢 Sesión", BuildStudioPresencePage);
	}

	private async Task BuildStudioPage()
	{
		await BuildStudioGamesPage();
	}

	private async Task BuildStudioEditorPage()
	{
		ClearPage();
		AddStudioNavigation();
		AddSectionHeader("📝 Editor ATPF");

		if (_pageContainer == null) return;

		AddSectionHeader("Crear nuevo .atpf");
		var docName = new LineEdit { PlaceholderText = "Nombre del documento (name)", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var engineVer = new LineEdit { Text = "4.8", PlaceholderText = "engine_version", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var instancesJson = new TextEdit { PlaceholderText = "JSON de instancias (opcional)", CustomMinimumSize = new Vector2(0, 80) };
		_pageContainer.AddChild(new Label { Text = "Nombre:" }); _pageContainer.AddChild(docName);
		_pageContainer.AddChild(new Label { Text = "Engine version:" }); _pageContainer.AddChild(engineVer);
		_pageContainer.AddChild(new Label { Text = "Instancias (JSON array):" }); _pageContainer.AddChild(instancesJson);

		var generateBtn = new Button { Text = "Generar .atpf" };
		generateBtn.Pressed += async () =>
		{
			if (string.IsNullOrWhiteSpace(docName.Text)) { Toast("Nombre requerido", true); return; }
			var document = new Dictionary<string, object?>
			{
				["name"] = docName.Text,
				["engine_version"] = engineVer.Text,
				["instances"] = new List<object>(),
				["assets"] = new List<object>()
			};
			if (!string.IsNullOrWhiteSpace(instancesJson.Text))
			{
				try
				{
					var arr = JsonDocument.Parse(instancesJson.Text).RootElement;
					if (arr.ValueKind == JsonValueKind.Array)
						document["instances"] = JsonSerializer.Deserialize<List<object>>(instancesJson.Text);
				}
				catch { Toast("JSON de instancias inválido", true); return; }
			}

			var bytes = AtpfCodec.Encode(document, limit: AtpfCodec.MaxPlaceBytes);
			var normalized = AtpfCodec.NormalizeForPublishing(bytes, docName.Text);
			if (!normalized.ok) { Toast("No se pudo generar el ATPF: " + normalized.error, true); return; }
			var dest = await PickSaveFileAsync("Guardar .atpf", docName.Text + ".atpf");
			if (string.IsNullOrEmpty(dest)) return;
			File.WriteAllBytes(dest, normalized.bytes);
			Toast($"ATPF guardado: {dest}");
		};
		_pageContainer.AddChild(generateBtn);

		AddSectionHeader("Cargar .atpf local");
		var loadBtn = new Button { Text = "Seleccionar archivo .atpf" };
		loadBtn.Pressed += async () =>
		{
			var path = await PickFileAsync("Selecciona un .atpf");
			if (string.IsNullOrEmpty(path)) return;
			var raw = File.ReadAllBytes(path);
			var (ok, doc, tail, error) = AtpfCodec.Decode(raw);
			if (!ok) { Toast("ATPF inválido: " + error, true); return; }
			ClearPage();
			AddStudioNavigation();
			AddSectionHeader("Contenido del ATPF");
			ShowJsonTree(doc);
			AddInfoRow("Cola binaria", $"{tail.Length} bytes");
			AddBackButton();
		};
		_pageContainer.AddChild(loadBtn);

		AddBackButton();
	}

	private async Task BuildStudioGamesPage()
	{
		ClearPage();
		AddStudioNavigation();
		AddSectionHeader("🎮 Mis juegos (Studio)");

		var result = await GetMyGamesAsync();
		if (!result.Ok) { AddError("No se pudo cargar tus juegos: " + result.Error); return; }

		var arr = FindArray(result.Data, "games", "items");
		if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
		{
			foreach (var game in arr.EnumerateArray())
			{
				var id = Long(game, "id", 0);
				var name = Str(game, "name", "?");
				var desc = Str(game, "description", "");

				AddCard(name, desc,
					("Editar metadatos", async () =>
					{
						var d = new AcceptDialog { Title = "Editar juego" };
						var v = new VBoxContainer();
						var nInput = new LineEdit { Text = name, SizeFlagsHorizontal = SizeFlags.ExpandFill };
						var dInput = new LineEdit { Text = desc, SizeFlagsHorizontal = SizeFlags.ExpandFill };
						v.AddChild(new Label { Text = "Nombre:" }); v.AddChild(nInput);
						v.AddChild(new Label { Text = "Descripción:" }); v.AddChild(dInput);
						d.AddChild(v);
						d.Confirmed += async () =>
						{
							var r = await UpdateGameAsync(id, new { name = nInput.Text, description = dInput.Text });
							if (r.Ok) { Toast("Juego actualizado"); await BuildStudioGamesPage(); }
							else Toast("Error: " + r.Error, true);
							d.QueueFree();
						};
						d.Canceled += () => d.QueueFree();
						AddChild(d);
						d.PopupCentered(new Vector2I(420, 180));
					}),
					("Guardar borrador (.atpf)", async () =>
					{
						var path = await PickFileAsync("Selecciona .atpf para borrador");
						if (string.IsNullOrEmpty(path)) return;
						var r = await SaveGameDraftAsync(id, File.ReadAllBytes(path));
						if (r.Ok) Toast("Borrador guardado");
						else Toast("Error: " + r.Error, true);
					}),
					("Publicar (.atpf)", async () =>
					{
						var path = await PickFileAsync("Selecciona .atpf para publicar");
						if (string.IsNullOrEmpty(path)) return;
						var r = await PublishGameAsync(id, File.ReadAllBytes(path));
						if (r.Ok) Toast("Publicación iniciada");
						else Toast("Error: " + r.Error, true);
					}),
					("Estado", async () =>
					{
						var r = await GetPublishStatusAsync(id);
						if (r.Ok) { ClearPage(); AddSectionHeader($"Estado: {name}"); ShowJsonTree(r.Data); AddBackButton(); }
						else Toast("Error: " + r.Error, true);
					}),
					("Versiones", async () =>
					{
						var r = await GetGameVersionsAsync(id);
						if (!r.Ok) { Toast("Error: " + r.Error, true); return; }
						ClearPage(); AddSectionHeader($"Versiones de {name}");
						var versions = FindArray(r.Data, "versions", "items");
						if (versions.ValueKind == JsonValueKind.Array && versions.GetArrayLength() > 0)
						{
							foreach (var v in versions.EnumerateArray())
							{
								var vid = Long(v, "id", 0);
								AddCard($"Versión {Str(v, "version", v.ToString())}", null,
									("Descargar", async () =>
									{
										var dest = OS.GetUserDataDir() + $"/game_{id}_v{vid}.atpf";
										var dr = await DownloadGameVersionAsync(id, vid, dest);
										if (dr.Ok) Toast($"Descargado: {dest}");
										else Toast("Error: " + dr.Error, true);
									}));
							}
						}
						else AddEmpty("Sin versiones.");
						AddBackButton();
					}),
					("Assets", async () => await BuildStudioGameAssetsPage(id, name)),
					("Eliminar", async () =>
					{
						var r = await DeleteGameAsync(id);
						if (r.Ok) { Toast("Juego eliminado"); await BuildStudioGamesPage(); }
						else Toast("Error: " + r.Error, true);
					})
				);
			}
		}
		else AddEmpty("No tienes juegos. Crea uno en la sección Juegos o desde el Editor ATPF.");

		AddSectionHeader("Crear nuevo juego");
		if (_pageContainer == null) return;
		var nameInput = new LineEdit { PlaceholderText = "Nombre", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var descInput = new LineEdit { PlaceholderText = "Descripción", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddChild(nameInput); _pageContainer.AddChild(descInput);
		var createBtn = new Button { Text = "Crear juego" };
		createBtn.Pressed += async () =>
		{
			if (string.IsNullOrWhiteSpace(nameInput.Text)) { Toast("Nombre requerido", true); return; }
			var r = await CreateGameAsync(nameInput.Text, descInput.Text);
			if (r.Ok) { Toast("Juego creado"); await BuildStudioGamesPage(); }
			else Toast("Error: " + r.Error, true);
		};
		_pageContainer.AddChild(createBtn);

		AddBackButton();
	}

	private async Task BuildStudioAssetsPage()
	{
		ClearPage();
		AddStudioNavigation();
		AddSectionHeader("📦 Assets de desarrollo");
		var result = await GetDevelopmentAssetsAsync();
		if (!result.Ok) AddError("No se pudieron cargar los assets: " + result.Error);
		else
		{
			var arr = FindArray(result.Data, "assets", "items");
			if (arr.ValueKind == JsonValueKind.Array && arr.GetArrayLength() > 0)
			{
				foreach (var asset in arr.EnumerateArray())
				{
					var id = Long(asset, "id", 0);
					var name = Str(asset, "name", "?");
					var kind = Str(asset, "asset_type", Str(asset, "type", "asset"));
					var format = Str(asset, "format", "");
					var desc = Str(asset, "description", "");
					AddCard($"{name} · {kind}/{format}", desc,
						("Descargar", async () =>
						{
							var ext = string.IsNullOrWhiteSpace(format) ? "bin" : format;
							var dest = Path.Combine(OS.GetUserDataDir(), "assets", $"{id}.{ext}");
							Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
							var dr = await DownloadDevelopmentAssetAsync(id, dest);
							if (dr.Ok) Toast("Asset descargado: " + dest); else Toast("Error: " + dr.Error, true);
						}),
						("Versiones", async () =>
						{
							var vr = await GetDevelopmentAssetVersionsAsync(id);
						if (!vr.Ok) { Toast("Error: " + vr.Error, true); return; }
						ClearPage();
						AddStudioNavigation();
						AddSectionHeader($"Versiones de {name}");
						var versions = FindArray(vr.Data, "versions", "items");
						if (versions.ValueKind == JsonValueKind.Array)
						{
							foreach (var v in versions.EnumerateArray())
							{
								var vid = Long(v, "id", 0);
								var vname = Str(v, "version", Str(v, "version_number", vid.ToString()));
								AddCard("Versión " + vname, Str(v, "comment", ""),
									("Descargar", async () =>
									{
										var dest = Path.Combine(OS.GetUserDataDir(), "assets", $"{id}_v{vid}.{format}");
										Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
										var dr = await DownloadDevelopmentAssetVersionAsync(id, vid, dest);
										if (dr.Ok) Toast("Versión descargada: " + dest); else Toast("Error: " + dr.Error, true);
									})
								);
							}
						}
						AddBackButton();
					}),
						("Editar", async () =>
						{
							var dialog = new AcceptDialog { Title = "Editar asset: " + name };
						var form = new VBoxContainer();
						var editName = new LineEdit { Text = name, PlaceholderText = "Nombre" };
						var editDescription = new TextEdit { Text = desc, CustomMinimumSize = new Vector2(0, 90) };
						var editVisibility = new OptionButton();
						editVisibility.AddItem("private");
						editVisibility.AddItem("public");
						editVisibility.Select(Str(asset, "visibility", "private") == "public" ? 1 : 0);
						form.AddChild(new Label { Text = "Nombre" });
						form.AddChild(editName);
						form.AddChild(new Label { Text = "Descripción" });
						form.AddChild(editDescription);
						form.AddChild(new Label { Text = "Visibilidad" });
						form.AddChild(editVisibility);
						dialog.AddChild(form);
						dialog.Confirmed += async () =>
							{
								var updated = await UpdateDevelopmentAssetAsync(id, new
								{
									name = editName.Text.Trim(),
									description = editDescription.Text,
									visibility = editVisibility.GetItemText(editVisibility.Selected)
								});
								if (updated.Ok) { Toast("Asset actualizado"); await BuildStudioAssetsPage(); }
								else Toast("No se pudo actualizar: " + updated.Error, true);
								dialog.QueueFree();
							};
						dialog.Canceled += () => dialog.QueueFree();
							AddChild(dialog);
							dialog.PopupCentered(new Vector2I(480, 300));
						}),
						("Subir nueva versión", async () =>
						{
							var metadata = await GetDevelopmentAssetAsync(id);
							if (!metadata.Ok) { Toast("No se pudo leer el asset: " + metadata.Error, true); return; }
							var assetData = metadata.Data;
							var path = await PickFileAsync("Selecciona el archivo de la nueva versión");
							if (string.IsNullOrWhiteSpace(path) || !File.Exists(path)) return;
							var expectedFormat = Str(assetData, "format", "").TrimStart('.').ToLowerInvariant();
							var selectedFormat = Path.GetExtension(path).TrimStart('.').ToLowerInvariant();
							if (!string.Equals(expectedFormat, selectedFormat, StringComparison.OrdinalIgnoreCase))
							{ Toast($"El formato debe coincidir con el asset existente ({expectedFormat}).", true); return; }
							var uploaded = await UploadDevelopmentAssetInChunksAsync(path,
								Str(assetData, "name", name), Str(assetData, "description", desc),
								Str(assetData, "asset_type", kind), expectedFormat,
								Str(assetData, "visibility", "private"), id);
							if (uploaded.Ok) { Toast("Nueva versión subida y validada"); await BuildStudioAssetsPage(); }
							else Toast("No se pudo subir la nueva versión: " + uploaded.Error, true);
						}),
						("Crear versión", async () =>
						{
							var vr = await CreateDevelopmentAssetVersionAsync(id, new { comment = "Snapshot creado desde Altoria Studio" });
						if (vr.Ok) { Toast("Versión creada"); await BuildStudioAssetsPage(); }
						else Toast("No se pudo crear la versión: " + vr.Error, true);
						}),
						("Eliminar", async () =>
						{
							var dr = await DeleteDevelopmentAssetAsync(id);
							if (dr.Ok) { Toast("Asset eliminado"); await BuildStudioAssetsPage(); }
							else Toast("No se pudo eliminar: " + dr.Error, true);
						})
					);
				}
			}
			else AddEmpty("No hay assets de desarrollo disponibles.");
		}
		AddDevelopmentAssetUploadForm();
	}

	private void AddDevelopmentAssetUploadForm()
	{
		AddSectionHeader("Crear / subir asset");
		if (_pageContainer == null) return;
		var nameInput = new LineEdit { PlaceholderText = "Nombre del asset", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var descInput = new TextEdit { PlaceholderText = "Descripción", CustomMinimumSize = new Vector2(0, 64) };
		var typeInput = new OptionButton { SizeFlagsHorizontal = SizeFlags.ExpandFill };
		foreach (var t in new[] { "model", "mesh", "texture", "audio", "script", "game", "xml", "plugin", "animation", "other" }) typeInput.AddItem(t);
		var visibilityInput = new OptionButton { SizeFlagsHorizontal = SizeFlags.ExpandFill };
		visibilityInput.AddItem("private"); visibilityInput.AddItem("public");
		_pageContainer.AddChild(new Label { Text = "Nombre" }); _pageContainer.AddChild(nameInput);
		_pageContainer.AddChild(new Label { Text = "Descripción" }); _pageContainer.AddChild(descInput);
		_pageContainer.AddChild(new Label { Text = "Tipo de asset" }); _pageContainer.AddChild(typeInput);
		_pageContainer.AddChild(new Label { Text = "Visibilidad" }); _pageContainer.AddChild(visibilityInput);
		var fileRow = new HBoxContainer(); _pageContainer.AddChild(fileRow);
		var fileLabel = new Label { Text = "No se ha seleccionado un archivo", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		fileRow.AddChild(fileLabel);
		string selectedFile = "";
		var pick = new Button { Text = "Seleccionar archivo" };
		pick.Pressed += async () =>
		{
			var selected = await PickFileAsync("Selecciona el archivo del asset");
			if (!string.IsNullOrWhiteSpace(selected)) { selectedFile = selected; fileLabel.Text = selected; }
		};
		fileRow.AddChild(pick);
		var progress = new Label { Text = "Las subidas usan bloques de 1 MiB y SHA-256." };
		_pageContainer.AddChild(progress);
		var upload = new Button { Text = "Subir asset por bloques" };
		upload.Pressed += async () =>
		{
			try
			{
				if (string.IsNullOrWhiteSpace(nameInput.Text)) { Toast("El nombre es obligatorio", true); return; }
				if (string.IsNullOrWhiteSpace(selectedFile) || !File.Exists(selectedFile)) { Toast("Selecciona un archivo válido", true); return; }
				var format = Path.GetExtension(selectedFile).TrimStart('.').ToLowerInvariant();
				if (string.IsNullOrWhiteSpace(format)) format = "bin";
				upload.Disabled = true;
				pick.Disabled = true;
				progress.Text = "Preparando la sesión de subida…";
				var result = await UploadDevelopmentAssetInChunksAsync(selectedFile, nameInput.Text.Trim(), descInput.Text,
					typeInput.GetItemText(typeInput.Selected), format,
					visibilityInput.GetItemText(visibilityInput.Selected), 0,
					message => progress.Text = message);
				if (result.Ok)
				{
					Toast("Asset subido y verificado por el servidor");
					await BuildStudioAssetsPage();
				}
				else
				{
					Toast("Error al subir el asset: " + result.Error, true);
					upload.Disabled = false;
					pick.Disabled = false;
					progress.Text = "La subida ha fallado. Puedes volver a intentarlo.";
				}
			}
			catch (Exception ex)
			{
				upload.Disabled = false;
				pick.Disabled = false;
				Toast("Error leyendo/subiendo el asset: " + ex.Message, true);
			}
		};
		_pageContainer.AddChild(upload);
	}

	private static bool GltfHasExternalDependencies(byte[] raw)
	{
		try
		{
			using var document = JsonDocument.Parse(raw);
			foreach (var section in new[] { "buffers", "images" })
			{
				if (!document.RootElement.TryGetProperty(section, out var items) || items.ValueKind != JsonValueKind.Array) continue;
				foreach (var item in items.EnumerateArray())
				{
					if (!item.TryGetProperty("uri", out var uriElement) || uriElement.ValueKind != JsonValueKind.String) continue;
					var uri = uriElement.GetString() ?? string.Empty;
					if (!uri.StartsWith("data:", StringComparison.OrdinalIgnoreCase)) return true;
				}
			}
		}
		catch { return true; }
		return false;
	}

	private async Task<ApiResult> UploadDevelopmentAssetInChunksAsync(
		string filePath, string name, string description, string assetType, string format,
		string visibility, long existingAssetId = 0, Action<string>? reportProgress = null)
	{
		const int chunkSize = 1024 * 1024;
		string uploadId = "";
		try
		{
			var bytes = await File.ReadAllBytesAsync(filePath);
			if (bytes.Length == 0) return new ApiResult { Ok = false, Error = "El archivo está vacío." };
			if (bytes.Length > 50 * 1024 * 1024)
				return new ApiResult { Ok = false, Error = "El backend limita el tamaño máximo documentado a 50 MiB para assets." };

			// Validate 3D uploads through the same importer used by Player, avatar previews and the 3D editor.
			// A standalone .gltf may reference sibling .bin / image files, while the platform stores one blob
			// per uploaded asset. Pack it to a self-contained GLB before upload so Player can resolve it later.
			if (format == "gltf" && existingAssetId == 0)
			{
				var validationScene = AltoriaAssetImportService.ImportFile(filePath);
				var cache = new AltoriaAssetResolver();
				var packedPath = cache.CreateCachePath("studio-upload.glb");
				try
				{
					AltoriaGLBImporter.ExportFile(validationScene, packedPath);
					bytes = await File.ReadAllBytesAsync(packedPath);
					format = "glb";
					if (bytes.Length == 0 || bytes.Length > 50 * 1024 * 1024)
						return new ApiResult { Ok = false, Error = "El glTF empaquetado como GLB supera el límite de 50 MiB o está vacío." };
				}
				finally
				{
					validationScene.Free();
					try { File.Delete(packedPath); } catch { }
				}
			}
			else if (format is "glb" or "gltf" or "atpf" or "atpm" or "atml" or "atxm")
			{
				if (format == "gltf" && existingAssetId > 0 && GltfHasExternalDependencies(bytes))
					return new ApiResult { Ok = false, Error = "Este asset ya tiene formato glTF y sus versiones no pueden cambiar de formato. Para publicar un glTF con buffers o imágenes externos, crea un asset nuevo: Studio lo empaquetará como GLB." };
				var validationScene = AltoriaAssetImportService.ImportFile(filePath);
				validationScene.Free();
			}

			if (string.Equals(format, "atpf", StringComparison.OrdinalIgnoreCase))
				assetType = "game"; // The backend routes this type through ValidateATPF.

			if (string.Equals(format, "atpf", StringComparison.OrdinalIgnoreCase) ||
				string.Equals(assetType, "game", StringComparison.OrdinalIgnoreCase) ||
				string.Equals(assetType, "atpf", StringComparison.OrdinalIgnoreCase))
			{
				var normalized = AtpfCodec.NormalizeForPublishing(bytes, Path.GetFileNameWithoutExtension(filePath));
				if (!normalized.ok) return new ApiResult { Ok = false, Error = normalized.error };
				bytes = normalized.bytes;
				if (bytes.Length > 50 * 1024 * 1024)
					return new ApiResult { Ok = false, Error = "El ATPF normalizado supera el límite de 50 MiB para assets." };
			}

			var digest = Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
			reportProgress?.Invoke("Creando sesión de subida…");
			var session = await CreateAssetUploadSessionAsync(new
			{
				asset_id = existingAssetId,
				name,
				description,
				asset_type = assetType,
				format,
				visibility,
				total_bytes = (long)bytes.Length,
				chunk_size = chunkSize,
				sha256 = digest
			});
			if (!session.Ok) return session;
			uploadId = Str(session.Data, "upload_id", "");
			var negotiatedChunkSize = Int(session.Data, "chunk_size", chunkSize);
			if (string.IsNullOrWhiteSpace(uploadId) || negotiatedChunkSize < 64 * 1024 || negotiatedChunkSize > 4 * 1024 * 1024)
				return new ApiResult { Ok = false, Error = "El backend devolvió una sesión o tamaño de bloque no válido." };

			var chunkCount = (bytes.Length + negotiatedChunkSize - 1) / negotiatedChunkSize;
			for (var index = 0; index < chunkCount; index++)
			{
				var offset = index * negotiatedChunkSize;
				var length = Math.Min(negotiatedChunkSize, bytes.Length - offset);
				var chunk = new byte[length];
				Buffer.BlockCopy(bytes, offset, chunk, 0, length);
				reportProgress?.Invoke($"Subiendo bloque {index + 1}/{chunkCount}…");
				var sent = await UploadAssetChunkAsync(uploadId, index, chunk);
				if (!sent.Ok)
				{
					await CancelAssetUploadAsync(uploadId);
					return sent;
				}
			}

			reportProgress?.Invoke("Comprobando bloques recibidos…");
			var status = await GetAssetUploadStatusAsync(uploadId);
			if (!status.Ok)
			{
				await CancelAssetUploadAsync(uploadId);
				return status;
			}
			var received = Int(status.Data, "received_count", -1);
			if (received != chunkCount)
			{
				await CancelAssetUploadAsync(uploadId);
				return new ApiResult { Ok = false, Error = $"El servidor recibió {received} de {chunkCount} bloques." };
			}

			reportProgress?.Invoke("Validando SHA-256 y creando el asset/versión…");
			var completed = await CompleteAssetUploadAsync(uploadId);
			if (!completed.Ok) await CancelAssetUploadAsync(uploadId);
			else reportProgress?.Invoke("Subida completada.");
			return completed;
		}
		catch (Exception ex)
		{
			if (!string.IsNullOrWhiteSpace(uploadId)) await CancelAssetUploadAsync(uploadId);
			return new ApiResult { Ok = false, Error = ex.Message };
		}
	}

private async Task BuildStudioGameAssetsPage(long gameId, string gameName)
	{
		ClearPage();
		AddStudioNavigation();
		AddSectionHeader($"📦 Dependencias de {gameName}");
		var current = await GetGameAssetsAsync(gameId);
		if (current.Ok)
		{
			var entries = FindArray(current.Data, "assets", "items");
			if (entries.ValueKind == JsonValueKind.Array && entries.GetArrayLength() > 0)
			{
				foreach (var entry in entries.EnumerateArray())
				{
					var asset = entry.TryGetProperty("asset", out var nested) ? nested : entry;
					var aid = Long(asset, "id", Long(entry, "asset_id", 0));
					var aname = Str(asset, "name", "Asset " + aid);
					var akind = Str(asset, "asset_type", Str(asset, "format", "asset"));
					var required = entry.TryGetProperty("required", out var req) && req.ValueKind == JsonValueKind.True;
					AddCard($"{aname} ({akind})", $"ID: {aid} · Obligatorio: {(required ? "Sí" : "No")}",
						("Descargar", async () =>
						{
							var dest = Path.Combine(OS.GetUserDataDir(), "games", gameId.ToString(), $"{aid}.{Str(asset, "format", "bin")}");
							Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
							var dr = await DownloadGameAssetAsync(gameId, aid, dest);
							if (dr.Ok) Toast("Dependencia descargada: " + dest); else Toast("Error: " + dr.Error, true);
						})
					);
				}
			}
			else AddEmpty("Este juego no tiene dependencias asociadas.");
		}
		else AddError("No se pudieron cargar las dependencias: " + current.Error);

		AddSectionHeader("Asociar dependencias de assets");
		if (_pageContainer == null) return;
		var idsInput = new LineEdit { PlaceholderText = "IDs de assets separados por coma (ej. 5,7,12)", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddChild(idsInput);
		var requiredCheck = new CheckBox { Text = "Marcar todas las dependencias como obligatorias", ButtonPressed = true };
		_pageContainer.AddChild(requiredCheck);
		var setBtn = new Button { Text = "Guardar dependencias" };
		setBtn.Pressed += async () =>
		{
			var list = new List<object>();
			foreach (var text in idsInput.Text.Split(',', StringSplitOptions.RemoveEmptyEntries))
				if (long.TryParse(text.Trim(), out var id) && id > 0)
					list.Add(new { asset_id = id, required = requiredCheck.ButtonPressed });
			var response = await SetGameAssetsAsync(gameId, list.ToArray());
			if (response.Ok) { Toast("Dependencias guardadas"); await BuildStudioGameAssetsPage(gameId, gameName); }
			else Toast("Error guardando dependencias: " + response.Error, true);
		};
		_pageContainer.AddChild(setBtn);
		AddBackButton();
	}

private async Task BuildStudioUploadPage()
	{
		ClearPage();
		AddStudioNavigation();
		AddSectionHeader("⬆️ Subida de assets");
		AddInfoRow("Formato", "POST /assets/uploads · sesión SHA-256, PUT por bloques y POST /complete");
		AddInfoRow("Bloques", "1 MiB por bloque (backend admite de 64 KiB a 4 MiB)");
		AddInfoRow("Límite", "50 MiB por asset (máximo documentado; el servidor puede configurarlo menor)");
		AddDevelopmentAssetUploadForm();
		await Task.CompletedTask;
	}

	private async Task BuildStudioLuauPage()
	{
		ClearPage();
		AddStudioNavigation();
		AddSectionHeader("⌨ Luau Script Workbench");
		if (_pageContainer == null) return;

		var executable = LuauRuntime.ResolveExecutable();
		AddInfoRow("Runtime", executable ?? "No detectado");
		AddInfoRow("Modo", "Adaptador externo de Luau CLI; no es un runtime embebido en Godot.");
		AddInfoRow("Seguridad", "Ejecuta solo scripts locales de confianza. Este puente no implementa aislamiento del sistema operativo.");

		var scriptName = new LineEdit { Text = "Script.server.luau", PlaceholderText = "Nombre del script" };
		_pageContainer.AddChild(scriptName);
		var source = new TextEdit
		{
			CustomMinimumSize = new Vector2(0, 300),
			SizeFlagsVertical = SizeFlags.ExpandFill,
			Text = "-- AltoriaPlay Luau\nprint(\"Hola desde Luau\")\n",
		};
		_pageContainer.AddChild(source);

		var output = new RichTextLabel { CustomMinimumSize = new Vector2(0, 140), FitContent = false };
		_pageContainer.AddChild(output);
		var buttons = new HBoxContainer();
		_pageContainer.AddChild(buttons);
		var run = new Button { Text = "▶ Ejecutar con Luau" };
		run.Disabled = executable == null;
		run.Pressed += async () =>
		{
			output.Clear();
			output.AppendText("Ejecutando…\n");
			var result = await LuauRuntime.RunAsync(source.Text);
			output.Clear();
			output.AppendText(result.Ok ? "Ejecución correcta\n" : "Error de ejecución\n");
			output.AppendText(result.Output);
			if (string.IsNullOrWhiteSpace(result.Output)) output.AppendText("(sin salida)");
		};
		buttons.AddChild(run);

		var save = new Button { Text = "Guardar .luau" };
		save.Pressed += async () =>
		{
			var path = await PickSaveFileAsync("Guardar script Luau", scriptName.Text);
			if (string.IsNullOrWhiteSpace(path)) return;
			await File.WriteAllTextAsync(path, source.Text);
			Toast("Script guardado: " + path);
		};
		buttons.AddChild(save);
		await Task.CompletedTask;
	}

	private async Task BuildStudioPresencePage()
	{
		ClearPage();
		AddStudioNavigation();
		AddSectionHeader("🟢  Sesión de Studio");

		AddInfoRow("Estado", _presenceSessions.ContainsKey("studio") ? "Sesión activa" : "Sin sesión");

		if (_pageContainer == null) return;

		var startBtn = new Button { Text = "Iniciar sesión de Studio" };
		startBtn.Pressed += async () =>
		{
			var r = await StartPresenceAsync("studio");
			if (r.Ok) { Toast("Sesión de Studio iniciada"); await BuildStudioPresencePage(); }
			else Toast("Error: " + r.Error, true);
		};
		_pageContainer.AddChild(startBtn);

		var endBtn = new Button { Text = "Terminar sesión de Studio" };
		endBtn.Pressed += async () =>
		{
			await EndPresenceAsync("studio");
			Toast("Sesión de Studio terminada");
			await BuildStudioPresencePage();
		};
		_pageContainer.AddChild(endBtn);

		AddBackButton();
	}

	// =================================================================
	// File pickers
	// =================================================================

	private Task<string> PickFileAsync(string title)
	{
		var tcs = new TaskCompletionSource<string>();

		var dialog = new FileDialog
		{
			Title = title,
			FileMode = FileDialog.FileModeEnum.OpenFile,
			Access = FileDialog.AccessEnum.Filesystem,
			Filters = new[]
			{
				"*.atpf ; Altoria Place Files",
				"*.atpm, *.atml, *.atxm ; Altoria Models",
				"*.glb, *.gltf ; glTF 2.0 models",
				"*.png, *.jpg, *.jpeg, *.gif, *.webp ; Imágenes",
				"*.* ; Todos los archivos"
			}
		};

		dialog.FileSelected += path =>
		{
			tcs.TrySetResult(path);
			dialog.QueueFree();
		};
		dialog.Canceled += () =>
		{
			tcs.TrySetResult("");
			dialog.QueueFree();
		};

		AddChild(dialog);
		dialog.PopupCentered(new Vector2I(700, 500));

		return tcs.Task;
	}

	private Task<string> PickAssetFileAsync(string title)
	{
		var tcs = new TaskCompletionSource<string>();
		var dialog = new FileDialog
		{
			Title = title,
			FileMode = FileDialog.FileModeEnum.OpenFile,
			Access = FileDialog.AccessEnum.Filesystem,
			Filters = new[]
			{
				"*.glb, *.gltf ; glTF 2.0",
				"*.atpm, *.atml, *.atxm ; Altoria model formats",
				"*.atpf ; Altoria place files",
				"*.* ; Todos los archivos"
			}
		};
		dialog.FileSelected += path => { tcs.TrySetResult(path); dialog.QueueFree(); };
		dialog.Canceled += () => { tcs.TrySetResult(""); dialog.QueueFree(); };
		AddChild(dialog);
		dialog.PopupCentered(new Vector2I(760, 540));
		return tcs.Task;
	}

	private Task<string> PickSaveFileAsync(string title, string defaultName)
	{
		var tcs = new TaskCompletionSource<string>();

		var dialog = new FileDialog
		{
			Title = title,
			FileMode = FileDialog.FileModeEnum.SaveFile,
			Access = FileDialog.AccessEnum.Filesystem,
			CurrentFile = defaultName,
			Filters = new[]
			{
				"*.atpf ; Altoria Place Files",
				"*.atpm, *.atml, *.atxm ; Altoria Model Files",
				"*.glb, *.gltf ; glTF 2.0",
				"*.* ; Todos los archivos"
			}
		};

		dialog.FileSelected += path =>
		{
			tcs.TrySetResult(path);
			dialog.QueueFree();
		};
		dialog.Canceled += () =>
		{
			tcs.TrySetResult("");
			dialog.QueueFree();
		};

		AddChild(dialog);
		dialog.PopupCentered(new Vector2I(700, 500));

		return tcs.Task;
	}
}

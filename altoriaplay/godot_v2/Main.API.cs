#nullable enable
using Godot;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using HttpClient = System.Net.Http.HttpClient;
using Timer = Godot.Timer;
using File = System.IO.File;

namespace AltoriaPlay;

public partial class Main
{
	// =================================================================
	// Configuración
	// =================================================================

	public bool IsAuthenticated() => !string.IsNullOrEmpty(Token);

	private void LoadSettings()
	{
		var cfg = new ConfigFile();
		if (cfg.Load("user://altoriaplay.cfg") != Error.Ok) return;
		ApiBase = cfg.GetValue("platform", "api_base", ApiBase).AsString().TrimEnd('/');
		Token = cfg.GetValue("auth", "token", "").AsString();
	}

	public void SaveSettings()
	{
		var cfg = new ConfigFile();
		cfg.SetValue("platform", "api_base", ApiBase);
		cfg.SetValue("auth", "token", Token);
		cfg.Save("user://altoriaplay.cfg");
	}

	// =================================================================
	// Núcleo HTTP
	// =================================================================

	private static ApiResult Fail(string error) => new() { Ok = false, StatusCode = 0, Error = error };

	private string BuildUrl(string path, Dictionary<string, string>? query)
	{
		var url = ApiBase.TrimEnd('/') + path;
		if (query == null || query.Count == 0) return url;
		var parts = new List<string>();
		foreach (var kv in query)
		{
			if (string.IsNullOrEmpty(kv.Value)) continue;
			parts.Add($"{Uri.EscapeDataString(kv.Key)}={Uri.EscapeDataString(kv.Value)}");
		}
		return parts.Count == 0 ? url : url + "?" + string.Join("&", parts);
	}

	private async Task<ApiResult> RequestAsync(HttpMethod method, string path, object? body = null, bool authenticated = true, Dictionary<string, string>? query = null)
	{
		var url = BuildUrl(path, query);
		using var request = new HttpRequestMessage(method, url);
		if (authenticated && !string.IsNullOrEmpty(Token))
			request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", Token);
		if (body != null)
		{
			request.Content = new StringContent(JsonSerializer.Serialize(body), Encoding.UTF8, "application/json");
		}
		try
		{
			using var response = await _http.SendAsync(request);
			var text = await response.Content.ReadAsStringAsync();
			JsonElement root = default;
			if (!string.IsNullOrWhiteSpace(text))
			{
				try { root = JsonDocument.Parse(text).RootElement.Clone(); } catch { }
			}
			var ok = response.IsSuccessStatusCode;
			var error = "";
			if (!ok)
			{
				if (root.ValueKind == JsonValueKind.Object)
				{
					if (root.TryGetProperty("error", out var e)) error = e.ToString();
					else if (root.TryGetProperty("message", out var m)) error = m.ToString();
				}
				if (string.IsNullOrEmpty(error)) error = $"HTTP {(int)response.StatusCode}";
			}
			return new ApiResult { Ok = ok, StatusCode = (int)response.StatusCode, Root = root, Error = error };
		}
		catch (Exception ex) { return Fail(ex.Message); }
	}

	private Task<ApiResult> GetAsync(string path, Dictionary<string, string>? query = null, bool auth = true) => RequestAsync(HttpMethod.Get, path, null, auth, query);
	private Task<ApiResult> PostJsonAsync(string path, object payload, bool auth = true) => RequestAsync(HttpMethod.Post, path, payload, auth);
	private Task<ApiResult> PatchJsonAsync(string path, object payload, bool auth = true) => RequestAsync(PatchMethod, path, payload, auth);
	private Task<ApiResult> PutJsonAsync(string path, object payload, bool auth = true) => RequestAsync(HttpMethod.Put, path, payload, auth);
	private Task<ApiResult> DeleteAsync(string path, bool auth = true) => RequestAsync(HttpMethod.Delete, path, null, auth);

	private async Task<ApiResult> SendBinaryAsync(HttpMethod method, string path, byte[] bytes, string contentType = "application/octet-stream", bool authenticated = true)
	{
		var url = BuildUrl(path, null);
		using var request = new HttpRequestMessage(method, url);
		if (authenticated && !string.IsNullOrEmpty(Token))
			request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", Token);
		request.Content = new ByteArrayContent(bytes);
		request.Content.Headers.ContentType = new MediaTypeHeaderValue(contentType);
		try
		{
			using var response = await _http.SendAsync(request);
			var text = await response.Content.ReadAsStringAsync();
			JsonElement root = default;
			if (!string.IsNullOrWhiteSpace(text))
			{
				try { root = JsonDocument.Parse(text).RootElement.Clone(); } catch { }
			}
			var ok = response.IsSuccessStatusCode;
			var error = "";
			if (!ok)
			{
				if (root.ValueKind == JsonValueKind.Object)
				{
					if (root.TryGetProperty("error", out var e)) error = e.ToString();
					else if (root.TryGetProperty("message", out var m)) error = m.ToString();
				}
				if (string.IsNullOrEmpty(error)) error = $"HTTP {(int)response.StatusCode}";
			}
			return new ApiResult { Ok = ok, StatusCode = (int)response.StatusCode, Root = root, Error = error };
		}
		catch (Exception ex) { return Fail(ex.Message); }
	}

	private async Task<ApiResult> DownloadAsync(string path, string destination, bool authenticated = true)
	{
		var url = BuildUrl(path, null);
		var absolute = destination.StartsWith("user://") || destination.StartsWith("res://")
			? ProjectSettings.GlobalizePath(destination)
			: destination;
		using var request = new HttpRequestMessage(HttpMethod.Get, url);
		if (authenticated && !string.IsNullOrEmpty(Token))
			request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", Token);
		try
		{
			using var response = await _http.SendAsync(request);
			if (!response.IsSuccessStatusCode)
			{
				var text = await response.Content.ReadAsStringAsync();
				return new ApiResult
				{
					Ok = false,
					StatusCode = (int)response.StatusCode,
					Error = string.IsNullOrWhiteSpace(text) ? $"HTTP {(int)response.StatusCode}" : text
				};
			}
			var bytes = await response.Content.ReadAsByteArrayAsync();
			File.WriteAllBytes(absolute, bytes);
			return new ApiResult { Ok = true, StatusCode = (int)response.StatusCode };
		}
		catch (Exception ex) { return Fail(ex.Message); }
	}

	// =================================================================
	// Multipart / texturas (grupos)
	// =================================================================

	private async Task<ApiResult> PatchMultipartAsync(
		string path,
		Dictionary<string, string> fields,
		Dictionary<string, byte[]> files)
	{
		var url = BuildUrl(path, null);
		using var request = new HttpRequestMessage(HttpMethod.Patch, url);

		if (!string.IsNullOrEmpty(Token))
			request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", Token);

		var form = new MultipartFormDataContent();

		foreach (var kv in fields)
			if (!string.IsNullOrEmpty(kv.Value))
				form.Add(new StringContent(kv.Value), kv.Key);

		foreach (var file in files)
		{
			if (file.Value == null || file.Value.Length == 0) continue;
			var content = new ByteArrayContent(file.Value);
			content.Headers.ContentType = new MediaTypeHeaderValue("application/octet-stream");
			form.Add(content, file.Key, file.Key + ".png");
		}

		request.Content = form;

		try
		{
			using var response = await _http.SendAsync(request);
			var text = await response.Content.ReadAsStringAsync();
			JsonElement root = default;
			if (!string.IsNullOrWhiteSpace(text))
			{
				try { root = JsonDocument.Parse(text).RootElement.Clone(); } catch { }
			}

			var ok = response.IsSuccessStatusCode;
			var error = "";
			if (!ok)
			{
				if (root.ValueKind == JsonValueKind.Object)
				{
					if (root.TryGetProperty("error", out var e)) error = e.ToString();
					else if (root.TryGetProperty("message", out var m)) error = m.ToString();
				}
				if (string.IsNullOrEmpty(error)) error = $"HTTP {(int)response.StatusCode}";
			}
			return new ApiResult { Ok = ok, StatusCode = (int)response.StatusCode, Root = root, Error = error };
		}
		catch (Exception ex) { return Fail(ex.Message); }
	}

	private string? ResolveAssetUrl(string? value)
	{
		if (string.IsNullOrWhiteSpace(value)) return null;
		var candidate = value.Trim();
		if (Uri.TryCreate(candidate, UriKind.Absolute, out var absolute))
			return absolute.Scheme is "http" or "https" ? absolute.ToString() : null;

		if (!Uri.TryCreate(ApiBase.TrimEnd('/') + "/", UriKind.Absolute, out var baseUri) ||
			(baseUri.Scheme != Uri.UriSchemeHttp && baseUri.Scheme != Uri.UriSchemeHttps))
			return null;
		if (!Uri.TryCreate(baseUri, candidate, out var resolved)) return null;
		return resolved.Scheme is "http" or "https" ? resolved.ToString() : null;
	}

	private async Task<Texture2D?> DownloadTextureAsync(string url, bool authenticated = true)
	{
		try
		{
			if (!Uri.TryCreate(url, UriKind.Absolute, out var uri) ||
				(uri.Scheme != Uri.UriSchemeHttp && uri.Scheme != Uri.UriSchemeHttps))
				return null;

			using var request = new HttpRequestMessage(HttpMethod.Get, uri);
			if (authenticated && !string.IsNullOrEmpty(Token))
				request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", Token);

			using var response = await _http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead);
			if (!response.IsSuccessStatusCode) return null;

			var bytes = await response.Content.ReadAsByteArrayAsync();
			if (bytes.Length == 0) return null;

			// Prefer the server's content type, then the URL extension. This also
			// handles signed CDN URLs whose query string contains dots or suffixes.
			var contentType = response.Content.Headers.ContentType?.MediaType?.ToLowerInvariant() ?? "";
			var extension = Path.GetExtension(uri.AbsolutePath).ToLowerInvariant();
			// A recognized HTTP Content-Type is authoritative. Only fall back to the
			// URL suffix for storage/CDN responses that use a generic MIME type.
			var format = contentType switch
			{
				"image/jpeg" or "image/jpg" => "jpeg",
				"image/webp" => "webp",
				"image/png" => "png",
				_ => extension switch
				{
					".jpg" or ".jpeg" => "jpeg",
					".webp" => "webp",
					_ => "png"
				}
			};
			var image = new Image();
			var decodeError = format switch
			{
				"jpeg" => image.LoadJpgFromBuffer(bytes),
				"webp" => image.LoadWebpFromBuffer(bytes),
				_ => image.LoadPngFromBuffer(bytes)
			};

			if (decodeError != Error.Ok) return null;
			return ImageTexture.CreateFromImage(image);
		}
		catch (ObjectDisposedException)
		{
			// The application or HTTP client may be shutting down while a download
			// is in flight. A stale image is simply ignored, never surfaced to UI.
			return null;
		}
		catch (OperationCanceledException) { return null; }
		catch (Exception ex)
		{
			GD.PushWarning($"[AltoriaPlay] Image download failed: {ex.Message}");
			return null;
		}
	}

	private async Task<TextureRect> CreateImageBoxAsync(string? url, int size = 80)
	{
		var rect = new TextureRect
		{
			CustomMinimumSize = new Vector2(size, size),
			ExpandMode = TextureRect.ExpandModeEnum.IgnoreSize,
			StretchMode = TextureRect.StretchModeEnum.KeepAspectCentered
		};

		var fullUrl = ResolveAssetUrl(url);
		if (fullUrl != null)
			rect.Texture = await DownloadTextureAsync(fullUrl, false);
		return rect;
	}

	private async Task AddImageBoxAsync(Control parent, string? url, int size, long pageGeneration, bool expandHorizontal = false)
	{
		var imageBox = await CreateImageBoxAsync(url, size);
		if (!IsPageGenerationCurrent(pageGeneration) ||
			!GodotObject.IsInstanceValid(parent) || parent.IsQueuedForDeletion())
		{
			if (GodotObject.IsInstanceValid(imageBox)) imageBox.QueueFree();
			return;
		}
		if (expandHorizontal) imageBox.SizeFlagsHorizontal = SizeFlags.ExpandFill;
		parent.AddChild(imageBox);
	}

	// =================================================================
	// Sesión
	// =================================================================

	private async Task TryRestoreSessionAsync()
	{
		try
		{
			var r = await RestoreLoginAsync();
			if (r.Ok)
			{
				Toast("Sesión restaurada");
				ShowMainScreen();
			}
			else
			{
				Toast("Sesión expirada. Inicia sesión.");
				ShowLoginScreen();
			}
		}
		catch (Exception ex)
		{
			Toast("Error al restaurar: " + ex.Message, true);
			ShowLoginScreen();
		}
	}

	// =================================================================
	// Autenticación
	// =================================================================

	public async Task<ApiResult> RegisterAsync(string username, string password, string email = "", string displayName = "")
	{
		var result = await PostJsonAsync($"{ApiRoot}/auth/register", new { username, password, email, display_name = displayName }, auth: false);
		if (!result.Ok) return result;

		var data = result.Data;
		var token = Str(data, "token");
		if (string.IsNullOrWhiteSpace(token))
			return Fail("La cuenta se creó, pero el servidor no devolvió el token de sesión.");

		_heartbeatTimer?.Stop();
		_presenceSessions.Clear();
		Token = token;
		var me = await GetMeAsync();
		if (me.Ok) CacheAuthenticatedUser(me.Data);
		AdoptPresenceSession("online", data);
		if (!_presenceSessions.ContainsKey("online"))
		{
			var online = await StartPresenceAsync("online");
			if (!online.Ok)
				NotificationReceived?.Invoke("La cuenta se creó, pero no se pudo iniciar el heartbeat Online: " + online.Error);
		}
		SaveSettings();
		PresenceChanged?.Invoke(PresenceStatus);
		AuthChanged?.Invoke(true);
		return result;
	}

	public async Task<ApiResult> LoginAsync(string username, string password)
	{
		var result = await PostJsonAsync($"{ApiRoot}/auth/login", new { username, password }, auth: false);
		if (!result.Ok) return result;

		var data = result.Data;
		var token = Str(data, "token");
		if (string.IsNullOrEmpty(token)) token = Str(data, "access_token");
		if (string.IsNullOrWhiteSpace(token)) return Fail("El servidor no devolvió un token de sesión.");

		_heartbeatTimer?.Stop();
		_presenceSessions.Clear();
		Token = token;

		// /auth/login already creates the Online lease. Cache the full account
		// and adopt that lease instead of trying to write an arbitrary status.
		var me = await GetMeAsync();
		if (me.Ok)
			CacheAuthenticatedUser(me.Data);
		else if (data.ValueKind == JsonValueKind.Object && data.TryGetProperty("user", out var loginUser))
			User = loginUser.Clone();

		AdoptPresenceSession("online", data);
		if (!_presenceSessions.ContainsKey("online"))
		{
			var online = await StartPresenceAsync("online");
			if (!online.Ok)
				NotificationReceived?.Invoke("Login succeeded, but Online presence could not be renewed: " + online.Error);
		}
		SaveSettings();
		PresenceChanged?.Invoke(PresenceStatus);
		AuthChanged?.Invoke(true);
		return result;
	}

	public async Task<ApiResult> RestoreLoginAsync()
	{
		if (string.IsNullOrEmpty(Token)) return Fail("No saved token");

		var result = await GetMeAsync();
		if (!result.Ok)
		{
			Token = "";
			_presenceSessions.Clear();
			_heartbeatTimer?.Stop();
			PresenceStatus = 0;
			SaveSettings();
			PresenceChanged?.Invoke(PresenceStatus);
			AuthChanged?.Invoke(false);
			return result;
		}
		var data = result.Data;
		CacheAuthenticatedUser(data);
		// On process restart the old lease may have expired. Start a fresh Online
		// lease; the server clears this token's abandoned Studio/Game leases.
		_presenceSessions.Clear();
		var online = await StartPresenceAsync("online");
		if (!online.Ok)
			NotificationReceived?.Invoke("Session restored, but Online presence could not be renewed: " + online.Error);
		PresenceChanged?.Invoke(PresenceStatus);
		AuthChanged?.Invoke(true);
		return result;
	}

	public async Task<ApiResult> LogoutAsync()
	{
		if (!IsAuthenticated())
			return Fail("Not authenticated");

		// Stop heartbeats while the server atomically revokes this token,
		// removes every activity session owned by it, and recalculates the
		// account-wide presence. Do not send one DELETE per activity session:
		// /auth/logout is the authoritative cleanup operation.
		_heartbeatTimer.Stop();

		var logout = await PostJsonAsync($"{ApiRoot}/auth/logout", new { });
		if (!logout.Ok)
		{
			// Keep the token and local session IDs so the user can retry.
			// Resume heartbeats if the request failed and activity is still live.
			if (_presenceSessions.Count > 0)
				_heartbeatTimer.Start();

			NotificationReceived?.Invoke(
				$"Logout failed (HTTP {logout.StatusCode}): {logout.Error}");
			return logout;
		}

		// RequestAsync unwraps the standard { ok, data } envelope through
		// ApiResult.Data. Validate the actual endpoint payload before clearing
		// local credentials or announcing a successful logout.
		var data = logout.Data;
		if (data.ValueKind != JsonValueKind.Object ||
			!data.TryGetProperty("logged_out", out var loggedOut) ||
			loggedOut.ValueKind != JsonValueKind.True)
		{
			if (_presenceSessions.Count > 0)
				_heartbeatTimer.Start();

			var invalid = Fail("Invalid /auth/logout response: expected data.logged_out=true.");
			NotificationReceived?.Invoke(invalid.Error);
			return invalid;
		}

		if (!data.TryGetProperty("presence", out var presenceElement) ||
			presenceElement.ValueKind != JsonValueKind.Number ||
			!presenceElement.TryGetInt32(out var serverPresence) ||
			serverPresence < 0 || serverPresence > 3)
		{
			// The backend contract returns presence for an authenticated token.
			// Treat a missing/invalid value as a protocol error, not as Offline.
			var invalid = Fail("Invalid /auth/logout response: expected presence between 0 and 3.");
			NotificationReceived?.Invoke(invalid.Error);
			return invalid;
		}

		// The server has confirmed logout. Clear this token's local activity
		// bookkeeping and apply the account-wide presence returned by the API.
		_presenceSessions.Clear();
		_heartbeatTimer.Stop();

		Token = "";
		User = default;
		SaveSettings();
		PresenceStatus = serverPresence;
		PresenceChanged?.Invoke(PresenceStatus);
		AuthChanged?.Invoke(false);
		return logout;
	}
	public Task<ApiResult> GetMeAsync() => GetAsync($"{ApiRoot}/auth/me");

	private void CacheAuthenticatedUser(JsonElement data)
	{
		if (data.ValueKind != JsonValueKind.Object) return;
		if (data.TryGetProperty("user", out var nestedUser) && nestedUser.ValueKind == JsonValueKind.Object)
		{
			User = nestedUser.Clone();
			return;
		}
		// /auth/me in the Go backend returns the user object directly under data.
		if (data.TryGetProperty("id", out _) ||
			data.TryGetProperty("user_id", out _) ||
			data.TryGetProperty("username", out _) ||
			data.TryGetProperty("is_admin", out _))
			User = data.Clone();
	}

	public Task<ApiResult> GetFeaturesAsync() => GetAsync($"{ApiRoot}/features", auth: false);

	// =================================================================
	// Usuarios / Avatar / Presencia / Amigos / Catálogo / Juegos
	// =================================================================

	public Task<ApiResult> GetUserAsync(long userId) => GetAsync($"{ApiRoot}/users/{userId}");
	public Task<ApiResult> GetUserProfileAsync(long userId) => GetAsync($"{ApiRoot}/users/{userId}/profile");
	public Task<ApiResult> GetMyProfileAsync() => GetAsync($"{ApiRoot}/users/me/profile");
	public Task<ApiResult> UpdateMeAsync(object payload) => PatchJsonAsync($"{ApiRoot}/users/me", payload);
	public Task<ApiResult> UpdateMyProfileAsync(object payload) => PatchJsonAsync($"{ApiRoot}/users/me/profile", payload);
	public Task<ApiResult> GetUserSettingsAsync() => GetAsync($"{ApiRoot}/users/me/settings");
	public Task<ApiResult> UpdateUserSettingsAsync(object payload) => PatchJsonAsync($"{ApiRoot}/users/me/settings", payload);

	public Task<ApiResult> ChangePasswordAsync(string currentPassword, string newPassword) =>
		PutJsonAsync($"{ApiRoot}/users/me/password",
			new { current_password = currentPassword, new_password = newPassword });

	public Task<ApiResult> UpdateAccountAsync(object payload) => PatchJsonAsync($"{ApiRoot}/users/me/account", payload);

	public Task<ApiResult> GetUserInventoryAsync(long userId, string category = "")
	{
		var q = new Dictionary<string, string>();
		if (!string.IsNullOrEmpty(category)) q["category"] = category;
		return GetAsync($"{ApiRoot}/users/{userId}/inventory", q);
	}
	public Task<ApiResult> GetMyInventoryAsync(string category = "")
	{
		var q = new Dictionary<string, string>();
		if (!string.IsNullOrEmpty(category)) q["category"] = category;
		return GetAsync($"{ApiRoot}/users/me/inventory", q);
	}

	public Task<ApiResult> GetInventoryCategoriesAsync() => GetAsync($"{ApiRoot}/inventory/categories");

	public Task<ApiResult> GetAvatarCategoriesAsync() => GetAsync($"{ApiRoot}/avatar/categories");
	public Task<ApiResult> GetMyAvatarAsync() => GetAsync($"{ApiRoot}/users/me/avatar");
	public Task<ApiResult> GetUserAvatarAsync(long userId) => GetAsync($"{ApiRoot}/users/{userId}/avatar");
	public Task<ApiResult> DownloadAvatarItemAssetAsync(long userId, long itemId, string destination) =>
		DownloadAsync($"{ApiRoot}/users/{userId}/avatar/items/{itemId}/asset", destination);
	public Task<ApiResult> UpdateMyAvatarAsync(object changes) => PatchJsonAsync($"{ApiRoot}/users/me/avatar", changes);
	public Task<ApiResult> UpdateAvatarBodyColorsAsync(object colors) => PutJsonAsync($"{ApiRoot}/users/me/avatar/body-colors", colors);
	public Task<ApiResult> WearAvatarItemAsync(long itemId) => PostJsonAsync($"{ApiRoot}/users/me/avatar/items/{itemId}/wear", new { });
	public Task<ApiResult> RemoveAvatarItemAsync(long itemId) => DeleteAsync($"{ApiRoot}/users/me/avatar/items/{itemId}");

	public Task<ApiResult> GetPresenceAsync() => GetAsync($"{ApiRoot}/presence");
	// Search usernames on the server so the full account directory is queried
	// and profile_search_visibility is consistently respected.
	public Task<ApiResult> GetPublicProfileDirectoryAsync(string query) =>
		GetAsync($"{ApiRoot}/users/search", new Dictionary<string, string> { ["query"] = query });
	// Legacy endpoint payload uses { status }, not { presence }. New client
	// flows use renewable Online/Studio/Game leases instead of manual overrides.
	public Task<ApiResult> SetPresenceAsync(int status, string codes = "") => PutJsonAsync($"{ApiRoot}/presence", new { status, codes });

	private void AdoptPresenceSession(string kind, JsonElement data)
	{
		var sessionId = Str(data, "session_id");
		if (!string.IsNullOrWhiteSpace(sessionId))
			_presenceSessions[kind] = sessionId;
		if (data.ValueKind == JsonValueKind.Object &&
			data.TryGetProperty("heartbeat_interval_seconds", out var heartbeat) &&
			heartbeat.TryGetDouble(out var seconds))
			HeartbeatInterval = Math.Max(5.0, seconds);
		else HeartbeatInterval = HeartbeatFallback;
		PresenceStatus = Int(data, "presence", PresenceStatus);
		if (_heartbeatTimer != null)
		{
			_heartbeatTimer.WaitTime = HeartbeatInterval;
			if (_presenceSessions.Count > 0)
			{
				if (!_heartbeatTimer.IsStopped()) _heartbeatTimer.Stop();
				_heartbeatTimer.Start();
			}
		}
		PresenceChanged?.Invoke(PresenceStatus);
	}

	public async Task<ApiResult> StartPresenceAsync(string kind, long gameId = 0)
	{
		if (!IsAuthenticated()) return Fail("Not authenticated");
		string path = kind switch
		{
			"online" => $"{ApiRoot}/presence/sessions/online/start",
			"studio" => $"{ApiRoot}/presence/sessions/studio/start",
			"game" when gameId > 0 => $"{ApiRoot}/presence/sessions/games/{gameId}/start",
			"game" => "",
			_ => ""
		};
		if (string.IsNullOrEmpty(path)) return Fail("Unknown presence session type or invalid game ID");

		if (kind != "online" && _presenceSessions.ContainsKey(kind))
			await EndPresenceAsync(kind);

		var result = await PostJsonAsync(path, new { });
		if (!result.Ok) return result;
		if (kind == "online") _presenceSessions.Clear(); // Online start resets this token's old activity on the server.
		AdoptPresenceSession(kind, result.Data);
		return result;
	}

	private void OnHeartbeatTimeout()
	{
		if (_presenceSessions.Count == 0 || _httpBusy) return;
		_ = HeartbeatPresenceAsync();
	}

	private async Task HeartbeatPresenceAsync()
	{
		if (_httpBusy) return;
		_httpBusy = true;
		try
		{
			foreach (var key in new List<string>(_presenceSessions.Keys))
			{
				if (!_presenceSessions.TryGetValue(key, out var sid) || string.IsNullOrEmpty(sid)) continue;
				var r = await PostJsonAsync($"{ApiRoot}/presence/sessions/{Uri.EscapeDataString(sid)}/heartbeat", new { });
				if (r.Ok)
				{
					PresenceStatus = Int(r.Data, "presence", PresenceStatus);
					PresenceChanged?.Invoke(PresenceStatus);
					continue;
				}
				NotificationReceived?.Invoke($"Heartbeat failed ({key}): {r.Error}");
				if (r.StatusCode == 404 && IsAuthenticated())
				{
					// A paused client may miss the 60-second lease. Recreate it instead
					// of silently remaining Offline after the application resumes.
					_presenceSessions.Remove(key);
					var restart = await StartPresenceAsync(key, key == "game" ? _activePlayerGameId : 0);
					if (!restart.Ok) NotificationReceived?.Invoke($"Could not restart {key} presence: {restart.Error}");
				}
				else if (r.StatusCode == 401)
				{
					_presenceSessions.Clear();
					_heartbeatTimer.Stop();
					NotificationReceived?.Invoke("La sesión de autenticación ha caducado. Vuelve a iniciar sesión.");
					break;
				}
			}
		}
		finally { _httpBusy = false; }
	}

	public async Task EndPresenceAsync(string kind = "")
	{
		var keys = string.IsNullOrEmpty(kind)
			? new List<string>(_presenceSessions.Keys)
			: new List<string> { kind };

		foreach (var key in keys)
		{
			if (!_presenceSessions.TryGetValue(key, out var sid) || string.IsNullOrEmpty(sid)) continue;
			if (IsAuthenticated())
			{
				var ended = await DeleteAsync($"{ApiRoot}/presence/sessions/{Uri.EscapeDataString(sid)}");
				if (ended.Ok) PresenceStatus = Int(ended.Data, "presence", PresenceStatus);
			}
			_presenceSessions.Remove(key);
		}
		if (_presenceSessions.Count == 0) _heartbeatTimer.Stop();
		PresenceChanged?.Invoke(PresenceStatus);
	}

	public Task<ApiResult> ListFriendsAsync() => GetAsync($"{ApiRoot}/friends");
	public Task<ApiResult> RemoveFriendAsync(long userId) => DeleteAsync($"{ApiRoot}/friends/{userId}");
	public Task<ApiResult> SendFriendRequestAsync(long userId) => PostJsonAsync($"{ApiRoot}/friend-requests", new { to_user_id = userId });
	public Task<ApiResult> GetFriendRequestsAsync() => GetAsync($"{ApiRoot}/friend-requests");
	public Task<ApiResult> AcceptFriendRequestAsync(long requestId) => PostJsonAsync($"{ApiRoot}/friend-requests/{requestId}/accept", new { });
	public Task<ApiResult> DeclineFriendRequestAsync(long requestId) => PostJsonAsync($"{ApiRoot}/friend-requests/{requestId}/decline", new { });

	public Task<ApiResult> GetCatalogAsync() => GetAsync($"{ApiRoot}/catalog");
	public Task<ApiResult> GetCatalogMineAsync() => GetAsync($"{ApiRoot}/catalog/mine");
	public Task<ApiResult> GetCatalogItemAsync(long itemId) => GetAsync($"{ApiRoot}/catalog/{itemId}");
	public Task<ApiResult> UpdateCatalogItemAsync(long itemId, object payload) => PatchJsonAsync($"{ApiRoot}/catalog/{itemId}", payload);
	public Task<ApiResult> DeleteCatalogItemAsync(long itemId) => DeleteAsync($"{ApiRoot}/catalog/{itemId}");
	public Task<ApiResult> DownloadCatalogAssetAsync(long itemId, string destination) => DownloadAsync($"{ApiRoot}/catalog/{itemId}/asset", destination);
	public Task<ApiResult> CreateCatalogItemAsync(object payload) => PostJsonAsync($"{ApiRoot}/catalog", payload);
	public Task<ApiResult> PublishCatalogItemAsync(long itemId) => PostJsonAsync($"{ApiRoot}/catalog/{itemId}/publish", new { });
	public Task<ApiResult> PurchaseCatalogItemAsync(long itemId) => PostJsonAsync($"{ApiRoot}/catalog/{itemId}/purchase", new { });
	public Task<ApiResult> RedeemCodeAsync(string code) => PostJsonAsync($"{ApiRoot}/codes/redeem", new { code });
	public Task<ApiResult> GetWalletAsync() => GetAsync($"{ApiRoot}/economy/wallet");
	public Task<ApiResult> GetTransactionsAsync() => GetAsync($"{ApiRoot}/economy/transactions");

	public Task<ApiResult> GetGamesAsync() => GetAsync($"{ApiRoot}/games");
	public Task<ApiResult> GetMyGamesAsync() => GetAsync($"{ApiRoot}/games/mine");
	public Task<ApiResult> CreateGameAsync(string name, string description) => PostJsonAsync($"{ApiRoot}/games", new { name, description });
	public Task<ApiResult> GetGameAsync(long gameId) => GetAsync($"{ApiRoot}/games/{gameId}");
	public Task<ApiResult> GetGameAssetsAsync(long gameId) => GetAsync($"{ApiRoot}/games/{gameId}/assets");
	public Task<ApiResult> DownloadGameAssetAsync(long gameId, long assetId, string destination) => DownloadAsync($"{ApiRoot}/games/{gameId}/assets/{assetId}/download", destination);
	public Task<ApiResult> SetGameAssetsAsync(long gameId, object[] assets) => PutJsonAsync($"{ApiRoot}/games/{gameId}/assets", new { assets });
	public Task<ApiResult> UpdateGameAsync(long gameId, object payload) => PutJsonAsync($"{ApiRoot}/games/{gameId}", payload);

	// STUDIO — endpoints de publicación y desarrollo

	public async Task<ApiResult> SaveGameDraftAsync(long gameId, byte[] atpf)
	{
		var normalized = AtpfCodec.NormalizeForPublishing(atpf, $"Game_{gameId}");
		if (!normalized.ok) return new ApiResult { Ok = false, Error = normalized.error };
		return await SendBinaryAsync(HttpMethod.Put, $"{ApiRoot}/games/{gameId}/draft", normalized.bytes, "application/octet-stream");
	}

	public async Task<ApiResult> PublishGameAsync(long gameId, byte[] atpf)
	{
		var normalized = AtpfCodec.NormalizeForPublishing(atpf, $"Game_{gameId}");
		if (!normalized.ok) return new ApiResult { Ok = false, Error = normalized.error };
		return await SendBinaryAsync(HttpMethod.Post, $"{ApiRoot}/games/{gameId}/publish", normalized.bytes, "application/atpf");
	}

	public Task<ApiResult> GetPublishStatusAsync(long gameId) =>
		GetAsync($"{ApiRoot}/games/{gameId}/publish/status");

	public Task<ApiResult> GetGameVersionsAsync(long gameId) =>
		GetAsync($"{ApiRoot}/games/{gameId}/versions");

	public Task<ApiResult> DownloadGameVersionAsync(long gameId, long versionId, string destination) =>
		DownloadAsync($"{ApiRoot}/games/{gameId}/versions/{versionId}/download", destination);

	public Task<ApiResult> DeleteGameAsync(long gameId) => DeleteAsync($"{ApiRoot}/games/{gameId}");
	public Task<ApiResult> DownloadGameAsync(long gameId, string destination) => DownloadAsync($"{ApiRoot}/games/{gameId}/download", destination);
	public Task<ApiResult> JoinGameAsync(long gameId) => PostJsonAsync($"{ApiRoot}/games/{gameId}/join", new { transports = new[] { "tcp" } });

	// Assets de desarrollo
	public Task<ApiResult> GetDevelopmentAssetsAsync() => GetAsync($"{ApiRoot}/assets");
	public Task<ApiResult> CreateAssetUploadSessionAsync(object payload) => PostJsonAsync($"{ApiRoot}/assets/uploads", payload);
	public Task<ApiResult> GetAssetUploadStatusAsync(string uploadId) => GetAsync($"{ApiRoot}/assets/uploads/{Uri.EscapeDataString(uploadId)}");
	public Task<ApiResult> UploadAssetChunkAsync(string uploadId, int index, byte[] chunk) => SendBinaryAsync(HttpMethod.Put, $"{ApiRoot}/assets/uploads/{Uri.EscapeDataString(uploadId)}/chunks/{index}", chunk);
	public Task<ApiResult> CompleteAssetUploadAsync(string uploadId) => PostJsonAsync($"{ApiRoot}/assets/uploads/{Uri.EscapeDataString(uploadId)}/complete", new { });
	public Task<ApiResult> CancelAssetUploadAsync(string uploadId) => DeleteAsync($"{ApiRoot}/assets/uploads/{Uri.EscapeDataString(uploadId)}");
	public Task<ApiResult> CreateDevelopmentAssetAsync(object payload) => PostJsonAsync($"{ApiRoot}/assets", payload);
	public Task<ApiResult> GetDevelopmentAssetAsync(long assetId) => GetAsync($"{ApiRoot}/assets/{assetId}");
	public Task<ApiResult> UpdateDevelopmentAssetAsync(long assetId, object payload) => PatchJsonAsync($"{ApiRoot}/assets/{assetId}", payload);
	public Task<ApiResult> DeleteDevelopmentAssetAsync(long assetId) => DeleteAsync($"{ApiRoot}/assets/{assetId}");
	public Task<ApiResult> CreateDevelopmentAssetVersionAsync(long assetId, object payload) => PostJsonAsync($"{ApiRoot}/assets/{assetId}/versions", payload);
	public Task<ApiResult> GetDevelopmentAssetVersionsAsync(long assetId) => GetAsync($"{ApiRoot}/assets/{assetId}/versions");
	public Task<ApiResult> DownloadDevelopmentAssetAsync(long assetId, string destination) => DownloadAsync($"{ApiRoot}/assets/{assetId}/download", destination);
	public Task<ApiResult> DownloadDevelopmentAssetVersionAsync(long assetId, long versionId, string destination) => DownloadAsync($"{ApiRoot}/assets/{assetId}/versions/{versionId}/download", destination);

	// Las rutas /internal/game-servers/* solo pueden llamarse desde el proceso dedicado
	// mediante X-AltoriaPlay-Server-Key. No exponerlas desde el cliente Godot.

	// Foros
	public Task<ApiResult> GetForumsAsync() => GetAsync($"{ApiRoot}/forums");
	public Task<ApiResult> CreateForumAsync(object payload) => PostJsonAsync($"{ApiRoot}/forums", payload);
	public Task<ApiResult> GetForumPostsAsync(long forumId) => GetAsync($"{ApiRoot}/forums/{forumId}/posts");
	public Task<ApiResult> CreateForumPostAsync(long forumId, object payload) => PostJsonAsync($"{ApiRoot}/forums/{forumId}/posts", payload);
	public Task<ApiResult> CreatePostReplyAsync(long postId, object payload) => PostJsonAsync($"{ApiRoot}/posts/{postId}/replies", payload);
	public Task<ApiResult> UpdateForumSettingsAsync(long forumId, object payload) => PatchJsonAsync($"{ApiRoot}/forums/{forumId}/settings", payload);

	// Grupos
	public Task<ApiResult> GetGroupsAsync() => GetAsync($"{ApiRoot}/groups");
	public Task<ApiResult> CreateGroupAsync(object payload) => PostJsonAsync($"{ApiRoot}/groups", payload);
	public Task<ApiResult> GetMyGroupInvitesAsync() => GetAsync($"{ApiRoot}/groups/me/invites");
	public Task<ApiResult> GetGroupAsync(long groupId) => GetAsync($"{ApiRoot}/groups/{groupId}");
	public Task<ApiResult> UpdateGroupConfigAsync(long groupId, object payload) => PatchJsonAsync($"{ApiRoot}/groups/{groupId}/config", payload);
	public Task<ApiResult> UpdateGroupSettingsAsync(long groupId, object payload) => PatchJsonAsync($"{ApiRoot}/groups/{groupId}/settings", payload);
	public Task<ApiResult> DeleteGroupAsync(long groupId) => DeleteAsync($"{ApiRoot}/groups/{groupId}");
	public Task<ApiResult> TransferGroupOwnershipAsync(long groupId, long newOwnerId) => PostJsonAsync($"{ApiRoot}/groups/{groupId}/transfer-ownership", new { new_owner_id = newOwnerId });
	public Task<ApiResult> GetGroupRolesAsync(long groupId) => GetAsync($"{ApiRoot}/groups/{groupId}/roles");
	public Task<ApiResult> CreateGroupRoleAsync(long groupId, object payload) => PostJsonAsync($"{ApiRoot}/groups/{groupId}/roles", payload);
	public Task<ApiResult> UpdateGroupRoleAsync(long groupId, string role, object payload) => PatchJsonAsync($"{ApiRoot}/groups/{groupId}/roles/{Uri.EscapeDataString(role)}", payload);
	public Task<ApiResult> DeleteGroupRoleAsync(long groupId, string role) => DeleteAsync($"{ApiRoot}/groups/{groupId}/roles/{Uri.EscapeDataString(role)}");
	public Task<ApiResult> SetGroupMemberRoleAsync(long groupId, long userId, string role) => PutJsonAsync($"{ApiRoot}/groups/{groupId}/members/{userId}/role", new { role });
	public Task<ApiResult> RemoveGroupMemberAsync(long groupId, long userId) => DeleteAsync($"{ApiRoot}/groups/{groupId}/members/{userId}");
	public Task<ApiResult> BanGroupMemberAsync(long groupId, long userId) => PostJsonAsync($"{ApiRoot}/groups/{groupId}/members/{userId}/ban", new { });
	public Task<ApiResult> UnbanGroupMemberAsync(long groupId, long userId) => DeleteAsync($"{ApiRoot}/groups/{groupId}/members/{userId}/ban");
	public Task<ApiResult> InviteGroupMemberAsync(long groupId, long userId) => PostJsonAsync($"{ApiRoot}/groups/{groupId}/invites", new { user_id = userId });
	public Task<ApiResult> AcceptGroupInviteAsync(long groupId) => PostJsonAsync($"{ApiRoot}/groups/{groupId}/invites/accept", new { });
	public Task<ApiResult> LeaveGroupAsync(long groupId) => PostJsonAsync($"{ApiRoot}/groups/{groupId}/leave", new { });
	public Task<ApiResult> JoinGroupAsync(long groupId) => PostJsonAsync($"{ApiRoot}/groups/{groupId}/join", new { });
	public Task<ApiResult> GetGroupWallAsync(long groupId) => GetAsync($"{ApiRoot}/groups/{groupId}/wall");
	public Task<ApiResult> PostGroupWallAsync(long groupId, object payload) => PostJsonAsync($"{ApiRoot}/groups/{groupId}/wall", payload);
	public Task<ApiResult> GetGroupAnnouncementsAsync(long groupId) => GetAsync($"{ApiRoot}/groups/{groupId}/announcements");
	public Task<ApiResult> PostGroupAnnouncementAsync(long groupId, object payload) => PostJsonAsync($"{ApiRoot}/groups/{groupId}/announcements", payload);

	// Chat
	public Task<ApiResult> GetChatsAsync() => GetAsync($"{ApiRoot}/chats");
	public Task<ApiResult> OpenDirectMessageAsync(long userId) => PostJsonAsync($"{ApiRoot}/chats/dm", new { user_id = userId });
	public Task<ApiResult> CreateGroupChatAsync(object payload) => PostJsonAsync($"{ApiRoot}/chats/group", payload);
	public Task<ApiResult> InviteToGroupChatAsync(long chatId, long userId) => PostJsonAsync($"{ApiRoot}/chats/{chatId}/invite", new { user_id = userId });
	public Task<ApiResult> GetChatMessagesAsync(long chatId) => GetAsync($"{ApiRoot}/chats/{chatId}/messages");
	public Task<ApiResult> SendChatMessageAsync(long chatId, string message) => PostJsonAsync($"{ApiRoot}/chats/{chatId}/messages", new { body = message });

	// Admin
	public Task<ApiResult> GetAdminSettingsAsync() => GetAsync($"{ApiRoot}/admin/settings");
	public Task<ApiResult> SetAdminSettingsAsync(object payload) => PutJsonAsync($"{ApiRoot}/admin/settings", payload);
	public Task<ApiResult> ListAdminsAsync() => GetAsync($"{ApiRoot}/admin/admins");
	public Task<ApiResult> GrantAdminAsync(long userId) => PostJsonAsync($"{ApiRoot}/admin/admins/{userId}/grant", new { });
	public Task<ApiResult> RevokeAdminAsync(long userId) => PostJsonAsync($"{ApiRoot}/admin/admins/{userId}/revoke", new { });

	// AI
	public Task<ApiResult> AiAssistantChatAsync(object payload) => PostJsonAsync($"{AiRoot}/chat", payload);
	public Task<ApiResult> AiAssistantInfoAsync() => GetAsync($"{AiRoot}/info", auth: false);

	// =================================================================
	// Helpers JSON
	// =================================================================

	private static string Str(JsonElement el, string name, string fallback = "")
	{
		if (el.ValueKind == JsonValueKind.Object && el.TryGetProperty(name, out var p))
		{
			return p.ValueKind switch
			{
				JsonValueKind.String => p.GetString() ?? fallback,
				JsonValueKind.Number => p.ToString(),
				JsonValueKind.True => "true",
				JsonValueKind.False => "false",
				_ => fallback
			};
		}
		return fallback;
	}

	private static int Int(JsonElement el, string name, int fallback = 0)
	{
		if (el.ValueKind == JsonValueKind.Object && el.TryGetProperty(name, out var p))
		{
			if (p.ValueKind == JsonValueKind.Number && p.TryGetInt32(out var v)) return v;
			if (p.ValueKind == JsonValueKind.String && int.TryParse(p.GetString(), out var s)) return s;
		}
		return fallback;
	}

	private static long Long(JsonElement el, string name, long fallback = 0)
	{
		if (el.ValueKind == JsonValueKind.Object && el.TryGetProperty(name, out var p))
		{
			if (p.ValueKind == JsonValueKind.Number && p.TryGetInt64(out var v)) return v;
			if (p.ValueKind == JsonValueKind.String && long.TryParse(p.GetString(), out var s)) return s;
		}
		return fallback;
	}

	private static JsonElement Arr(JsonElement el, string name)
	{
		if (el.ValueKind == JsonValueKind.Object && el.TryGetProperty(name, out var p) && p.ValueKind == JsonValueKind.Array)
			return p;
		return default;
	}

	private static JsonElement FindArray(JsonElement root, params string[] names)
	{
		foreach (var name in names)
		{
			var arr = Arr(root, name);
			if (arr.ValueKind == JsonValueKind.Array) return arr;
		}
		if (root.ValueKind == JsonValueKind.Array) return root;
		var data = Arr(root, "data");
		if (data.ValueKind == JsonValueKind.Array) return data;
		if (root.ValueKind == JsonValueKind.Object)
		{
			foreach (var prop in root.EnumerateObject())
				if (prop.Value.ValueKind == JsonValueKind.Array)
					return prop.Value;
		}
		return default;
	}
}

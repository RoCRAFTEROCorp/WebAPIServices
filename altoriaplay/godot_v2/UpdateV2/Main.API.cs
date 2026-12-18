#nullable enable
using Godot;
using System;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using HttpClient = System.Net.Http.HttpClient;
using Timer = Godot.Timer;

namespace AltoriaPlay;

// =====================================================================
// ApiResult
// =====================================================================

public sealed class ApiResult
{
	public bool Ok { get; init; }
	public int StatusCode { get; init; }
	public JsonElement Root { get; init; }
	public string Error { get; init; } = "";

	public JsonElement Data =>
		Root.ValueKind == JsonValueKind.Object &&
		Root.TryGetProperty("data", out var data)
			? data
			: Root;
}

// =====================================================================
// AtpfCodec — encoder/decoder del formato ATPF v1
// =====================================================================

public static class AtpfCodec
{
	public const uint Version = 1;
	public const int MaxPlaceBytes = 200 * 1024 * 1024;
	public const int MaxAssetBytes = 50 * 1024 * 1024;

	public static byte[] Encode(Dictionary<string, object?> document, byte[]? binaryTail = null, int limit = MaxAssetBytes)
	{
		binaryTail ??= Array.Empty<byte>();
		var json = JsonSerializer.SerializeToUtf8Bytes(document);

		if (json.Length + binaryTail.Length + 12 > limit)
			throw new InvalidOperationException("ATPF payload exceeds size limit");

		using var ms = new MemoryStream();
		using var bw = new BinaryWriter(ms, Encoding.UTF8, leaveOpen: true);

		bw.Write(Encoding.ASCII.GetBytes("ATPF"));
		bw.Write(Version);
		bw.Write((uint)json.Length);
		bw.Write(json);
		bw.Write(binaryTail);
		bw.Flush();

		return ms.ToArray();
	}

	public static (bool ok, JsonElement document, byte[] tail, string error) Decode(byte[] raw, int limit = MaxPlaceBytes, bool allowTail = true)
	{
		if (raw.Length < 12 || raw.Length > limit)
			return (false, default, Array.Empty<byte>(), "Invalid ATPF file size");

		if (Encoding.ASCII.GetString(raw, 0, 4) != "ATPF")
			return (false, default, Array.Empty<byte>(), "Invalid ATPF signature");

		var version = BitConverter.ToUInt32(raw, 4);
		var payloadSize = BitConverter.ToUInt32(raw, 8);

		if (version != Version)
			return (false, default, Array.Empty<byte>(), $"Unsupported ATPF version {version}");

		if (payloadSize < 2 || payloadSize > raw.Length - 12 || (!allowTail && payloadSize != raw.Length - 12))
			return (false, default, Array.Empty<byte>(), "Invalid ATPF payload length");

		var payload = raw.AsSpan(12, (int)payloadSize).ToArray();
		var tail = raw.AsSpan(12 + (int)payloadSize).ToArray();

		try
		{
			var doc = JsonDocument.Parse(payload).RootElement.Clone();
			return (true, doc, tail, "");
		}
		catch (Exception ex)
		{
			return (false, default, Array.Empty<byte>(), "Invalid ATPF JSON: " + ex.Message);
		}
	}
}

// =====================================================================
// Main — composición principal (parcial)
// =====================================================================

public partial class Main : Control
{
	public const string ApiRoot = "/altoriaplay-service";
	public const string AiRoot = "/ai-assistant-service";
	public const double HeartbeatFallback = 15.0;

	private static readonly HttpMethod PatchMethod = new("PATCH");

	[Export] public string ApiBase { get; set; } = "http://127.0.0.1:8080";

	public string Token { get; private set; } = "";
	public JsonElement User { get; private set; }
	public int PresenceStatus { get; private set; }
	public double HeartbeatInterval { get; private set; } = HeartbeatFallback;

	public event Action<bool>? AuthChanged;
	public event Action<int>? PresenceChanged;
	public event Action<string>? NotificationReceived;

	private readonly HttpClient _http = new();
	private readonly Dictionary<string, string> _presenceSessions = new();
	private Timer _heartbeatTimer = null!;
	private bool _httpBusy;
	private bool _ready;

	// UI
	private Control? _loginScreen;
	private Control? _mainScreen;
	private VBoxContainer? _pageContainer;
	private Label? _pageTitle;
	private Label? _sidebarUser;
	private PanelContainer? _toastPanel;
	private Label? _toastLabel;
	private Timer? _toastTimer;
	private Func<Task>? _pageBuilder;

	// =================================================================
	// Ciclo de vida
	// =================================================================

	public override void _Ready()
	{
		if (_ready) return;
		_ready = true;

		_http.Timeout = TimeSpan.FromSeconds(120);
		LoadSettings();

		_heartbeatTimer = new Timer
		{
			WaitTime = HeartbeatFallback,
			OneShot = false,
			Autostart = false
		};
		AddChild(_heartbeatTimer);
		_heartbeatTimer.Timeout += OnHeartbeatTimeout;

		BuildShell();

		GetTree().AutoAcceptQuit = false;
		GetTree().Root.CloseRequested += OnCloseRequested;

		if (IsAuthenticated())
			_ = TryRestoreSessionAsync();
		else
			ShowLoginScreen();
	}

	public override void _ExitTree()
	{
		if (_heartbeatTimer != null)
		{
			_heartbeatTimer.Timeout -= OnHeartbeatTimeout;
			_heartbeatTimer.Stop();
		}
		if (GetTree() != null && GetTree().Root != null)
			GetTree().Root.CloseRequested -= OnCloseRequested;
		_http.Dispose();
	}

	private void OnCloseRequested() => _ = CloseGracefullyAsync();

	private async Task CloseGracefullyAsync()
	{
		try
		{
			if (_presenceSessions.Count > 0) await EndPresenceAsync();
			if (IsAuthenticated()) await LogoutAsync();
		}
		catch { }
		CallDeferred(nameof(QuitGame));
	}

	private void QuitGame() => GetTree().Quit();

	// =================================================================
	// Shell UI
	// =================================================================

	private void BuildShell()
	{
		SetAnchorsPreset(LayoutPreset.FullRect);

		var bg = new ColorRect { Color = new Color(0.10f, 0.10f, 0.14f) };
		bg.SetAnchorsPreset(LayoutPreset.FullRect);
		AddChild(bg);

		BuildLoginScreen();
		BuildMainScreen();
		BuildToast();
	}

	private void BuildLoginScreen()
	{
		var center = new CenterContainer();
		center.SetAnchorsPreset(LayoutPreset.FullRect);
		AddChild(center);
		_loginScreen = center;

		var panel = new PanelContainer { CustomMinimumSize = new Vector2(480, 0) };
		var style = new StyleBoxFlat
		{
			BgColor = new Color(0.16f, 0.16f, 0.20f),
			BorderColor = new Color(0.28f, 0.28f, 0.34f),
			BorderWidthLeft = 1, BorderWidthRight = 1, BorderWidthTop = 1, BorderWidthBottom = 1,
			ContentMarginLeft = 24, ContentMarginRight = 24, ContentMarginTop = 24, ContentMarginBottom = 24,
			CornerRadiusTopLeft = 8, CornerRadiusTopRight = 8, CornerRadiusBottomLeft = 8, CornerRadiusBottomRight = 8
		};
		panel.AddThemeStyleboxOverride("panel", style);
		center.AddChild(panel);

		var vbox = new VBoxContainer();
		vbox.AddThemeConstantOverride("separation", 8);
		panel.AddChild(vbox);

		var title = new Label { Text = "AltoriaPlay", HorizontalAlignment = HorizontalAlignment.Center };
		title.AddThemeFontSizeOverride("font_size", 28);
		vbox.AddChild(title);

		var subtitle = new Label { Text = "Iniciar sesión o crear cuenta", HorizontalAlignment = HorizontalAlignment.Center };
		subtitle.Modulate = new Color(0.7f, 0.7f, 0.75f);
		vbox.AddChild(subtitle);

		vbox.AddChild(new Label { Text = "Servidor" });
		var apiInput = new LineEdit { Text = ApiBase, SizeFlagsHorizontal = SizeFlags.ExpandFill };
		apiInput.TextChanged += t => ApiBase = t.TrimEnd('/');
		vbox.AddChild(apiInput);

		vbox.AddChild(new Label { Text = "Usuario" });
		var userInput = new LineEdit { PlaceholderText = "3-32 letras/números/_", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		vbox.AddChild(userInput);

		vbox.AddChild(new Label { Text = "Email (obligatorio para crear cuenta)" });
		var emailInput = new LineEdit { PlaceholderText = "tu@email.com", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		vbox.AddChild(emailInput);

		vbox.AddChild(new Label { Text = "Nombre visible (opcional)" });
		var displayInput = new LineEdit { PlaceholderText = "Tu nombre en el juego", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		vbox.AddChild(displayInput);

		vbox.AddChild(new Label { Text = "Contraseña" });
		var passInput = new LineEdit { PlaceholderText = "mínimo 8 caracteres", Secret = true, SizeFlagsHorizontal = SizeFlags.ExpandFill };
		vbox.AddChild(passInput);

		var btnRow = new HBoxContainer();
		btnRow.AddThemeConstantOverride("separation", 8);
		vbox.AddChild(btnRow);

		var loginBtn = new Button { Text = "Entrar", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		loginBtn.Pressed += async () =>
		{
			if (!ValidateLoginInput(userInput.Text, passInput.Text, out var loginErr)) { Toast(loginErr, true); return; }
			Toast("Iniciando sesión...");
			try
			{
				var r = await LoginAsync(userInput.Text.Trim(), passInput.Text);
				if (r.Ok) { Toast("¡Bienvenido, " + Str(User, "username", "jugador") + "!"); ShowMainScreen(); }
				else Toast("Error: " + r.Error, true);
			}
			catch (Exception ex) { Toast("Error: " + ex.Message, true); }
		};
		btnRow.AddChild(loginBtn);

		var registerBtn = new Button { Text = "Crear cuenta", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		registerBtn.Pressed += async () =>
		{
			if (!ValidateRegisterInput(userInput.Text, emailInput.Text, passInput.Text, out var regErr)) { Toast(regErr, true); return; }
			Toast("Creando cuenta...");
			try
			{
				var r = await RegisterAsync(userInput.Text.Trim(), passInput.Text, emailInput.Text.Trim(), displayInput.Text.Trim());
				if (r.Ok) Toast("Cuenta creada. Ahora pulsa Entrar.");
				else Toast("Error: " + r.Error, true);
			}
			catch (Exception ex) { Toast("Error: " + ex.Message, true); }
		};
		btnRow.AddChild(registerBtn);

		var hint = new Label
		{
			Text = "Usuario: 3-32 letras/números/_. Contraseña: 8-72 bytes. Email válido obligatorio.",
			AutowrapMode = TextServer.AutowrapMode.WordSmart,
			Modulate = new Color(0.6f, 0.6f, 0.65f)
		};
		hint.AddThemeFontSizeOverride("font_size", 11);
		vbox.AddChild(hint);
	}

	private static bool ValidateLoginInput(string username, string password, out string error)
	{
		error = "";
		if (string.IsNullOrWhiteSpace(username)) { error = "Usuario requerido"; return false; }
		if (string.IsNullOrEmpty(password)) { error = "Contraseña requerida"; return false; }
		return true;
	}

	private static bool ValidateRegisterInput(string username, string email, string password, out string error)
	{
		error = "";
		username = (username ?? "").Trim();
		email = (email ?? "").Trim();

		if (username.Length < 3 || username.Length > 32)
		{ error = "El usuario debe tener entre 3 y 32 caracteres"; return false; }
		foreach (var ch in username)
			if (!(char.IsLetterOrDigit(ch) || ch == '_'))
			{ error = "El usuario solo puede contener letras, números y guiones bajos"; return false; }

		if (string.IsNullOrEmpty(email))
		{ error = "Email obligatorio para crear la cuenta"; return false; }
		if (!IsValidEmail(email))
		{ error = "Formato de email inválido (ej: usuario@dominio.com)"; return false; }

		var passBytes = Encoding.UTF8.GetByteCount(password ?? "");
		if (passBytes < 8 || passBytes > 72)
		{ error = "La contraseña debe tener entre 8 y 72 bytes"; return false; }

		return true;
	}

	private static bool IsValidEmail(string email)
	{
		if (string.IsNullOrWhiteSpace(email)) return false;
		if (email.Length > 254) return false;
		var at = email.IndexOf('@');
		if (at <= 0 || at == email.Length - 1) return false;
		if (email.IndexOf('@', at + 1) >= 0) return false;

		var local = email.Substring(0, at);
		var domain = email.Substring(at + 1);

		if (local.Length == 0 || local.Length > 64) return false;
		if (domain.Length == 0 || domain.Length > 255) return false;
		if (!domain.Contains('.')) return false;
		if (domain.StartsWith('.') || domain.EndsWith('.')) return false;
		if (domain.Contains("..")) return false;

		foreach (var ch in local)
		{
			if (char.IsLetterOrDigit(ch)) continue;
			if (ch == '.' || ch == '_' || ch == '-' || ch == '+') continue;
			return false;
		}
		foreach (var ch in domain)
		{
			if (char.IsLetterOrDigit(ch)) continue;
			if (ch == '.' || ch == '-') continue;
			return false;
		}
		return true;
	}

	private void BuildMainScreen()
	{
		var root = new HBoxContainer();
		root.SetAnchorsPreset(LayoutPreset.FullRect);
		AddChild(root);
		root.Visible = false;
		_mainScreen = root;

		var sidebarPanel = new PanelContainer { CustomMinimumSize = new Vector2(220, 0) };
		var sidebarStyle = new StyleBoxFlat
		{
			BgColor = new Color(0.14f, 0.14f, 0.18f),
			BorderColor = new Color(0.24f, 0.24f, 0.28f),
			BorderWidthRight = 1,
			ContentMarginLeft = 12, ContentMarginRight = 12, ContentMarginTop = 16, ContentMarginBottom = 16
		};
		sidebarPanel.AddThemeStyleboxOverride("panel", sidebarStyle);
		root.AddChild(sidebarPanel);

		var sidebarVBox = new VBoxContainer();
		sidebarVBox.AddThemeConstantOverride("separation", 4);
		sidebarPanel.AddChild(sidebarVBox);

		_sidebarUser = new Label
		{
			Text = "No autenticado",
			HorizontalAlignment = HorizontalAlignment.Center,
			AutowrapMode = TextServer.AutowrapMode.WordSmart
		};
		_sidebarUser.AddThemeFontSizeOverride("font_size", 16);
		sidebarVBox.AddChild(_sidebarUser);
		sidebarVBox.AddChild(new HSeparator());

		AddNavButton(sidebarVBox, "👤  Perfil", "profile", BuildProfilePage);
		AddNavButton(sidebarVBox, "👥  Amigos", "friends", BuildFriendsPage);
		AddNavButton(sidebarVBox, "🛒  Catálogo", "catalog", BuildCatalogPage);
		AddNavButton(sidebarVBox, "💰  Cartera", "wallet", BuildWalletPage);
		AddNavButton(sidebarVBox, "🎒  Inventario", "inventory", BuildInventoryPage);
		AddNavButton(sidebarVBox, "🎨  Avatar", "avatar", BuildAvatarPage);
		AddNavButton(sidebarVBox, "🎮  Juegos", "games", BuildGamesPage);
		AddNavButton(sidebarVBox, "🛠️  Studio", "studio", BuildStudioPage);
		AddNavButton(sidebarVBox, "🏰  Grupos", "groups", BuildGroupsPage);
		AddNavButton(sidebarVBox, "💬  Chats", "chats", BuildChatsPage);
		AddNavButton(sidebarVBox, "📰  Foros", "forums", BuildForumsPage);
		AddNavButton(sidebarVBox, "🟢  Presencia", "presence", BuildPresencePage);
		AddNavButton(sidebarVBox, "⚙️  Admin", "admin", BuildAdminPage);

		sidebarVBox.AddChild(new Control { SizeFlagsVertical = SizeFlags.ExpandFill });

		var logoutBtn = new Button { Text = "🚪  Cerrar sesión" };
		logoutBtn.Pressed += async () =>
		{
			try
			{
				await LogoutAsync();
				ShowLoginScreen();
				Toast("Sesión cerrada.");
			}
			catch (Exception ex) { Toast("Error: " + ex.Message, true); }
		};
		sidebarVBox.AddChild(logoutBtn);

		var contentPanel = new PanelContainer { SizeFlagsHorizontal = SizeFlags.ExpandFill };
		var contentStyle = new StyleBoxFlat
		{
			BgColor = new Color(0.12f, 0.12f, 0.15f),
			ContentMarginLeft = 16, ContentMarginRight = 16, ContentMarginTop = 16, ContentMarginBottom = 16
		};
		contentPanel.AddThemeStyleboxOverride("panel", contentStyle);
		root.AddChild(contentPanel);

		var contentVBox = new VBoxContainer();
		contentVBox.AddThemeConstantOverride("separation", 12);
		contentPanel.AddChild(contentVBox);

		var header = new HBoxContainer();
		header.AddThemeConstantOverride("separation", 12);
		contentVBox.AddChild(header);

		_pageTitle = new Label { Text = "Perfil", SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageTitle.AddThemeFontSizeOverride("font_size", 22);
		header.AddChild(_pageTitle);

		var refreshBtn = new Button { Text = "🔄  Refrescar" };
		refreshBtn.Pressed += async () =>
		{
			if (_pageBuilder == null) return;
			Toast("Actualizando...");
			try { await _pageBuilder(); }
			catch (Exception ex) { Toast("Error: " + ex.Message, true); }
		};
		header.AddChild(refreshBtn);

		contentVBox.AddChild(new HSeparator());

		var scroll = new ScrollContainer
		{
			SizeFlagsHorizontal = SizeFlags.ExpandFill,
			SizeFlagsVertical = SizeFlags.ExpandFill,
			HorizontalScrollMode = ScrollContainer.ScrollMode.Disabled
		};
		contentVBox.AddChild(scroll);

		_pageContainer = new VBoxContainer { SizeFlagsHorizontal = SizeFlags.ExpandFill };
		_pageContainer.AddThemeConstantOverride("separation", 8);
		scroll.AddChild(_pageContainer);
	}

	private void AddNavButton(VBoxContainer parent, string text, string pageId, Func<Task> builder)
	{
		var btn = new Button
		{
			Text = text,
			Alignment = HorizontalAlignment.Left,
			SizeFlagsHorizontal = SizeFlags.ExpandFill
		};
		btn.Pressed += async () =>
		{
			try { await NavigateTo(pageId, builder); }
			catch (Exception ex) { Toast("Error: " + ex.Message, true); }
		};
		parent.AddChild(btn);
	}

	private void BuildToast()
	{
		var margin = new MarginContainer();
		margin.SetAnchorsPreset(LayoutPreset.TopRight);
		margin.OffsetLeft = -420;
		margin.OffsetRight = -16;
		margin.OffsetTop = 16;
		margin.OffsetBottom = 80;
		AddChild(margin);

		_toastPanel = new PanelContainer { Visible = false };
		var style = new StyleBoxFlat
		{
			BgColor = new Color(0.20f, 0.20f, 0.26f),
			BorderColor = new Color(0.35f, 0.35f, 0.42f),
			BorderWidthLeft = 1, BorderWidthRight = 1, BorderWidthTop = 1, BorderWidthBottom = 1,
			ContentMarginLeft = 16, ContentMarginRight = 16, ContentMarginTop = 10, ContentMarginBottom = 10,
			CornerRadiusTopLeft = 6, CornerRadiusTopRight = 6, CornerRadiusBottomLeft = 6, CornerRadiusBottomRight = 6
		};
		_toastPanel.AddThemeStyleboxOverride("panel", style);
		margin.AddChild(_toastPanel);

		_toastLabel = new Label { Text = "", AutowrapMode = TextServer.AutowrapMode.WordSmart };
		_toastPanel.AddChild(_toastLabel);

		_toastTimer = new Timer { WaitTime = 3.0, OneShot = true };
		AddChild(_toastTimer);
		_toastTimer.Timeout += () => { if (_toastPanel != null) _toastPanel.Visible = false; };
	}

	// =================================================================
	// Navegación
	// =================================================================

	private void ShowLoginScreen()
	{
		if (_loginScreen != null) _loginScreen.Visible = true;
		if (_mainScreen != null) _mainScreen.Visible = false;
	}

	private void ShowMainScreen()
	{
		if (_loginScreen != null) _loginScreen.Visible = false;
		if (_mainScreen != null) _mainScreen.Visible = true;
		if (_sidebarUser != null) _sidebarUser.Text = "👤  " + Str(User, "username", "jugador");
		_ = NavigateTo("profile", BuildProfilePage);
	}

	private async Task NavigateTo(string pageId, Func<Task> builder)
	{
		_pageBuilder = builder;
		if (_pageTitle != null)
		{
			_pageTitle.Text = pageId switch
			{
				"profile"   => "👤  Perfil",
				"friends"   => "👥  Amigos",
				"catalog"   => "🛒  Catálogo",
				"wallet"    => "💰  Cartera",
				"inventory" => "🎒  Inventario",
				"avatar"    => "🎨  Avatar",
				"games"     => "🎮  Juegos",
				"studio"    => "🛠️  Studio",
				"groups"    => "🏰  Grupos",
				"chats"     => "💬  Chats",
				"forums"    => "📰  Foros",
				"presence"  => "🟢  Presencia",
				"admin"     => "⚙️  Administración",
				_ => pageId
			};
		}
		await builder();
	}

	// =================================================================
	// Toast
	// =================================================================

	private void Toast(string message, bool isError = false)
	{
		GD.Print("[AltoriaPlay] ", isError ? "ERROR: " : "", message);
		CallDeferred(nameof(ShowToastDeferred), message, isError);
	}

	private void ShowToastDeferred(string message, bool isError)
	{
		if (_toastLabel == null || _toastPanel == null) return;
		_toastLabel.Text = message;
		_toastLabel.Modulate = isError ? new Color(1f, 0.55f, 0.55f) : new Color(0.7f, 1f, 0.7f);
		_toastPanel.Visible = true;
		_toastTimer?.Start();
	}

	// =================================================================
	// Helpers UI
	// =================================================================

	private void ClearPage()
	{
		if (_pageContainer == null) return;
		foreach (Node child in _pageContainer.GetChildren())
			child.QueueFree();
	}

	private void AddSectionHeader(string text)
	{
		if (_pageContainer == null) return;
		var label = new Label { Text = text };
		label.AddThemeFontSizeOverride("font_size", 17);
		label.Modulate = new Color(0.85f, 0.85f, 0.95f);
		_pageContainer.AddChild(label);
		_pageContainer.AddChild(new HSeparator());
	}

	private void AddInfoRow(string label, string value)
	{
		if (_pageContainer == null) return;
		var hbox = new HBoxContainer();
		hbox.AddThemeConstantOverride("separation", 8);
		_pageContainer.AddChild(hbox);

		var l = new Label { Text = label + ":", CustomMinimumSize = new Vector2(150, 0) };
		l.Modulate = new Color(0.7f, 0.7f, 0.75f);
		hbox.AddChild(l);

		var v = new Label { Text = value, SizeFlagsHorizontal = SizeFlags.ExpandFill, AutowrapMode = TextServer.AutowrapMode.WordSmart };
		hbox.AddChild(v);
	}

	private void AddEmpty(string text)
	{
		if (_pageContainer == null) return;
		var label = new Label
		{
			Text = text,
			HorizontalAlignment = HorizontalAlignment.Center,
			AutowrapMode = TextServer.AutowrapMode.WordSmart,
			Modulate = new Color(0.6f, 0.6f, 0.65f)
		};
		_pageContainer.AddChild(label);
	}

	private void AddError(string text)
	{
		if (_pageContainer == null) return;
		var panel = new PanelContainer();
		var style = new StyleBoxFlat
		{
			BgColor = new Color(0.35f, 0.15f, 0.15f),
			BorderColor = new Color(0.55f, 0.25f, 0.25f),
			BorderWidthLeft = 3,
			ContentMarginLeft = 12, ContentMarginRight = 12, ContentMarginTop = 8, ContentMarginBottom = 8
		};
		panel.AddThemeStyleboxOverride("panel", style);
		_pageContainer.AddChild(panel);

		var label = new Label { Text = "⚠  " + text, AutowrapMode = TextServer.AutowrapMode.WordSmart };
		panel.AddChild(label);
	}

	private void AddCard(string title, string? subtitle, params (string label, Func<Task> action)[] actions)
	{
		if (_pageContainer == null) return;
		var panel = new PanelContainer();
		var style = new StyleBoxFlat
		{
			BgColor = new Color(0.18f, 0.18f, 0.22f),
			BorderColor = new Color(0.28f, 0.28f, 0.34f),
			BorderWidthLeft = 1, BorderWidthRight = 1, BorderWidthTop = 1, BorderWidthBottom = 1,
			ContentMarginLeft = 12, ContentMarginRight = 12, ContentMarginTop = 8, ContentMarginBottom = 8,
			CornerRadiusTopLeft = 4, CornerRadiusTopRight = 4, CornerRadiusBottomLeft = 4, CornerRadiusBottomRight = 4
		};
		panel.AddThemeStyleboxOverride("panel", style);
		_pageContainer.AddChild(panel);

		var hbox = new HBoxContainer();
		hbox.AddThemeConstantOverride("separation", 12);
		panel.AddChild(hbox);

		var texts = new VBoxContainer { SizeFlagsHorizontal = SizeFlags.ExpandFill };
		texts.AddThemeConstantOverride("separation", 2);
		hbox.AddChild(texts);

		var titleLabel = new Label { Text = title };
		titleLabel.AddThemeFontSizeOverride("font_size", 15);
		texts.AddChild(titleLabel);

		if (!string.IsNullOrEmpty(subtitle))
		{
			var subLabel = new Label
			{
				Text = subtitle,
				Modulate = new Color(0.7f, 0.7f, 0.75f),
				AutowrapMode = TextServer.AutowrapMode.WordSmart
			};
			texts.AddChild(subLabel);
		}

		foreach (var (label, action) in actions)
		{
			var btn = new Button { Text = label };
			var captured = action;
			btn.Pressed += async () =>
			{
				try { await captured(); }
				catch (Exception ex) { Toast("Error: " + ex.Message, true); }
			};
			hbox.AddChild(btn);
		}
	}

	private void ShowJsonTree(JsonElement data, int indent = 0)
	{
		if (_pageContainer == null) return;
		if (data.ValueKind == JsonValueKind.Object)
		{
			foreach (var prop in data.EnumerateObject())
			{
				if (prop.Value.ValueKind == JsonValueKind.Object || prop.Value.ValueKind == JsonValueKind.Array)
				{
					var header = new Label { Text = new string(' ', indent * 2) + prop.Name + ":" };
					header.Modulate = new Color(0.75f, 0.75f, 0.85f);
					_pageContainer.AddChild(header);
					ShowJsonTree(prop.Value, indent + 1);
				}
				else
				{
					var label = new Label
					{
						Text = new string(' ', indent * 2) + prop.Name + ": " + prop.Value.ToString(),
						AutowrapMode = TextServer.AutowrapMode.WordSmart
					};
					_pageContainer.AddChild(label);
				}
			}
		}
		else if (data.ValueKind == JsonValueKind.Array)
		{
			int i = 0;
			foreach (var item in data.EnumerateArray())
			{
				var header = new Label { Text = new string(' ', indent * 2) + $"[{i}]" };
				header.Modulate = new Color(0.75f, 0.75f, 0.85f);
				_pageContainer.AddChild(header);
				ShowJsonTree(item, indent + 1);
				i++;
			}
		}
		else
		{
			var label = new Label
			{
				Text = new string(' ', indent * 2) + data.ToString(),
				AutowrapMode = TextServer.AutowrapMode.WordSmart
			};
			_pageContainer.AddChild(label);
		}
	}

	private void AddBackButton()
	{
		if (_pageContainer == null) return;
		var btn = new Button { Text = "←  Volver" };
		btn.Pressed += async () =>
		{
			if (_pageBuilder != null)
			{
				try { await _pageBuilder(); }
				catch (Exception ex) { Toast("Error: " + ex.Message, true); }
			}
		};
		_pageContainer.AddChild(btn);
	}
}

	// =================================================================
	// Helpers de renderizado: convierten JSON en UI real
	// =================================================================

	/// <summary>Renderiza un objeto JSON plano como filas clave/valor.</summary>
	private void ShowJsonAsKeyValue(JsonElement data, int labelWidth = 180)
	{
		if (_pageContainer == null) return;
		if (data.ValueKind != JsonValueKind.Object) { ShowJsonTree(data); return; }

		foreach (var prop in data.EnumerateObject())
		{
			if (prop.Value.ValueKind == JsonValueKind.Object ||
				prop.Value.ValueKind == JsonValueKind.Array)
			{
				AddSectionHeader(prop.Name);
				ShowJsonTree(prop.Value);
				continue;
			}

			string value = prop.Value.ValueKind switch
			{
				JsonValueKind.String => prop.Value.GetString() ?? "",
				JsonValueKind.True => "Sí",
				JsonValueKind.False => "No",
				JsonValueKind.Null => "—",
				_ => prop.Value.ToString()
			};

			var hbox = new HBoxContainer();
			hbox.AddThemeConstantOverride("separation", 8);
			_pageContainer.AddChild(hbox);

			var l = new Label { Text = prop.Name + ":", CustomMinimumSize = new Vector2(labelWidth, 0) };
			l.Modulate = new Color(0.7f, 0.7f, 0.75f);
			hbox.AddChild(l);

			var v = new Label
			{
				Text = value,
				SizeFlagsHorizontal = SizeFlags.ExpandFill,
				AutowrapMode = TextServer.AutowrapMode.WordSmart
			};
			hbox.AddChild(v);
		}
	}

	/// <summary>Renderiza un array JSON como lista vertical con tarjetas.</summary>
	private void ShowJsonAsList(JsonElement data, params string[] titleKeys)
	{
		if (_pageContainer == null) return;
		if (data.ValueKind != JsonValueKind.Array)
		{
			ShowJsonAsKeyValue(data);
			return;
		}

		int count = data.GetArrayLength();
		if (count == 0) { AddEmpty("Sin elementos."); return; }

		int i = 0;
		foreach (var item in data.EnumerateArray())
		{
			string title = null!;
			if (item.ValueKind == JsonValueKind.Object)
			{
				foreach (var key in titleKeys)
				{
					var v = Str(item, key, "");
					if (!string.IsNullOrEmpty(v)) { title = v; break; }
				}
				if (string.IsNullOrEmpty(title))
					title = Str(item, "name", Str(item, "title", $"#{i + 1}"));
			}
			else
			{
				title = item.ToString();
			}

			if (item.ValueKind == JsonValueKind.Object)
			{
				// Recolecta una descripción breve: busca campos comunes
				var parts = new List<string>();
				foreach (var key in new[] { "description", "username", "role", "type", "kind", "status" })
				{
					var v = Str(item, key, "");
					if (!string.IsNullOrEmpty(v)) parts.Add($"{key}: {v}");
				}
				string? subtitle = parts.Count > 0 ? string.Join(" · ", parts) : null;
				AddCard(title, subtitle);
			}
			else
			{
				AddCard(title, null);
			}
			i++;
		}
	}



Main.API.cs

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
			using var response = await _http.SendAsync(request).ConfigureAwait(false);
			var text = await response.Content.ReadAsStringAsync().ConfigureAwait(false);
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
			using var response = await _http.SendAsync(request).ConfigureAwait(false);
			var text = await response.Content.ReadAsStringAsync().ConfigureAwait(false);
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
			using var response = await _http.SendAsync(request).ConfigureAwait(false);
			if (!response.IsSuccessStatusCode)
			{
				var text = await response.Content.ReadAsStringAsync().ConfigureAwait(false);
				return new ApiResult
				{
					Ok = false,
					StatusCode = (int)response.StatusCode,
					Error = string.IsNullOrWhiteSpace(text) ? $"HTTP {(int)response.StatusCode}" : text
				};
			}
			var bytes = await response.Content.ReadAsByteArrayAsync().ConfigureAwait(false);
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
			using var response = await _http.SendAsync(request).ConfigureAwait(false);
			var text = await response.Content.ReadAsStringAsync().ConfigureAwait(false);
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

	private async Task<Texture2D?> DownloadTextureAsync(string url, bool authenticated = true)
	{
		try
		{
			using var request = new HttpRequestMessage(HttpMethod.Get, url);
			if (authenticated && !string.IsNullOrEmpty(Token))
				request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", Token);

			using var response = await _http.SendAsync(request).ConfigureAwait(false);
			if (!response.IsSuccessStatusCode) return null;

			var bytes = await response.Content.ReadAsByteArrayAsync().ConfigureAwait(false);
			if (bytes.Length == 0) return null;

			var image = new Image();
			var ext = url.Split('?')[0].Split('.').LastOrDefault()?.ToLowerInvariant() ?? "";
			Error err = ext switch
			{
				"jpg" or "jpeg" => image.LoadJpgFromBuffer(bytes),
				"webp" => image.LoadWebpFromBuffer(bytes),
				_ => image.LoadPngFromBuffer(bytes)
			};
			if (err != Error.Ok) return null;
			return ImageTexture.CreateFromImage(image);
		}
		catch { return null; }
	}

	private async Task<TextureRect> CreateImageBoxAsync(string? url, int size = 80)
	{
		var rect = new TextureRect
		{
			CustomMinimumSize = new Vector2(size, size),
			ExpandMode = TextureRect.ExpandModeEnum.IgnoreSize,
			StretchMode = TextureRect.StretchModeEnum.KeepAspectCentered
		};

		if (!string.IsNullOrEmpty(url))
		{
			var fullUrl = url.StartsWith("http") ? url : ApiBase.TrimEnd('/') + url;
			var tex = await DownloadTextureAsync(fullUrl, false);
			if (tex != null) rect.Texture = tex;
		}

		return rect;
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

	public Task<ApiResult> RegisterAsync(string username, string password, string email = "", string displayName = "") =>
		PostJsonAsync($"{ApiRoot}/auth/register", new { username, password, email, display_name = displayName }, auth: false);

	public async Task<ApiResult> LoginAsync(string username, string password)
	{
		var result = await PostJsonAsync($"{ApiRoot}/auth/login", new { username, password }, auth: false);
		if (!result.Ok) return result;

		var data = result.Data;
		var token = Str(data, "token");
		if (string.IsNullOrEmpty(token)) token = Str(data, "access_token");
		Token = token;

		if (data.ValueKind == JsonValueKind.Object && data.TryGetProperty("user", out var user))
			User = user.Clone();

		PresenceStatus = Int(data, "presence", 1);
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
			SaveSettings();
			AuthChanged?.Invoke(false);
			return result;
		}
		var data = result.Data;
		if (data.ValueKind == JsonValueKind.Object && data.TryGetProperty("user", out var user))
			User = user.Clone();
		PresenceStatus = Int(data, "presence", 1);
		PresenceChanged?.Invoke(PresenceStatus);
		AuthChanged?.Invoke(true);
		return result;
	}

	public async Task LogoutAsync()
	{
		await EndPresenceAsync();
		if (IsAuthenticated())
			await PostJsonAsync($"{ApiRoot}/auth/logout", new { });

		Token = "";
		User = default;
		SaveSettings();
		PresenceStatus = 0;
		PresenceChanged?.Invoke(0);
		AuthChanged?.Invoke(false);
	}

	public Task<ApiResult> GetMeAsync() => GetAsync($"{ApiRoot}/auth/me");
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
	public Task<ApiResult> SetPresenceAsync(int status, string codes = "") => PutJsonAsync($"{ApiRoot}/presence", new { presence = status, codes });

	public async Task<ApiResult> StartPresenceAsync(string kind, long gameId = 0)
	{
		if (!IsAuthenticated()) return Fail("Not authenticated");
		var path = kind == "game"
			? $"{ApiRoot}/presence/sessions/games/{gameId}/start"
			: $"{ApiRoot}/presence/sessions/studio/start";

		var result = await PostJsonAsync(path, new { });
		if (!result.Ok) return result;

		var data = result.Data;
		var sessionId = Str(data, "session_id");
		_presenceSessions[kind] = sessionId;

		if (data.ValueKind == JsonValueKind.Object &&
			data.TryGetProperty("heartbeat_interval_seconds", out var hb) &&
			hb.TryGetDouble(out var secs))
			HeartbeatInterval = Math.Max(5.0, secs);
		else HeartbeatInterval = HeartbeatFallback;

		PresenceStatus = Int(data, "presence", PresenceStatus);
		_heartbeatTimer.WaitTime = HeartbeatInterval;
		if (!_heartbeatTimer.IsStopped()) _heartbeatTimer.Stop();
		_heartbeatTimer.Start();
		PresenceChanged?.Invoke(PresenceStatus);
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
				if (!r.Ok) NotificationReceived?.Invoke($"Heartbeat failed ({key}): {r.Error}");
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
	public Task<ApiResult> SetGameAssetsAsync(long gameId, object[] assetIds) => PutJsonAsync($"{ApiRoot}/games/{gameId}/assets", new { asset_ids = assetIds });
	public Task<ApiResult> UpdateGameAsync(long gameId, object payload) => PutJsonAsync($"{ApiRoot}/games/{gameId}", payload);

	// STUDIO — endpoints de publicación y desarrollo

	public Task<ApiResult> SaveGameDraftAsync(long gameId, byte[] atpf) =>
		SendBinaryAsync(HttpMethod.Put, $"{ApiRoot}/games/{gameId}/draft", atpf, "application/octet-stream");

	public Task<ApiResult> PublishGameAsync(long gameId, byte[] atpf) =>
		SendBinaryAsync(HttpMethod.Post, $"{ApiRoot}/games/{gameId}/publish", atpf, "application/octet-stream");

	public Task<ApiResult> GetPublishStatusAsync(long gameId) =>
		GetAsync($"{ApiRoot}/games/{gameId}/publish/status");

	public Task<ApiResult> GetGameVersionsAsync(long gameId) =>
		GetAsync($"{ApiRoot}/games/{gameId}/versions");

	public Task<ApiResult> DownloadGameVersionAsync(long gameId, long versionId, string destination) =>
		DownloadAsync($"{ApiRoot}/games/{gameId}/versions/{versionId}/download", destination);

	public Task<ApiResult> DeleteGameAsync(long gameId) => DeleteAsync($"{ApiRoot}/games/{gameId}");
	public Task<ApiResult> DownloadGameAsync(long gameId, string destination) => DownloadAsync($"{ApiRoot}/games/{gameId}/download", destination);
	public Task<ApiResult> JoinGameAsync(long gameId) => PostJsonAsync($"{ApiRoot}/games/{gameId}/join", new { transports = new[] { "enet" } });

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
	public Task<ApiResult> DownloadDevelopmentAssetVersionAsync(long assetId, long versionId, string destination) => DownloadAsync($"{ApiRoot}/assets/{assetId}/versions/{versionId}/download", destination);

	// Servidores internos
	public Task<ApiResult> RegisterGameServerAsync(object payload) => PostJsonAsync($"{ApiRoot}/internal/game-servers/register", payload);
	public Task<ApiResult> HeartbeatGameServerAsync(string serverId, int playerCount) => PutJsonAsync($"{ApiRoot}/internal/game-servers/{Uri.EscapeDataString(serverId)}/heartbeat", new { player_count = playerCount });
	public Task<ApiResult> UnregisterGameServerAsync(string serverId) => DeleteAsync($"{ApiRoot}/internal/game-servers/{Uri.EscapeDataString(serverId)}");
	public Task<ApiResult> RedeemGameJoinTicketAsync(string serverId, string ticket) => PostJsonAsync($"{ApiRoot}/internal/game-servers/{Uri.EscapeDataString(serverId)}/tickets/redeem", new { ticket });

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

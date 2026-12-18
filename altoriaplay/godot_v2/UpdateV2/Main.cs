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

public sealed class ApiResult
{
    public bool Ok { get; init; }
    public int StatusCode { get; init; }
    public JsonElement Root { get; init; }
    public string Error { get; init; } = "";
    public JsonElement Data =>
        Root.ValueKind == JsonValueKind.Object && Root.TryGetProperty("data", out var data)
            ? data : Root;
}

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

    public static (bool ok, byte[] bytes, string error) NormalizeForPublishing(byte[] raw, string fallbackName)
    {
        var decoded = Decode(raw, MaxPlaceBytes);
        if (!decoded.ok) return (false, Array.Empty<byte>(), decoded.error);
        try
        {
            if (decoded.document.ValueKind != JsonValueKind.Object)
                return (false, Array.Empty<byte>(), "El encabezado ATPF debe ser un objeto JSON.");
            var document = new Dictionary<string, object?>();
            foreach (var property in decoded.document.EnumerateObject())
                document[property.Name] = property.Value.Clone();
            var documentName = ReadString(decoded.document, "name", fallbackName);
            if (string.IsNullOrWhiteSpace(documentName)) documentName = fallbackName;
            documentName = LimitUtf8(documentName, 128);
            if (string.IsNullOrWhiteSpace(documentName)) documentName = "AltoriaPlace";
            document["name"] = documentName;
            var engineVersion = ReadString(decoded.document, "engine_version", "altoria-1.0");
            document["engine_version"] = LimitUtf8(string.IsNullOrWhiteSpace(engineVersion) ? "altoria-1.0" : engineVersion, 128);
            var instancesElement = GetProperty(decoded.document, "instances");
            if (instancesElement.ValueKind != JsonValueKind.Array) instancesElement = GetProperty(decoded.document, "objects");
            if (instancesElement.ValueKind != JsonValueKind.Array) instancesElement = GetProperty(decoded.document, "nodes");
            if (instancesElement.ValueKind != JsonValueKind.Undefined && instancesElement.ValueKind != JsonValueKind.Array)
                return (false, Array.Empty<byte>(), "El campo 'instances' debe ser un array JSON.");
            var normalizedInstances = new List<object?>();
            if (instancesElement.ValueKind == JsonValueKind.Array)
            {
                var index = 0;
                foreach (var source in instancesElement.EnumerateArray())
                {
                    index++;
                    if (source.ValueKind != JsonValueKind.Object)
                        return (false, Array.Empty<byte>(), $"La instancia {index} no es un objeto JSON.");
                    var instance = new Dictionary<string, object?>();
                    foreach (var property in source.EnumerateObject())
                        instance[property.Name] = property.Value.Clone();
                    var className = ReadString(source, "class", ReadString(source, "class_name", "Part"));
                    className = LimitUtf8(className, 128);
                    if (string.IsNullOrWhiteSpace(className)) className = "Part";
                    instance["class"] = className;
                    var instanceName = ReadString(source, "name", $"Part{index}");
                    instanceName = LimitUtf8(instanceName, 128);
                    if (string.IsNullOrWhiteSpace(instanceName)) instanceName = $"Part{index}";
                    instance["name"] = instanceName;
                    var properties = GetProperty(source, "properties");
                    if (properties.ValueKind != JsonValueKind.Undefined && properties.ValueKind != JsonValueKind.Object)
                        instance["properties"] = new Dictionary<string, object?>();
                    if (!TryReadMatrix(source, out var matrix)) matrix = BuildTransform(source);
                    instance["transform"] = matrix;
                    normalizedInstances.Add(instance);
                }
            }
            document["instances"] = normalizedInstances;
            var encoded = Encode(document, decoded.tail, MaxPlaceBytes);
            return (true, encoded, "");
        }
        catch (Exception ex)
        {
            return (false, Array.Empty<byte>(), "No se pudo normalizar el ATPF: " + ex.Message);
        }
    }

    public static bool TryReadTransform(JsonElement instance, out Vector3 position, out Vector3 rotationDegrees, out Vector3 scale)
    {
        position = Vector3.Zero; rotationDegrees = Vector3.Zero; scale = Vector3.One;
        var transform = GetProperty(instance, "transform");
        if (transform.ValueKind != JsonValueKind.Array || transform.GetArrayLength() != 16) return false;
        var m = new double[16]; var i = 0;
        foreach (var value in transform.EnumerateArray())
        {
            if (value.ValueKind != JsonValueKind.Number || !value.TryGetDouble(out m[i]) || !double.IsFinite(m[i])) return false;
            i++;
        }
        var x = new Vector3((float)m[0], (float)m[1], (float)m[2]);
        var y = new Vector3((float)m[4], (float)m[5], (float)m[6]);
        var z = new Vector3((float)m[8], (float)m[9], (float)m[10]);
        var sx = x.Length(); var sy = y.Length(); var sz = z.Length();
        if (sx < 0.000001f || sy < 0.000001f || sz < 0.000001f) return false;
        var basis = new Basis(x / sx, y / sy, z / sz);
        var euler = basis.GetEuler();
        position = new Vector3((float)m[12], (float)m[13], (float)m[14]);
        rotationDegrees = euler * (180.0f / Mathf.Pi);
        scale = new Vector3(sx, sy, sz);
        return true;
    }

    private static JsonElement GetProperty(JsonElement element, string name)
    {
        if (element.ValueKind != JsonValueKind.Object) return default;
        foreach (var property in element.EnumerateObject())
            if (string.Equals(property.Name, name, StringComparison.OrdinalIgnoreCase)) return property.Value;
        return default;
    }
    private static string ReadString(JsonElement element, string propertyName, string fallback)
    {
        var value = GetProperty(element, propertyName);
        return value.ValueKind == JsonValueKind.String ? value.GetString() ?? fallback : fallback;
    }
    private static string LimitUtf8(string value, int maxBytes)
    {
        value = (value ?? string.Empty).Trim();
        var builder = new StringBuilder(); var bytes = 0;
        foreach (var rune in value.EnumerateRunes())
        {
            var text = rune.ToString(); var count = Encoding.UTF8.GetByteCount(text);
            if (bytes + count > maxBytes) break;
            builder.Append(text); bytes += count;
        }
        return builder.ToString();
    }
    private static bool TryReadMatrix(JsonElement instance, out double[] matrix)
    {
        matrix = Array.Empty<double>();
        var transform = GetProperty(instance, "transform");
        if (transform.ValueKind != JsonValueKind.Array || transform.GetArrayLength() != 16) return false;
        var values = new double[16]; var i = 0;
        foreach (var value in transform.EnumerateArray())
        {
            if (value.ValueKind != JsonValueKind.Number || !value.TryGetDouble(out values[i]) || !double.IsFinite(values[i])) return false;
            i++;
        }
        matrix = values; return true;
    }
    private static double[] BuildTransform(JsonElement instance)
    {
        var position = ReadVector(instance, "position", Vector3.Zero);
        var rotationDegrees = ReadVector(instance, "rotation", ReadVector(instance, "rotation_degrees", Vector3.Zero));
        var scale = ReadVector(instance, "scale", Vector3.One);
        var radians = rotationDegrees * ((float)Math.PI / 180.0f);
        var basis = Basis.FromEuler(radians);
        var x = basis.X * scale.X; var y = basis.Y * scale.Y; var z = basis.Z * scale.Z;
        return new double[] { x.X, x.Y, x.Z, 0, y.X, y.Y, y.Z, 0, z.X, z.Y, z.Z, 0, position.X, position.Y, position.Z, 1 };
    }
    private static Vector3 ReadVector(JsonElement element, string propertyName, Vector3 fallback)
    {
        var value = GetProperty(element, propertyName);
        if (value.ValueKind == JsonValueKind.Array && value.GetArrayLength() >= 3)
            return new Vector3(ReadFloat(value[0], fallback.X), ReadFloat(value[1], fallback.Y), ReadFloat(value[2], fallback.Z));
        if (value.ValueKind == JsonValueKind.Object)
            return new Vector3(ReadFloat(GetProperty(value, "x"), fallback.X), ReadFloat(GetProperty(value, "y"), fallback.Y), ReadFloat(GetProperty(value, "z"), fallback.Z));
        return fallback;
    }
    private static float ReadFloat(JsonElement value, float fallback)
    {
        if (value.ValueKind == JsonValueKind.Number && value.TryGetSingle(out var number) && float.IsFinite(number)) return number;
        return fallback;
    }
}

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

    private Control? _loginScreen;
    private Control? _mainScreen;
    private VBoxContainer? _pageContainer;
    private Label? _pageTitle;
    private Label? _sidebarUser;
    private PanelContainer? _toastPanel;
    private Label? _toastLabel;
    private Timer? _toastTimer;
    private Func<Task>? _pageBuilder;

    public override void _Ready()
    {
        if (_ready) return; _ready = true;
        _http.Timeout = TimeSpan.FromSeconds(120);
        LoadSettings();
        _heartbeatTimer = new Timer { WaitTime = HeartbeatFallback, OneShot = false, Autostart = false };
        AddChild(_heartbeatTimer);
        _heartbeatTimer.Timeout += OnHeartbeatTimeout;
        BuildShell();
        GetTree().AutoAcceptQuit = false;
        GetTree().Root.CloseRequested += OnCloseRequested;
        if (IsAuthenticated()) _ = TryRestoreSessionAsync(); else ShowLoginScreen();
    }

    public override void _ExitTree()
    {
        if (_heartbeatTimer != null) { _heartbeatTimer.Timeout -= OnHeartbeatTimeout; _heartbeatTimer.Stop(); }
        if (GetTree()?.Root != null) GetTree().Root.CloseRequested -= OnCloseRequested;
        _http.Dispose();
    }

    private void OnCloseRequested() => _ = CloseGracefullyAsync();
    private async Task CloseGracefullyAsync()
    {
        try
        {
            if (_playerTcpClient != null) await LeavePlayerGameAsync();
            if (_presenceSessions.Count > 0) await EndPresenceAsync();
            if (IsAuthenticated()) await LogoutAsync();
        }
        catch { }
        CallDeferred(nameof(QuitGame));
    }
    private void QuitGame() => GetTree().Quit();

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
        username = (username ?? "").Trim(); email = (email ?? "").Trim();
        if (username.Length < 3 || username.Length > 32) { error = "El usuario debe tener entre 3 y 32 caracteres"; return false; }
        foreach (var ch in username)
            if (!(char.IsLetterOrDigit(ch) || ch == '_')) { error = "El usuario solo puede contener letras, números y guiones bajos"; return false; }
        if (string.IsNullOrEmpty(email)) { error = "Email obligatorio para crear la cuenta"; return false; }
        if (!IsValidEmail(email)) { error = "Formato de email inválido (ej: usuario@dominio.com)"; return false; }
        var passBytes = Encoding.UTF8.GetByteCount(password ?? "");
        if (passBytes < 8 || passBytes > 72) { error = "La contraseña debe tener entre 8 y 72 bytes"; return false; }
        return true;
    }

    private static bool IsValidEmail(string email)
    {
        if (string.IsNullOrWhiteSpace(email)) return false;
        if (email.Length > 254) return false;
        var at = email.IndexOf('@');
        if (at <= 0 || at == email.Length - 1) return false;
        if (email.IndexOf('@', at + 1) >= 0) return false;
        var local = email.Substring(0, at); var domain = email.Substring(at + 1);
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
        AddChild(root); root.Visible = false; _mainScreen = root;
        var sidebarPanel = new PanelContainer { CustomMinimumSize = new Vector2(220, 0) };
        var sidebarStyle = new StyleBoxFlat
        {
            BgColor = new Color(0.14f, 0.14f, 0.18f), BorderColor = new Color(0.24f, 0.24f, 0.28f),
            BorderWidthRight = 1, ContentMarginLeft = 12, ContentMarginRight = 12,
            ContentMarginTop = 16, ContentMarginBottom = 16
        };
        sidebarPanel.AddThemeStyleboxOverride("panel", sidebarStyle);
        root.AddChild(sidebarPanel);
        var sidebarVBox = new VBoxContainer();
        sidebarVBox.AddThemeConstantOverride("separation", 4);
        sidebarPanel.AddChild(sidebarVBox);
        _sidebarUser = new Label { Text = "No autenticado", HorizontalAlignment = HorizontalAlignment.Center, AutowrapMode = TextServer.AutowrapMode.WordSmart };
        _sidebarUser.AddThemeFontSizeOverride("font_size", 16);
        sidebarVBox.AddChild(_sidebarUser);
        sidebarVBox.AddChild(new HSeparator());

        AddNavButton(sidebarVBox, "👤  Perfil", "profile", BuildProfilePage);
        AddNavButton(sidebarVBox, "⚙️  Ajustes", "settings", BuildSettingsPage);
        AddNavButton(sidebarVBox, "👥  Amigos", "friends", BuildFriendsPage);
        AddNavButton(sidebarVBox, "🛒  Catálogo", "catalog", BuildCatalogPage);
        AddNavButton(sidebarVBox, "💰  Cartera", "wallet", BuildWalletPage);
        AddNavButton(sidebarVBox, "🎒  Inventario", "inventory", BuildInventoryPage);
        AddNavButton(sidebarVBox, "🎨  Avatar", "avatar", BuildAvatarPage);
        AddNavButton(sidebarVBox, "🎮  Juegos", "games", BuildGamesPage);
        AddNavButton(sidebarVBox, "▶  Player", "player", BuildPlayerPage);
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
            try { await LogoutAsync(); ShowLoginScreen(); Toast("Sesión cerrada."); }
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
            try { await _pageBuilder(); } catch (Exception ex) { Toast("Error: " + ex.Message, true); }
        };
        header.AddChild(refreshBtn);
        contentVBox.AddChild(new HSeparator());
        var scroll = new ScrollContainer
        {
            SizeFlagsHorizontal = SizeFlags.ExpandFill, SizeFlagsVertical = SizeFlags.ExpandFill,
            HorizontalScrollMode = ScrollContainer.ScrollMode.Disabled
        };
        contentVBox.AddChild(scroll);
        _pageContainer = new VBoxContainer { SizeFlagsHorizontal = SizeFlags.ExpandFill };
        _pageContainer.AddThemeConstantOverride("separation", 8);
        scroll.AddChild(_pageContainer);
    }

    private void AddNavButton(VBoxContainer parent, string text, string pageId, Func<Task> builder)
    {
        var btn = new Button { Text = text, Alignment = HorizontalAlignment.Left, SizeFlagsHorizontal = SizeFlags.ExpandFill };
        btn.Pressed += async () => { try { await NavigateTo(pageId, builder); } catch (Exception ex) { Toast("Error: " + ex.Message, true); } };
        parent.AddChild(btn);
    }

    private void BuildToast()
    {
        var margin = new MarginContainer();
        margin.SetAnchorsPreset(LayoutPreset.TopRight);
        margin.OffsetLeft = -420; margin.OffsetRight = -16; margin.OffsetTop = 16; margin.OffsetBottom = 80;
        AddChild(margin);
        _toastPanel = new PanelContainer { Visible = false };
        var style = new StyleBoxFlat
        {
            BgColor = new Color(0.20f, 0.20f, 0.26f), BorderColor = new Color(0.35f, 0.35f, 0.42f),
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
                "profile" => "👤  Perfil",
                "settings" => "⚙️  Ajustes",
                "friends" => "👥  Amigos",
                "catalog" => "🛒  Catálogo",
                "wallet" => "💰  Cartera",
                "inventory" => "🎒  Inventario",
                "avatar" => "🎨  Avatar",
                "games" => "🎮  Juegos",
                "player" => "▶  Player",
                "studio" => "🛠️  Studio",
                "groups" => "🏰  Grupos",
                "chats" => "💬  Chats",
                "forums" => "📰  Foros",
                "presence" => "🟢  Presencia",
                "admin" => "⚙️  Administración",
                _ => pageId
            };
        }
        await builder();
    }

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

    private void ClearPage()
    {
        if (_pageContainer == null) return;
        foreach (Node child in _pageContainer.GetChildren()) child.QueueFree();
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
            Text = text, HorizontalAlignment = HorizontalAlignment.Center,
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
            BgColor = new Color(0.35f, 0.15f, 0.15f), BorderColor = new Color(0.55f, 0.25f, 0.25f),
            BorderWidthLeft = 3, ContentMarginLeft = 12, ContentMarginRight = 12,
            ContentMarginTop = 8, ContentMarginBottom = 8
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
            BgColor = new Color(0.18f, 0.18f, 0.22f), BorderColor = new Color(0.28f, 0.28f, 0.34f),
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
            var subLabel = new Label { Text = subtitle, Modulate = new Color(0.7f, 0.7f, 0.75f), AutowrapMode = TextServer.AutowrapMode.WordSmart };
            texts.AddChild(subLabel);
        }
        foreach (var (label, action) in actions)
        {
            var btn = new Button { Text = label };
            var captured = action;
            btn.Pressed += async () => { try { await captured(); } catch (Exception ex) { Toast("Error: " + ex.Message, true); } };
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
                    var label = new Label { Text = new string(' ', indent * 2) + prop.Name + ": " + prop.Value.ToString(), AutowrapMode = TextServer.AutowrapMode.WordSmart };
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
            var label = new Label { Text = new string(' ', indent * 2) + data.ToString(), AutowrapMode = TextServer.AutowrapMode.WordSmart };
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
                try { await _pageBuilder(); } catch (Exception ex) { Toast("Error: " + ex.Message, true); }
            }
        };
        _pageContainer.AddChild(btn);
    }

    // =====================================================================
    // NUEVO: Página de ajustes con controles reales (no JSON en bruto)
    // =====================================================================
    private async Task BuildSettingsPage()
    {
        ClearPage();
        AddSectionHeader("⚙️ Ajustes de usuario");
        var result = await GetUserSettingsAsync();
        if (!result.Ok) { AddError("No se pudieron cargar los ajustes: " + result.Error); return; }

        JsonElement settings = result.Data;
        if (settings.ValueKind != JsonValueKind.Object)
        {
            AddError("Formato de ajustes inesperado.");
            return;
        }

        foreach (var prop in settings.EnumerateObject())
        {
            string key = prop.Name;
            JsonElement value = prop.Value;
            Control? input = CreateControlForSetting(key, value);
            if (input == null) continue;

            var row = new HBoxContainer();
            row.AddThemeConstantOverride("separation", 8);
            _pageContainer?.AddChild(row);

            var label = new Label { Text = key, CustomMinimumSize = new Vector2(180, 0) };
            label.Modulate = new Color(0.75f, 0.75f, 0.85f);
            row.AddChild(label);

            input.SizeFlagsHorizontal = SizeFlags.ExpandFill;
            row.AddChild(input);
        }
    }

    private Control? CreateControlForSetting(string key, JsonElement value)
    {
        switch (value.ValueKind)
        {
            case JsonValueKind.True:
            case JsonValueKind.False:
                var check = new CheckBox { ButtonPressed = value.GetBoolean() };
                check.Toggled += pressed => _ = PatchSettingAsync(key, pressed);
                return check;

            case JsonValueKind.Number:
                if (value.TryGetInt32(out int intVal))
                {
                    var spin = new SpinBox { MinValue = 0, MaxValue = 1000, Step = 1, Value = intVal };
                    spin.ValueChanged += v => _ = PatchSettingAsync(key, (int)v);
                    return spin;
                }
                else
                {
                    var slider = new HSlider { MinValue = 0, MaxValue = 1, Step = 0.01, Value = value.GetDouble() };
                    slider.ValueChanged += v => _ = PatchSettingAsync(key, v);
                    return slider;
                }

            case JsonValueKind.String:
                var line = new LineEdit { Text = value.GetString() ?? "" };
                line.TextSubmitted += text => _ = PatchSettingAsync(key, text);
                return line;

            default:
                var fallback = new Label { Text = "(valor complejo)", Modulate = new Color(0.6f, 0.6f, 0.6f) };
                return fallback;
        }
    }

    private async Task PatchSettingAsync(string key, object newValue)
    {
        var payload = new Dictionary<string, object> { [key] = newValue };
        var result = await UpdateUserSettingsAsync(payload);
        if (result.Ok) Toast($"Ajuste '{key}' actualizado.");
        else Toast($"Error al actualizar '{key}': {result.Error}", true);
    }

    // =====================================================================
    // NUEVO: Carga del avatar del usuario
    // =====================================================================
    public async Task<JsonElement?> LoadMyAvatarAsync()
    {
        var result = await GetMyAvatarAsync();
        if (!result.Ok)
        {
            Toast("No se pudo cargar el avatar: " + result.Error, true);
            return null;
        }
        return result.Data;
    }

    // =====================================================================
    // NUEVO: Página de Juegos (lista y unión con avatar)
    // =====================================================================
    private async Task BuildGamesPage()
    {
        ClearPage();
        AddSectionHeader("🎮 Juegos disponibles");
        var result = await GetGamesAsync();
        if (!result.Ok) { AddError("No se pudieron cargar los juegos: " + result.Error); return; }

        var arr = FindArray(result.Data, "games", "items");
        if (arr.ValueKind != JsonValueKind.Array || arr.GetArrayLength() == 0)
        {
            AddEmpty("No hay juegos publicados.");
            return;
        }

        foreach (var game in arr.EnumerateArray())
        {
            long id = Long(game, "id", 0);
            string name = Str(game, "name", "Juego " + id);
            string desc = Str(game, "description", "");
            AddCard(name, desc,
                ("Unirse", async () =>
                {
                    Toast($"Entrando a {name}...");
                    var join = await JoinGameAsync(id);
                    if (join.Ok)
                    {
                        // Cargar avatar y montar la escena del jugador
                        await LoadAndSpawnPlayerAsync(id, name);
                    }
                    else Toast("No se pudo unir: " + join.Error, true);
                })
            );
        }
    }

    // =====================================================================
    // NUEVO: Página de Player (unirse directamente a un juego)
    // =====================================================================
    private async Task BuildPlayerPage()
    {
        ClearPage();
        AddSectionHeader("▶ Player");
        AddInfoRow("Estado", "Selecciona un juego para entrar");
        var result = await GetGamesAsync();
        if (!result.Ok) { AddError("No se pudieron cargar los juegos: " + result.Error); return; }
        var arr = FindArray(result.Data, "games", "items");
        if (arr.ValueKind != JsonValueKind.Array || arr.GetArrayLength() == 0)
        {
            AddEmpty("No hay juegos para jugar.");
            return;
        }
        foreach (var game in arr.EnumerateArray())
        {
            long id = Long(game, "id", 0);
            string name = Str(game, "name", "Juego " + id);
            var btn = new Button { Text = "▶ Entrar a " + name };
            btn.Pressed += async () =>
            {
                var join = await JoinGameAsync(id);
                if (join.Ok) await LoadAndSpawnPlayerAsync(id, name);
                else Toast("No se pudo unir: " + join.Error, true);
            };
            _pageContainer?.AddChild(btn);
        }
    }

    // =====================================================================
    // NUEVO: Spawn del jugador con avatar aplicado
    // =====================================================================
    private async Task LoadAndSpawnPlayerAsync(long gameId, string gameName)
    {
        // 1. Cargar datos del avatar desde el backend
        var avatarData = await LoadMyAvatarAsync();

        // 2. Instanciar la escena del jugador (debe existir en res://Player.tscn)
        var playerScene = GD.Load<PackedScene>("res://Player.tscn");
        if (playerScene == null)
        {
            Toast("No se encontró res://Player.tscn", true);
            return;
        }

        var player = playerScene.Instantiate<PlayerAvatar>();
        AddChild(player);

        // 3. Aplicar la apariencia si se obtuvieron datos
        if (avatarData.HasValue)
            player.ApplyAvatarData(avatarData.Value);

        Toast($"Has entrado a {gameName}.");
    }
}
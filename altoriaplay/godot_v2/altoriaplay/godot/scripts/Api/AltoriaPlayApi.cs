using Godot;
using Godot.Collections;
using System.Security.Cryptography;
using System.Text;

namespace AltoriaPlay;

/// <summary>
/// Godot-side API transport and session manager for the AltoriaPlay HTTP API.
/// The backend remains authoritative for permissions, balances, inventory and matchmaking.
/// </summary>
[GlobalClass]
public partial class AltoriaPlayApi : Node
{
    public const string ApiRoot = "/altoriaplay-service";
    private const float DefaultTimeoutSeconds = 45.0f;
    private const int DefaultChunkBytes = 1024 * 1024;

    [Signal] public delegate void AuthenticationChangedEventHandler(bool loggedIn);
    [Signal] public delegate void PresenceChangedEventHandler(int status);
    [Signal] public delegate void NotificationReceivedEventHandler(string message);

    [Export] public string ApiBaseUrl { get; set; } = "http://127.0.0.1:8080";
    [Export] public float RequestTimeoutSeconds { get; set; } = DefaultTimeoutSeconds;

    public string Token { get; private set; } = string.Empty;
    public Dictionary CurrentUser { get; private set; } = new();
    public Dictionary PresenceSessions { get; private set; } = new();
    public int PresenceStatus { get; private set; }
    public bool IsAuthenticated => !string.IsNullOrWhiteSpace(Token);

    private Timer? _presenceTimer;
    private bool _heartbeatBusy;

    public override void _Ready()
    {
        LoadSettings();
        _presenceTimer = new Timer { WaitTime = 15.0, OneShot = false };
        _presenceTimer.Timeout += HeartbeatAllPresenceSessions;
        AddChild(_presenceTimer);
    }

    public override void _Notification(int what)
    {
        if (what == NotificationWMCloseRequest)
            _ = EndAllPresenceSessionsAsync(); // The server expires abandoned leases automatically.
    }

    public void SetApiBaseUrl(string url)
    {
        if (!Uri.TryCreate(url.Trim().TrimEnd('/'), UriKind.Absolute, out var uri) ||
            (uri.Scheme != Uri.UriSchemeHttp && uri.Scheme != Uri.UriSchemeHttps))
        {
            EmitSignal(SignalName.NotificationReceived, "API URL must be an absolute HTTP or HTTPS URL.");
            return;
        }
        ApiBaseUrl = uri.ToString().TrimEnd('/');
        SaveSettings();
    }

    private void LoadSettings()
    {
        var config = new ConfigFile();
        if (config.Load("user://altoriaplay_api.cfg") == Error.Ok)
            ApiBaseUrl = config.GetValue("platform", "api_base", ApiBaseUrl).AsString().TrimEnd('/');
        if (string.IsNullOrWhiteSpace(ApiBaseUrl)) ApiBaseUrl = "http://127.0.0.1:8080";
    }

    private void SaveSettings()
    {
        var config = new ConfigFile();
        config.SetValue("platform", "api_base", ApiBaseUrl);
        // Bearer tokens are intentionally memory-only here; this avoids storing credentials
        // as plaintext in user:// configuration files. Re-authenticate after restarting.
        config.Save("user://altoriaplay_api.cfg");
    }

    public async Task<Dictionary> RequestAsync(
        string method, string path, Variant body = default,
        bool authenticated = true, string contentType = "application/json")
    {
        byte[] bytes = System.Array.Empty<byte>();
        if (body.VariantType != Variant.Type.Nil)
            bytes = Encoding.UTF8.GetBytes(Json.Stringify(body));
        return await SendAsync(method, path, bytes, contentType, authenticated, raw: false);
    }

    public async Task<Dictionary> RequestRawAsync(
        string method, string path, byte[] body,
        string contentType = "application/octet-stream", bool authenticated = true)
    {
        return await SendAsync(method, path, body, contentType, authenticated, raw: true);
    }

    private async Task<Dictionary> SendAsync(
        string method, string path, byte[] body, string contentType,
        bool authenticated, bool raw)
    {
        var normalizedPath = path.StartsWith('/') ? path : "/" + path;
        var url = ApiBaseUrl.TrimEnd('/') + normalizedPath;
        var headers = new List<string> { "Accept: application/json, application/octet-stream, application/atpf" };
        if (authenticated && IsAuthenticated)
            headers.Add("Authorization: Bearer " + Token);
        if (body.Length > 0)
            headers.Add("Content-Type: " + contentType);
        headers.Add("User-Agent: AltoriaPlay-Godot-CSharp/1.0");

        var http = new HTTPRequest { Timeout = Math.Max(5.0f, RequestTimeoutSeconds), BodySizeLimit = -1 };
        AddChild(http);
        var httpMethod = ParseMethod(method);
        Error startError = raw
            ? http.RequestRaw(url, headers.ToArray(), httpMethod, body)
            : http.Request(url, headers.ToArray(), httpMethod, body.Length == 0 ? "" : Encoding.UTF8.GetString(body));

        if (startError != Error.Ok)
        {
            http.QueueFree();
            return Result(false, 0, new Dictionary(), $"HTTP request could not start ({startError}).");
        }

        Variant[] completed;
        try
        {
            completed = await ToSignal(http, HTTPRequest.SignalName.RequestCompleted);
        }
        catch (Exception ex)
        {
            http.QueueFree();
            return Result(false, 0, new Dictionary(), "HTTP request failed: " + ex.Message);
        }
        http.QueueFree();

        var responseCode = completed.Length > 1 ? (int)completed[1].AsInt64() : 0;
        var responseBytes = completed.Length > 3 ? completed[3].AsByteArray() : new PackedByteArray();
        var responseText = responseBytes.GetStringFromUtf8();
        Variant responseData = new Dictionary();
        if (!string.IsNullOrWhiteSpace(responseText))
        {
            var parsed = Json.ParseString(responseText);
            if (parsed.VariantType != Variant.Type.Nil)
                responseData = parsed;
            else
                responseData = responseText;
        }

        var ok = responseCode >= 200 && responseCode < 300;
        var errorMessage = string.Empty;
        if (!ok)
        {
            errorMessage = "HTTP " + responseCode;
            if (responseData.VariantType == Variant.Type.Dictionary)
            {
                var errorData = responseData.AsGodotDictionary();
                if (errorData.ContainsKey("error")) errorMessage = errorData["error"].AsString();
                else if (errorData.ContainsKey("message")) errorMessage = errorData["message"].AsString();
            }
        }

        var result = Result(ok, responseCode, responseData, errorMessage);
        result["raw"] = responseBytes;
        if (completed.Length > 2) result["response_headers"] = completed[2];
        return result;
    }

    private static HTTPClient.Method ParseMethod(string method) => method.Trim().ToUpperInvariant() switch
    {
        "GET" => HTTPClient.Method.Get,
        "POST" => HTTPClient.Method.Post,
        "PUT" => HTTPClient.Method.Put,
        "PATCH" => HTTPClient.Method.Patch,
        "DELETE" => HTTPClient.Method.Delete,
        "HEAD" => HTTPClient.Method.Head,
        "OPTIONS" => HTTPClient.Method.Options,
        _ => throw new ArgumentOutOfRangeException(nameof(method), method, "Unsupported HTTP method")
    };

    private static Dictionary Result(bool ok, int statusCode, Variant data, string error) => new()
    {
        ["ok"] = ok,
        ["status_code"] = statusCode,
        ["data"] = data,
        ["error"] = error
    };

    public static Dictionary UnwrapData(Dictionary response)
    {
        if (!response.ContainsKey("data")) return response;
        var value = response["data"];
        if (value.VariantType == Variant.Type.Dictionary)
        {
            var dictionary = value.AsGodotDictionary();
            if (dictionary.ContainsKey("data") && dictionary["data"].VariantType == Variant.Type.Dictionary)
                return dictionary["data"].AsGodotDictionary();
            return dictionary;
        }
        return new Dictionary { ["value"] = value };
    }

    public static Godot.Collections.Array GetRows(Variant value, params string[] candidateKeys)
    {
        if (value.VariantType == Variant.Type.Array) return value.AsGodotArray();
        if (value.VariantType == Variant.Type.Dictionary)
        {
            var d = value.AsGodotDictionary();
            if (d.ContainsKey("data"))
            {
                var nested = d["data"];
                if (nested.VariantType == Variant.Type.Array) return nested.AsGodotArray();
                if (nested.VariantType == Variant.Type.Dictionary)
                {
                    var nestedDictionary = nested.AsGodotDictionary();
                    foreach (var key in candidateKeys)
                        if (nestedDictionary.ContainsKey(key) && nestedDictionary[key].VariantType == Variant.Type.Array)
                            return nestedDictionary[key].AsGodotArray();
                }
            }
            foreach (var key in candidateKeys)
                if (d.ContainsKey(key) && d[key].VariantType == Variant.Type.Array)
                    return d[key].AsGodotArray();
        }
        return new Godot.Collections.Array();
    }

    public async Task<Dictionary> DownloadToFileAsync(string path, string destination, string accept = "application/octet-stream")
    {
        var result = await RequestAsync("GET", path);
        if (!result["ok"].AsBool()) return result;
        var bytes = result["raw"].AsByteArray();
        using var file = FileAccess.Open(destination, FileAccess.ModeFlags.Write);
        if (file == null)
            return Result(false, 0, new Dictionary(), "Could not open destination file: " + destination);
        file.StoreBuffer(bytes);
        return Result(true, 200, new Dictionary { ["path"] = destination, ["bytes"] = bytes.Length }, string.Empty);
    }

    public void ClearSession()
    {
        Token = string.Empty;
        CurrentUser = new Dictionary();
        PresenceSessions.Clear();
        PresenceStatus = 0;
        _presenceTimer?.Stop();
        EmitSignal(SignalName.PresenceChanged, PresenceStatus);
        EmitSignal(SignalName.AuthenticationChanged, false);
    }

    private static string Segment(string value) => Uri.EscapeDataString(value ?? string.Empty);
    private static string Id(long id) => id.ToString(System.Globalization.CultureInfo.InvariantCulture);

    // Endpoint wrappers are grouped by area in the partial source files.
}

using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;

internal static class Program
{
    private const int MaxFrameBytes = 1024 * 1024;
    private static readonly HttpClient Http = new() { Timeout = TimeSpan.FromSeconds(15) };
    private static readonly ConcurrentDictionary<int, byte> ActiveConnections = new();
    private static SemaphoreSlim _playerSlots = new(256, 256);
    private static string _apiBase = "";
    private static string _serverKey = "";
    private static string _serverId = "";
    private static int _playerCount;
    private static int _nextConnectionId;
    private static int _heartbeatSeconds = 10;

    private sealed record ServerConfig(
        long GameId, int GameVersion, string AdvertiseHost, int Port,
        int MaxPlayers, string BuildVersion, IPAddress BindAddress);

    public static async Task<int> Main()
    {
        using var shutdown = new CancellationTokenSource();
        Console.CancelKeyPress += (_, e) => { e.Cancel = true; shutdown.Cancel(); };

        try
        {
            _apiBase = Environment.GetEnvironmentVariable("ALTORIA_API_URL")?.TrimEnd('/') ?? "http://127.0.0.1:8080";
            _serverKey = Environment.GetEnvironmentVariable("ALTORIAPLAY_GAME_SERVER_KEY") ?? "";
            if (_serverKey.Length < 32)
                throw new InvalidOperationException("ALTORIAPLAY_GAME_SERVER_KEY must contain at least 32 characters.");

            var config = ReadConfig();
            _playerSlots = new SemaphoreSlim(config.MaxPlayers, config.MaxPlayers);
            EnsureControlPlaneTransport(_apiBase);
            await ValidateOptionalPlaceFileAsync();

            var listener = new TcpListener(config.BindAddress, config.Port);
            listener.Start();
            try
            {
                var registration = new
                {
                    game_id = config.GameId,
                    game_version = config.GameVersion,
                    host = config.AdvertiseHost,
                    port = config.Port,
                    transport = "tcp",
                    max_players = config.MaxPlayers,
                    build_version = config.BuildVersion
                };

                using var registered = await CallApiAsync(HttpMethod.Post,
                    "/altoriaplay-service/internal/game-servers/register", registration, shutdown.Token);
                var registerDoc = JsonDocument.Parse(await registered.Content.ReadAsStringAsync(shutdown.Token));
                var registerData = GetData(registerDoc.RootElement);
                _serverId = GetString(registerData, "server_id");
                if (string.IsNullOrWhiteSpace(_serverId))
                    throw new InvalidOperationException("Registration succeeded but the API did not return server_id.");
                var hb = GetInt(registerData, "heartbeat_interval_seconds", 10);
                _heartbeatSeconds = Math.Clamp(hb, 5, 20);

                Console.WriteLine($"AltoriaPlay dedicated TCP server registered: {_serverId}");
                Console.WriteLine($"Game {config.GameId} · version {config.GameVersion} · {config.AdvertiseHost}:{config.Port}");
                Console.WriteLine($"Listening on {config.BindAddress}:{config.Port}. Press Ctrl+C to stop.");

                var heartbeat = HeartbeatLoopAsync(shutdown.Token);
                var acceptLoop = AcceptLoopAsync(listener, config, shutdown.Token);
                await Task.WhenAny(heartbeat, acceptLoop);
                shutdown.Cancel();
                try { await Task.WhenAll(heartbeat, acceptLoop); } catch (OperationCanceledException) { }
            }
            finally
            {
                listener.Stop();
            }

            await UnregisterAsync();
            Console.WriteLine("Dedicated server stopped.");
            return 0;
        }
        catch (OperationCanceledException)
        {
            await UnregisterAsync();
            Console.WriteLine("Shutdown requested.");
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine("Dedicated server error: " + ex.Message);
            await UnregisterAsync();
            return 1;
        }
    }

    private static ServerConfig ReadConfig()
    {
        if (!long.TryParse(Environment.GetEnvironmentVariable("ALTORIAPLAY_GAME_ID"), out var gameId) || gameId <= 0)
            throw new InvalidOperationException("Set ALTORIAPLAY_GAME_ID.");
        if (!int.TryParse(Environment.GetEnvironmentVariable("ALTORIAPLAY_GAME_VERSION"), out var gameVersion) || gameVersion < 0)
            throw new InvalidOperationException("Set ALTORIAPLAY_GAME_VERSION to the latest published version number (0 for legacy games).");

        var host = Environment.GetEnvironmentVariable("ALTORIAPLAY_HOST") ?? "127.0.0.1";
        var bind = Environment.GetEnvironmentVariable("ALTORIAPLAY_BIND") ?? "0.0.0.0";
        var port = ParseInt("ALTORIAPLAY_PORT", 27015, 1, 65535);
        var maxPlayers = ParseInt("ALTORIAPLAY_MAX_PLAYERS", 32, 1, 256);
        var build = Environment.GetEnvironmentVariable("ALTORIAPLAY_BUILD_VERSION") ?? "altoria-csharp-tcp-1";
        if (!IPAddress.TryParse(bind, out var address))
            throw new InvalidOperationException("ALTORIAPLAY_BIND must be an IP address.");
        if (string.IsNullOrWhiteSpace(host)) throw new InvalidOperationException("ALTORIAPLAY_HOST cannot be empty.");
        return new ServerConfig(gameId, gameVersion, host, port, maxPlayers, build, address);
    }

    private static int ParseInt(string key, int fallback, int min, int max)
    {
        if (!int.TryParse(Environment.GetEnvironmentVariable(key), out var value)) value = fallback;
        return Math.Clamp(value, min, max);
    }

    private static void EnsureControlPlaneTransport(string apiBase)
    {
        if (!Uri.TryCreate(apiBase, UriKind.Absolute, out var uri))
            throw new InvalidOperationException("ALTORIA_API_URL must be an absolute URL.");
        var local = uri.Host is "localhost" or "127.0.0.1" or "::1";
        if (uri.Scheme != Uri.UriSchemeHttps && !(uri.Scheme == Uri.UriSchemeHttp && local))
            throw new InvalidOperationException("Use HTTPS for the API control plane. Plain HTTP is allowed only for localhost development.");
    }

    private static async Task ValidateOptionalPlaceFileAsync()
    {
        var path = Environment.GetEnvironmentVariable("ALTORIAPLAY_PLACE");
        if (string.IsNullOrWhiteSpace(path)) return;
        var bytes = await File.ReadAllBytesAsync(path);
        if (bytes.Length < 12 || Encoding.ASCII.GetString(bytes, 0, 4) != "ATPF")
            throw new InvalidDataException("ALTORIAPLAY_PLACE is not a valid ATPF header.");
        var version = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(4, 4));
        var jsonLength = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(8, 4));
        if (version != 1 || jsonLength > bytes.Length - 12)
            throw new InvalidDataException("Unsupported or malformed ATPF file.");
        using var doc = JsonDocument.Parse(bytes.AsMemory(12, (int)jsonLength));
        var count = doc.RootElement.TryGetProperty("instances", out var instances) && instances.ValueKind == JsonValueKind.Array
            ? instances.GetArrayLength() : 0;
        Console.WriteLine($"Loaded ATPF metadata: {Path.GetFileName(path)} · {count} instances.");
        Console.WriteLine("This reference host validates/loads the document metadata; it is not yet a full authoritative physics or Luau simulation engine.");
    }

    private static async Task<HttpResponseMessage> CallApiAsync(HttpMethod method, string path, object? payload, CancellationToken ct)
    {
        using var request = new HttpRequestMessage(method, _apiBase + path);
        request.Headers.Add("X-AltoriaPlay-Server-Key", _serverKey);
        if (payload != null)
            request.Content = new StringContent(JsonSerializer.Serialize(payload), Encoding.UTF8, "application/json");
        var response = await Http.SendAsync(request, ct);
        if (!response.IsSuccessStatusCode)
        {
            var statusCode = response.StatusCode;
            var body = await response.Content.ReadAsStringAsync(ct);
            response.Dispose();
            throw new HttpRequestException($"API {method} {path} failed: {(int)statusCode} {body}");
        }
        return response;
    }

    private static async Task HeartbeatLoopAsync(CancellationToken ct)
    {
        using var timer = new PeriodicTimer(TimeSpan.FromSeconds(_heartbeatSeconds));
        while (await timer.WaitForNextTickAsync(ct))
        {
            try
            {
                using var response = await CallApiAsync(HttpMethod.Put,
                    $"/altoriaplay-service/internal/game-servers/{Uri.EscapeDataString(_serverId)}/heartbeat",
                    new { player_count = Volatile.Read(ref _playerCount) }, ct);
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("Heartbeat failed: " + ex.Message);
            }
        }
    }

    private static async Task AcceptLoopAsync(TcpListener listener, ServerConfig config, CancellationToken ct)
    {
        while (!ct.IsCancellationRequested)
        {
            var client = await listener.AcceptTcpClientAsync(ct);
            client.NoDelay = true;
            var id = Interlocked.Increment(ref _nextConnectionId);
            _ = HandleClientAsync(id, client, config, ct);
        }
    }

    private static async Task HandleClientAsync(int connectionId, TcpClient client, ServerConfig config, CancellationToken ct)
    {
        var admitted = false;
        var slotReserved = false;
        try
        {
            using (client)
            {
                var stream = client.GetStream();
                var frame = await ReadFrameAsync(stream, ct);
                using var request = JsonDocument.Parse(frame);
                var root = request.RootElement;
                if (GetString(root, "type") != "join")
                    throw new InvalidDataException("The first Player frame must be a join request.");

                var ticket = GetString(root, "ticket");
                if (string.IsNullOrWhiteSpace(ticket))
                    throw new InvalidDataException("Join ticket is missing.");

                // Reserve local capacity atomically before redeeming the one-use ticket.
                // The backend also tracks reservations, but the local semaphore prevents
                // concurrent TCP accepts from exceeding this process's configured limit.
                if (!await _playerSlots.WaitAsync(0, ct))
                {
                    await WriteFrameAsync(stream, JsonSerializer.SerializeToUtf8Bytes(new { type = "join_result", accepted = false, error = "Server is full." }), ct);
                    return;
                }
                slotReserved = true;

                using var response = await CallApiAsync(HttpMethod.Post,
                    $"/altoriaplay-service/internal/game-servers/{Uri.EscapeDataString(_serverId)}/tickets/redeem",
                    new { ticket }, ct);
                var responseText = await response.Content.ReadAsStringAsync(ct);
                if (!response.IsSuccessStatusCode)
                {
                    await WriteFrameAsync(stream, JsonSerializer.SerializeToUtf8Bytes(new
                    {
                        type = "join_result", accepted = false,
                        error = $"Backend ticket redemption failed (HTTP {(int)response.StatusCode})."
                    }), ct);
                    return;
                }

                using var responseDoc = JsonDocument.Parse(responseText);
                var data = GetData(responseDoc.RootElement);
                var userId = GetLong(data, "user_id");
                if (userId <= 0)
                {
                    await WriteFrameAsync(stream, JsonSerializer.SerializeToUtf8Bytes(new
                    {
                        type = "join_result", accepted = false, error = "Backend returned no valid user identity."
                    }), ct);
                    return;
                }

                Interlocked.Increment(ref _playerCount);
                admitted = true;
                slotReserved = false; // ownership passes to the admitted connection
                ActiveConnections.TryAdd(connectionId, 0);
                await WriteFrameAsync(stream, JsonSerializer.SerializeToUtf8Bytes(new
                {
                    type = "join_result",
                    accepted = true,
                    user_id = userId,
                    game_id = config.GameId,
                    server_id = _serverId
                }), ct);
                Console.WriteLine($"Player {userId} joined. Active: {Volatile.Read(ref _playerCount)}");

                while (!ct.IsCancellationRequested && client.Connected)
                {
                    byte[] message;
                    try { message = await ReadFrameAsync(stream, ct); }
                    catch (EndOfStreamException) { break; }
                    using var messageDoc = JsonDocument.Parse(message);
                    var kind = GetString(messageDoc.RootElement, "type");
                    if (kind == "leave") break;
                    if (kind == "ping")
                        await WriteFrameAsync(stream, JsonSerializer.SerializeToUtf8Bytes(new { type = "pong" }), ct);
                }

                Console.WriteLine($"Player {userId} left.");
            }
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"Client {connectionId}: {ex.Message}");
            try
            {
                if (client.Connected)
                    await WriteFrameAsync(client.GetStream(),
                        JsonSerializer.SerializeToUtf8Bytes(new { type = "join_result", accepted = false, error = ex.Message }), ct);
            }
            catch { }
        }
        finally
        {
            ActiveConnections.TryRemove(connectionId, out _);
            if (admitted)
            {
                Interlocked.Decrement(ref _playerCount);
                _playerSlots.Release();
            }
            else if (slotReserved)
            {
                _playerSlots.Release();
            }
        }
    }

    private static async Task<byte[]> ReadFrameAsync(NetworkStream stream, CancellationToken ct)
    {
        var header = new byte[4];
        await ReadExactAsync(stream, header, ct);
        var length = BinaryPrimitives.ReadInt32LittleEndian(header);
        if (length <= 0 || length > MaxFrameBytes) throw new InvalidDataException("Invalid TCP frame length.");
        var payload = new byte[length];
        await ReadExactAsync(stream, payload, ct);
        return payload;
    }

    private static async Task WriteFrameAsync(NetworkStream stream, byte[] payload, CancellationToken ct)
    {
        if (payload.Length > MaxFrameBytes) throw new InvalidDataException("TCP frame too large.");
        var header = new byte[4];
        BinaryPrimitives.WriteInt32LittleEndian(header, payload.Length);
        await stream.WriteAsync(header, ct);
        await stream.WriteAsync(payload, ct);
        await stream.FlushAsync(ct);
    }

    private static async Task ReadExactAsync(NetworkStream stream, byte[] buffer, CancellationToken ct)
    {
        var offset = 0;
        while (offset < buffer.Length)
        {
            var read = await stream.ReadAsync(buffer.AsMemory(offset, buffer.Length - offset), ct);
            if (read == 0) throw new EndOfStreamException();
            offset += read;
        }
    }

    private static JsonElement GetData(JsonElement root) =>
        root.ValueKind == JsonValueKind.Object && root.TryGetProperty("data", out var data) ? data : root;

    private static string GetString(JsonElement root, string name, string fallback = "") =>
        root.ValueKind == JsonValueKind.Object && root.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.String
            ? value.GetString() ?? fallback : fallback;

    private static int GetInt(JsonElement root, string name, int fallback) =>
        root.ValueKind == JsonValueKind.Object && root.TryGetProperty(name, out var value) && value.TryGetInt32(out var number)
            ? number : fallback;

    private static long GetLong(JsonElement root, string name, long fallback = 0) =>
        root.ValueKind == JsonValueKind.Object && root.TryGetProperty(name, out var value) && value.TryGetInt64(out var number)
            ? number : fallback;

    private static async Task UnregisterAsync()
    {
        if (string.IsNullOrWhiteSpace(_serverId) || string.IsNullOrWhiteSpace(_serverKey) || string.IsNullOrWhiteSpace(_apiBase)) return;
        try
        {
            using var request = new HttpRequestMessage(HttpMethod.Delete,
                _apiBase + $"/altoriaplay-service/internal/game-servers/{Uri.EscapeDataString(_serverId)}");
            request.Headers.Add("X-AltoriaPlay-Server-Key", _serverKey);
            using var response = await Http.SendAsync(request);
            if (!response.IsSuccessStatusCode)
                Console.Error.WriteLine("Unregister failed: " + (int)response.StatusCode);
        }
        catch (Exception ex) { Console.Error.WriteLine("Unregister failed: " + ex.Message); }
        _serverId = "";
    }
}

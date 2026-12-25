using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using AltoriaPlay;

internal static class Program
{
    private const int MaxFrameBytes = 1024 * 1024;
    private const int MaxUdpDatagramBytes = 60 * 1024;
    private const float MaxPlayerSpeed = 18f;
    private static readonly HttpClient Http = new() { Timeout = TimeSpan.FromSeconds(15) };
    private static readonly ConcurrentDictionary<string, PlayerSession> Sessions = new(StringComparer.Ordinal);
    private static readonly ConcurrentQueue<JsonElement> ServerDataModelActions = new();
    private static readonly object ServerDataModelSync = new();
    private static readonly SemaphoreSlim ServerLuauSemaphore = new(1, 1);
    private static readonly List<JsonObject> ServerPlaceInstances = new();
    private static readonly Dictionary<string, string> ServerPlaceParentById = new(StringComparer.Ordinal);
    private static readonly Dictionary<string, string> ServerPlaceClassById = new(StringComparer.Ordinal);
    private static readonly HashSet<string> ReplicatedServerDataModelObjectIds = new(StringComparer.Ordinal)
    {
        "Workspace", "Players", "ReplicatedStorage", "StarterPlayer", "StarterGui",
        "Lighting", "ReplicatedFirst", "RunService", "Teams", "SoundService",
        "TweenService", "HttpService", "CollectionService"
    };
    private static readonly List<string> ServerScripts = new();
    private static int _serverDataModelActionCount;
    private static SemaphoreSlim _playerSlots = new(256, 256);
    private static string _apiBase = "";
    private static string _serverKey = "";
    private static string _serverId = "";
    private static int _playerCount;
    private static int _nextConnectionId;
    private static int _heartbeatSeconds = 10;
    private static UdpClient? _udpTransport;
    private static bool _luauUnavailableLogged;
    private static Vector3 _spawnPosition = Vector3.Zero;

    private sealed record ServerConfig(
        long GameId, int GameVersion, string AdvertiseHost, int Port,
        int MaxPlayers, string BuildVersion, IPAddress BindAddress, string Transport);

    private sealed class PlayerSession
    {
        public required string Key { get; init; }
        public required long UserId { get; init; }
        public required string Transport { get; init; }
        public string SessionToken { get; init; } = "";
        public string JoinTicketFingerprint { get; init; } = "";
        public TcpClient? TcpClient { get; init; }
        public NetworkStream? Stream { get; init; }
        public IPEndPoint? UdpEndPoint { get; init; }
        public Vector3 Position { get; set; } = Vector3.Zero;
        public DateTime LastSeenUtc { get; set; } = DateTime.UtcNow;
        public DateTime LastMoveUtc { get; set; } = DateTime.UtcNow;
        public long LastClientSequence { get; set; } = -1;
        public SemaphoreSlim SendLock { get; } = new(1, 1);
    }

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
            await LoadPlaceScriptsAsync();

            if (config.Transport == "tcp")
                await RunTcpServerAsync(config, shutdown.Token);
            else
                await RunUdpServerAsync(config, shutdown.Token);

            await RemoveAllPlayersAsync(CancellationToken.None);
            await UnregisterAsync();
            Console.WriteLine("Dedicated server stopped.");
            return 0;
        }
        catch (OperationCanceledException)
        {
            await RemoveAllPlayersAsync(CancellationToken.None);
            await UnregisterAsync();
            Console.WriteLine("Shutdown requested.");
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine("Dedicated server error: " + ex);
            await RemoveAllPlayersAsync(CancellationToken.None);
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
        var transport = (Environment.GetEnvironmentVariable("ALTORIAPLAY_TRANSPORT") ?? "tcp").Trim().ToLowerInvariant();
        var build = Environment.GetEnvironmentVariable("ALTORIAPLAY_BUILD_VERSION") ?? "altoria-godot-datamodel-udp-2";
        if (!IPAddress.TryParse(bind, out var address))
            throw new InvalidOperationException("ALTORIAPLAY_BIND must be an IP address.");
        if (string.IsNullOrWhiteSpace(host)) throw new InvalidOperationException("ALTORIAPLAY_HOST cannot be empty.");
        if (transport is not ("tcp" or "udp"))
            throw new InvalidOperationException("ALTORIAPLAY_TRANSPORT must be tcp or udp.");
        return new ServerConfig(gameId, gameVersion, host, port, maxPlayers, build, address, transport);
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

    private static async Task LoadPlaceScriptsAsync()
    {
        var placePath = Environment.GetEnvironmentVariable("ALTORIAPLAY_PLACE");
        var seenServerScripts = new HashSet<string>(StringComparer.Ordinal);
        var seenPlaceIds = new HashSet<string>(StringComparer.Ordinal);
        var atpfScriptCandidates = new List<(string Id, string ClassName, string Role, string Source)>();
        if (!string.IsNullOrWhiteSpace(placePath))
        {
            var bytes = await File.ReadAllBytesAsync(placePath);
            if (bytes.Length < 12 || Encoding.ASCII.GetString(bytes, 0, 4) != "ATPF")
                throw new InvalidDataException("ALTORIAPLAY_PLACE is not a valid ATPF header.");
            var version = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(4, 4));
            var jsonLength = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(8, 4));
            if (version != 1 || jsonLength > bytes.Length - 12)
                throw new InvalidDataException("Unsupported or malformed ATPF file.");
            using var doc = JsonDocument.Parse(bytes.AsMemory(12, (int)jsonLength));
            if (TryReadVector3(doc.RootElement, "spawn_position", out var configuredSpawn) ||
                TryReadVector3(doc.RootElement, "spawnPosition", out configuredSpawn) ||
                TryReadAtpfSpawnLocation(doc.RootElement, out configuredSpawn))
                _spawnPosition = configuredSpawn;

            var instances = doc.RootElement.TryGetProperty("instances", out var instanceArray) && instanceArray.ValueKind == JsonValueKind.Array
                ? instanceArray : default;
            var count = instances.ValueKind == JsonValueKind.Array ? instances.GetArrayLength() : 0;
            if (instances.ValueKind == JsonValueKind.Array)
            {
                var index = 0;
                foreach (var instance in instances.EnumerateArray())
                {
                    index++;
                    if (instance.ValueKind != JsonValueKind.Object) continue;
                    var originalClass = GetString(instance, "class", GetString(instance, "class_name", GetString(instance, "type", "Part")));
                    var originalName = GetString(instance, "name", "Instance" + index);
                    var resolvedService = ResolveDataModelServiceName(originalClass, originalName);
                    var dataModelClass = resolvedService.Length > 0 ? resolvedService : originalClass;
                    var rawId = GetString(instance, "id");
                    var stableSuffix = string.IsNullOrWhiteSpace(rawId) ? index.ToString(System.Globalization.CultureInfo.InvariantCulture) : rawId;
                    var id = "ATPF:" + stableSuffix;
                    if (!seenPlaceIds.Add(id)) throw new InvalidDataException($"Duplicate ATPF instance id '{stableSuffix}'.");
                    var rawParentId = GetString(instance, "parent_id");
                    var parentId = string.IsNullOrWhiteSpace(rawParentId) ? "" : "ATPF:" + rawParentId;
                    var node = NewDataModelNode(id, originalName, dataModelClass);
                    node["parentId"] = parentId;

                    if (TryReadVector3(instance, "position", out var position))
                        node["position"] = new JsonArray(position.X, position.Y, position.Z);
                    else if (instance.TryGetProperty("transform", out var transform) && transform.ValueKind == JsonValueKind.Array && transform.GetArrayLength() == 16)
                    {
                        var values = transform.EnumerateArray().ToArray();
                        var x = ReadFloat(values[12]); var y = ReadFloat(values[13]); var z = ReadFloat(values[14]);
                        if (float.IsFinite(x) && float.IsFinite(y) && float.IsFinite(z))
                            node["position"] = new JsonArray(x, y, z);
                    }
                    if (TryReadVector3(instance, "rotation", out var rotation))
                        node["rotation"] = new JsonArray(rotation.X, rotation.Y, rotation.Z);

                    if (instance.TryGetProperty("properties", out var properties) && properties.ValueKind == JsonValueKind.Object)
                    {
                        var dataModelProperties = new JsonObject();
                        var attributes = new JsonObject();
                        foreach (var property in properties.EnumerateObject())
                        {
                            if (string.Equals(property.Name, "attributes", StringComparison.OrdinalIgnoreCase) && property.Value.ValueKind == JsonValueKind.Object)
                            {
                                foreach (var attribute in property.Value.EnumerateObject())
                                    attributes[attribute.Name] = JsonNode.Parse(attribute.Value.GetRawText());
                                continue;
                            }
                            var propertyName = NormalizeDataModelPropertyName(property.Name);
                            dataModelProperties[propertyName] = JsonNode.Parse(property.Value.GetRawText());
                        }
                        if (dataModelProperties.Count > 0) node["properties"] = dataModelProperties;
                        if (attributes.Count > 0) node["attributes"] = attributes;
                    }

                    ServerPlaceInstances.Add(node);
                    ServerPlaceParentById[id] = parentId;
                    ServerPlaceClassById[id] = dataModelClass;

                    // The native ATPF format stores scripts as ordinary instances
                    // with source in properties.source. ModuleScripts are retained
                    // in the DataModel but are not entrypoints.
                    if (originalClass.Equals("Script", StringComparison.OrdinalIgnoreCase) ||
                        originalClass.Equals("LocalScript", StringComparison.OrdinalIgnoreCase))
                    {
                        var source = GetString(instance, "source");
                        var scriptProperties = GetProperty(instance, "properties");
                        if (source.Length == 0) source = GetString(scriptProperties, "source", GetString(scriptProperties, "Source"));
                        if (source.Length > 0)
                        {
                            var role = GetString(instance, "context", GetString(instance, "role", ""));
                            if (role.Length == 0)
                                role = GetString(scriptProperties, "context", GetString(scriptProperties, "role", GetString(scriptProperties, "run_context", "")));
                            role = role.Trim().ToLowerInvariant();
                            if (string.IsNullOrWhiteSpace(role)) role = originalClass.Equals("Script", StringComparison.OrdinalIgnoreCase) ? "server" : "client";
                            atpfScriptCandidates.Add((id, originalClass, role, source));
                        }
                    }
                }
            }

            foreach (var placeId in ServerPlaceClassById.Keys)
            {
                if (!IsServerOnlyPlaceInstance(placeId))
                {
                    lock (ServerDataModelSync) ReplicatedServerDataModelObjectIds.Add(placeId);
                }
            }
            foreach (var candidate in atpfScriptCandidates)
            {
                // Distinct ATPF Script instances execute independently even when
                // their source text happens to be identical.
                if (candidate.Role == "server" && IsServerScriptAccessible(candidate.Id))
                {
                    ServerScripts.Add(candidate.Source);
                    seenServerScripts.Add(candidate.Source); // Avoid a second copy from the legacy scripts[] array.
                }
            }

            if (doc.RootElement.TryGetProperty("scripts", out var scripts) && scripts.ValueKind == JsonValueKind.Array)
            {
                foreach (var script in scripts.EnumerateArray())
                {
                    var role = GetString(script, "context", GetString(script, "role", "")).Trim().ToLowerInvariant();
                    var name = GetString(script, "name", "");
                    var source = GetString(script, "source", "");
                    if (source.Length == 0) continue;
                    if (string.IsNullOrWhiteSpace(role))
                        role = name.EndsWith(".client.luau", StringComparison.OrdinalIgnoreCase) ? "client" : "server";
                    if (role == "server" && seenServerScripts.Add(source)) ServerScripts.Add(source);
                }
            }
            Console.WriteLine($"Loaded ATPF DataModel: {Path.GetFileName(placePath)} · {count} instances · {ServerScripts.Count} server Luau scripts.");
        }

        var scriptsDirectory = Environment.GetEnvironmentVariable("ALTORIAPLAY_SERVER_SCRIPTS_DIR");
        if (!string.IsNullOrWhiteSpace(scriptsDirectory) && Directory.Exists(scriptsDirectory))
        {
            foreach (var file in Directory.GetFiles(scriptsDirectory, "*.server.luau", SearchOption.TopDirectoryOnly).OrderBy(p => p, StringComparer.Ordinal))
            {
                var source = await File.ReadAllTextAsync(file);
                if (!string.IsNullOrWhiteSpace(source) && seenServerScripts.Add(source)) ServerScripts.Add(source);
            }
        }
        Console.WriteLine($"Server Luau scripts configured: {ServerScripts.Count}.");
    }

    private static string ResolveDataModelServiceName(string className, string instanceName)
    {
        string[] names = { "Workspace", "Players", "ReplicatedStorage", "ServerStorage", "ServerScriptService",
            "StarterPlayer", "StarterGui", "Lighting", "ReplicatedFirst", "RunService", "Teams",
            "SoundService", "TweenService", "HttpService", "CollectionService" };
        foreach (var name in names)
            if (className.Equals(name, StringComparison.OrdinalIgnoreCase) || instanceName.Equals(name, StringComparison.OrdinalIgnoreCase))
                return name;
        return "";
    }

    private static bool IsServerOnlyPlaceInstance(string id)
    {
        var cursor = id;
        var depth = 0;
        while (!string.IsNullOrWhiteSpace(cursor) && depth++ < 1024)
        {
            if (ServerPlaceClassById.TryGetValue(cursor, out var className) &&
                (className.Equals("ServerStorage", StringComparison.OrdinalIgnoreCase) ||
                 className.Equals("ServerScriptService", StringComparison.OrdinalIgnoreCase)))
                return true;
            if (!ServerPlaceParentById.TryGetValue(cursor, out var parentId)) break;
            cursor = parentId;
        }
        return false;
    }

    private static bool IsServerScriptAccessible(string id)
    {
        var cursor = id;
        var depth = 0;
        var foundRunnableContainer = false;
        while (!string.IsNullOrWhiteSpace(cursor) && depth++ < 1024)
        {
            if (ServerPlaceClassById.TryGetValue(cursor, out var className))
            {
                if (className.Equals("Workspace", StringComparison.OrdinalIgnoreCase) ||
                    className.Equals("ServerScriptService", StringComparison.OrdinalIgnoreCase))
                    foundRunnableContainer = true;
                if (className.Equals("ServerStorage", StringComparison.OrdinalIgnoreCase) ||
                    className.Equals("ReplicatedStorage", StringComparison.OrdinalIgnoreCase) ||
                    className.Equals("StarterPlayer", StringComparison.OrdinalIgnoreCase) ||
                    className.Equals("StarterGui", StringComparison.OrdinalIgnoreCase) ||
                    className.Equals("ReplicatedFirst", StringComparison.OrdinalIgnoreCase))
                    return false;
            }
            if (!ServerPlaceParentById.TryGetValue(cursor, out var parentId)) break;
            cursor = parentId;
        }
        // For older ATPF documents with no explicit parent/service records, keep
        // standalone Script instances runnable; normal hierarchies require a
        // Workspace or ServerScriptService ancestor.
        return foundRunnableContainer || string.IsNullOrWhiteSpace(ServerPlaceParentById.GetValueOrDefault(id));
    }

    private static bool TryReadAtpfSpawnLocation(JsonElement document, out Vector3 spawn)
    {
        spawn = Vector3.Zero;
        if (!document.TryGetProperty("instances", out var instances) || instances.ValueKind != JsonValueKind.Array) return false;
        foreach (var instance in instances.EnumerateArray())
        {
            if (instance.ValueKind != JsonValueKind.Object) continue;
            var className = GetString(instance, "class", GetString(instance, "class_name", ""));
            var name = GetString(instance, "name", "");
            if (!className.Equals("SpawnLocation", StringComparison.OrdinalIgnoreCase) &&
                !name.Equals("SpawnLocation", StringComparison.OrdinalIgnoreCase) &&
                !name.Equals("Spawn", StringComparison.OrdinalIgnoreCase))
                continue;
            if (TryReadVector3(instance, "position", out spawn)) return true;
            if (instance.TryGetProperty("transform", out var transform) && transform.ValueKind == JsonValueKind.Array && transform.GetArrayLength() == 16)
            {
                var values = transform.EnumerateArray().ToArray();
                spawn = new Vector3(ReadFloat(values[12]), ReadFloat(values[13]), ReadFloat(values[14]));
                if (float.IsFinite(spawn.X) && float.IsFinite(spawn.Y) && float.IsFinite(spawn.Z)) return true;
            }
        }
        return false;
    }

    private static string NormalizeDataModelPropertyName(string name)
    {
        if (string.IsNullOrWhiteSpace(name)) return "Property";
        var parts = name.Split(new[] { '_', '-', ' ' }, StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length == 1) return char.ToUpperInvariant(name[0]) + name[1..];
        return string.Concat(parts.Select(part => char.ToUpperInvariant(part[0]) + part[1..]));
    }

    private static async Task RunTcpServerAsync(ServerConfig config, CancellationToken ct)
    {
        var listener = new TcpListener(config.BindAddress, config.Port);
        listener.Start();
        try
        {
            await RegisterServerAsync(config, ct);
            await RunServerScriptsAsync("ServerStart", null, "", default, ct);
            Console.WriteLine($"AltoriaPlay dedicated TCP server registered: {_serverId}");
            Console.WriteLine($"Game {config.GameId} · version {config.GameVersion} · {config.AdvertiseHost}:{config.Port}");
            Console.WriteLine($"Listening on TCP {config.BindAddress}:{config.Port}. Press Ctrl+C to stop.");
            var heartbeat = HeartbeatLoopAsync(ct);
            var acceptLoop = AcceptLoopAsync(listener, config, ct);
            await Task.WhenAny(heartbeat, acceptLoop);
            if (!ct.IsCancellationRequested) throw new InvalidOperationException("TCP server loop stopped unexpectedly.");
            try { await Task.WhenAll(heartbeat, acceptLoop); } catch (OperationCanceledException) { }
        }
        finally
        {
            listener.Stop();
        }
    }

    private static async Task RunUdpServerAsync(ServerConfig config, CancellationToken ct)
    {
        _udpTransport = new UdpClient(config.BindAddress.AddressFamily);
        _udpTransport.Client.Bind(new IPEndPoint(config.BindAddress, config.Port));
        try
        {
            await RegisterServerAsync(config, ct);
            await RunServerScriptsAsync("ServerStart", null, "", default, ct);
            Console.WriteLine($"AltoriaPlay dedicated UDP server registered: {_serverId}");
            Console.WriteLine($"Game {config.GameId} · version {config.GameVersion} · {config.AdvertiseHost}:{config.Port}");
            Console.WriteLine($"Listening on UDP {config.BindAddress}:{config.Port}. Press Ctrl+C to stop.");
            var heartbeat = HeartbeatLoopAsync(ct);
            var receiveLoop = UdpReceiveLoopAsync(config, ct);
            var sweepLoop = UdpStaleSessionLoopAsync(ct);
            await Task.WhenAny(heartbeat, receiveLoop, sweepLoop);
            if (!ct.IsCancellationRequested) throw new InvalidOperationException("UDP server loop stopped unexpectedly.");
            try { await Task.WhenAll(heartbeat, receiveLoop, sweepLoop); } catch (OperationCanceledException) { }
        }
        finally
        {
            _udpTransport.Dispose();
            _udpTransport = null;
        }
    }

    private static async Task RegisterServerAsync(ServerConfig config, CancellationToken ct)
    {
        var registration = new
        {
            game_id = config.GameId,
            game_version = config.GameVersion,
            host = config.AdvertiseHost,
            port = config.Port,
            transport = config.Transport,
            max_players = config.MaxPlayers,
            build_version = config.BuildVersion
        };
        using var registered = await CallApiAsync(HttpMethod.Post,
            "/altoriaplay-service/internal/game-servers/register", registration, ct);
        using var registerDoc = JsonDocument.Parse(await registered.Content.ReadAsStringAsync(ct));
        var registerData = GetData(registerDoc.RootElement);
        _serverId = GetString(registerData, "server_id");
        if (string.IsNullOrWhiteSpace(_serverId))
            throw new InvalidOperationException("Registration succeeded but the API did not return server_id.");
        _heartbeatSeconds = Math.Clamp(GetInt(registerData, "heartbeat_interval_seconds", 10), 5, 20);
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
            catch (Exception ex) when (ex is not OperationCanceledException)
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
            _ = HandleTcpClientAsync(id, client, config, ct);
        }
    }

    private static async Task HandleTcpClientAsync(int connectionId, TcpClient client, ServerConfig config, CancellationToken ct)
    {
        var slotReserved = false;
        PlayerSession? session = null;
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
                if (!await _playerSlots.WaitAsync(0, ct))
                {
                    await WriteFrameAsync(stream, JsonSerializer.SerializeToUtf8Bytes(new { type = "join_result", accepted = false, error = "Server is full." }), ct);
                    return;
                }
                slotReserved = true;

                var userId = await RedeemTicketAsync(ticket, ct);
                if (userId <= 0)
                {
                    await WriteFrameAsync(stream, JsonSerializer.SerializeToUtf8Bytes(new { type = "join_result", accepted = false, error = "Backend returned no valid user identity." }), ct);
                    return;
                }

                session = new PlayerSession
                {
                    Key = "tcp:" + connectionId,
                    UserId = userId,
                    Transport = "tcp",
                    TcpClient = client,
                    Stream = stream,
                    Position = _spawnPosition
                };
                if (!Sessions.TryAdd(session.Key, session))
                    throw new InvalidOperationException("Could not register the TCP player session.");
                Interlocked.Increment(ref _playerCount);
                slotReserved = false;
                await WriteFrameAsync(stream, JsonSerializer.SerializeToUtf8Bytes(new
                {
                    type = "join_result", accepted = true, user_id = userId,
                    game_id = config.GameId, server_id = _serverId, transport = "tcp"
                }), ct);
                Console.WriteLine($"Player {userId} joined over TCP. Active: {Volatile.Read(ref _playerCount)}");
                await ReplayServerDataModelAsync(session, ct);
                await RunPlayerLifecycleAsync("PlayerAdded", session, ct);
                await RunPlayerLifecycleAsync("CharacterAdded", session, ct);
                await SendExistingPlayerStatesAsync(session, ct);
                await BroadcastAsync(new
                {
                    type = "player_state",
                    user_id = session.UserId,
                    position = new[] { session.Position.X, session.Position.Y, session.Position.Z }
                }, session.Key, ct);

                while (!ct.IsCancellationRequested && client.Connected)
                {
                    byte[] message;
                    try { message = await ReadFrameAsync(stream, ct); }
                    catch (EndOfStreamException) { break; }
                    using var messageDoc = JsonDocument.Parse(message);
                    if (!await HandlePlayerMessageAsync(session, messageDoc.RootElement, config, ct)) break;
                }
            }
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested) { }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"TCP client {connectionId}: {ex.Message}");
            try
            {
                if (client.Connected)
                    await WriteFrameAsync(client.GetStream(), JsonSerializer.SerializeToUtf8Bytes(new { type = "join_result", accepted = false, error = ex.Message }), CancellationToken.None);
            }
            catch { }
        }
        finally
        {
            if (session != null) await RemovePlayerSessionAsync(session, CancellationToken.None);
            if (slotReserved) _playerSlots.Release();
        }
    }

    private static async Task UdpReceiveLoopAsync(ServerConfig config, CancellationToken ct)
    {
        var udp = _udpTransport ?? throw new InvalidOperationException("UDP listener is not initialized.");
        while (!ct.IsCancellationRequested)
        {
            var packet = await udp.ReceiveAsync(ct);
            if (packet.Buffer.Length == 0 || packet.Buffer.Length > MaxUdpDatagramBytes) continue;
            try
            {
                using var document = JsonDocument.Parse(packet.Buffer);
                var message = document.RootElement;
                var type = GetString(message, "type");
                var key = "udp:" + packet.RemoteEndPoint;
                if (type == "join")
                    await HandleUdpJoinAsync(key, packet.RemoteEndPoint, message, config, ct);
                else if (Sessions.TryGetValue(key, out var session))
                {
                    var receivedToken = GetString(message, "session_token");
                    if (!FixedTimeTokenEquals(session.SessionToken, receivedToken)) continue;
                    session.LastSeenUtc = DateTime.UtcNow;
                    if (!await HandlePlayerMessageAsync(session, message, config, ct))
                        await RemovePlayerSessionAsync(session, ct);
                }
            }
            catch (JsonException ex)
            {
                Console.Error.WriteLine("Dropped malformed UDP datagram: " + ex.Message);
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested) { break; }
            catch (Exception ex)
            {
                Console.Error.WriteLine("UDP packet handling failed: " + ex.Message);
            }
        }
    }

    private static async Task HandleUdpJoinAsync(string key, IPEndPoint endpoint, JsonElement message, ServerConfig config, CancellationToken ct)
    {
        var udp = _udpTransport;
        if (udp == null) return;
        var ticket = GetString(message, "ticket");
        if (Sessions.TryGetValue(key, out var existing))
        {
            // A retry from the same endpoint may recover a lost join response,
            // but only while presenting the exact original one-use ticket.
            var retryFingerprint = TicketFingerprint(ticket);
            if (ticket.Length == 0 || !FixedTimeTokenEquals(existing.JoinTicketFingerprint, retryFingerprint))
            {
                await SendUdpAsync(udp, endpoint, new { type = "join_result", accepted = false, error = "UDP join retry did not match the original ticket." }, ct);
                return;
            }
            await SendUdpAsync(udp, endpoint, new { type = "join_result", accepted = true, user_id = existing.UserId, game_id = config.GameId, server_id = _serverId, transport = "udp", session_token = existing.SessionToken }, ct);
            return;
        }
        if (string.IsNullOrWhiteSpace(ticket))
        {
            await SendUdpAsync(udp, endpoint, new { type = "join_result", accepted = false, error = "Join ticket is missing." }, ct);
            return;
        }
        if (!await _playerSlots.WaitAsync(0, ct))
        {
            await SendUdpAsync(udp, endpoint, new { type = "join_result", accepted = false, error = "Server is full." }, ct);
            return;
        }

        var slotReserved = true;
        try
        {
            var userId = await RedeemTicketAsync(ticket, ct);
            if (userId <= 0)
            {
                await SendUdpAsync(udp, endpoint, new { type = "join_result", accepted = false, error = "Backend returned no valid user identity." }, ct);
                return;
            }
            var session = new PlayerSession
            {
                Key = key, UserId = userId, Transport = "udp", UdpEndPoint = endpoint,
                SessionToken = Convert.ToHexString(RandomNumberGenerator.GetBytes(24)).ToLowerInvariant(),
                JoinTicketFingerprint = TicketFingerprint(ticket),
                Position = _spawnPosition
            };
            if (!Sessions.TryAdd(key, session))
            {
                await SendUdpAsync(udp, endpoint, new { type = "join_result", accepted = false, error = "A UDP session already exists." }, ct);
                return;
            }
            Interlocked.Increment(ref _playerCount);
            slotReserved = false;
            await SendUdpAsync(udp, endpoint, new { type = "join_result", accepted = true, user_id = userId, game_id = config.GameId, server_id = _serverId, transport = "udp", session_token = session.SessionToken }, ct);
            Console.WriteLine($"Player {userId} joined over UDP from {endpoint}. Active: {Volatile.Read(ref _playerCount)}");
            await ReplayServerDataModelAsync(session, ct);
            await RunPlayerLifecycleAsync("PlayerAdded", session, ct);
            await RunPlayerLifecycleAsync("CharacterAdded", session, ct);
            await SendExistingPlayerStatesAsync(session, ct);
            await BroadcastAsync(new { type = "player_state", user_id = userId, position = new[] { session.Position.X, session.Position.Y, session.Position.Z } }, session.Key, ct);
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested)
        {
            throw;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"UDP join failed for {endpoint}: {ex.Message}");
            try
            {
                await SendUdpAsync(udp, endpoint, new { type = "join_result", accepted = false, error = "The server could not validate the join ticket." }, ct);
            }
            catch (Exception sendError) when (sendError is SocketException or ObjectDisposedException or OperationCanceledException) { }
        }
        finally
        {
            if (slotReserved) _playerSlots.Release();
        }
    }



    private static async Task ReplayServerDataModelAsync(PlayerSession player, CancellationToken ct)
    {
        var journal = ServerDataModelActions.ToArray();
        HashSet<string> replicatedIds;
        lock (ServerDataModelSync)
            replicatedIds = new HashSet<string>(ReplicatedServerDataModelObjectIds, StringComparer.Ordinal);

        // The downloaded ATPF starts from the original place snapshot. Remove
        // any originally-public static objects that server scripts have since
        // destroyed or moved into a private/unreplicated subtree, so late joiners
        // see the current server state rather than resurrecting old build nodes.
        foreach (var placeId in ServerPlaceClassById.Keys)
        {
            if (replicatedIds.Contains(placeId) || IsServerOnlyPlaceInstance(placeId)) continue;
            var className = ServerPlaceClassById.GetValueOrDefault(placeId, "");
            if (ResolveDataModelServiceName(className, "").Length > 0) continue;
            await SendSessionAsync(player, new
            {
                type = "datamodel_action",
                action = JsonSerializer.SerializeToElement(new { op = "destroy", id = placeId })
            }, ct);
        }

        var latestParentAction = new Dictionary<string, int>(StringComparer.Ordinal);
        for (var index = 0; index < journal.Length; index++)
        {
            if (GetString(journal[index], "op") == "parent")
                latestParentAction[GetString(journal[index], "id")] = index;
        }
        for (var index = 0; index < journal.Length; index++)
        {
            var action = journal[index];
            var id = GetString(action, "id");
            if (!replicatedIds.Contains(id)) continue;
            if (GetString(action, "op") == "parent")
            {
                if (!latestParentAction.TryGetValue(id, out var latestIndex) || latestIndex != index ||
                    !replicatedIds.Contains(GetString(action, "parentId"))) continue;
            }
            await SendSessionAsync(player, new { type = "datamodel_action", action }, ct);
        }
    }

    private static async Task SendExistingPlayerStatesAsync(PlayerSession newcomer, CancellationToken ct)
    {
        foreach (var existing in Sessions.Values)
        {
            if (existing.Key == newcomer.Key) continue;
            await SendSessionAsync(newcomer, new
            {
                type = "player_state",
                user_id = existing.UserId,
                position = new[] { existing.Position.X, existing.Position.Y, existing.Position.Z }
            }, ct);
        }
    }

    private static async Task<bool> HandlePlayerMessageAsync(PlayerSession session, JsonElement message, ServerConfig config, CancellationToken ct)
    {
        session.LastSeenUtc = DateTime.UtcNow;
        var kind = GetString(message, "type");
        if (kind == "leave") return false;
        if (kind == "ping")
        {
            await SendSessionAsync(session, new { type = "pong" }, ct);
            return true;
        }
        if (kind == "move")
        {
            var sequence = GetLong(message, "sequence", -1);
            if (sequence >= 0)
            {
                if (sequence <= session.LastClientSequence) return true;
                session.LastClientSequence = sequence;
            }
            if (!TryReadVector3(message, "position", out var requested)) return true;
            var now = DateTime.UtcNow;
            var elapsed = Math.Clamp((float)(now - session.LastMoveUtc).TotalSeconds, 0.01f, 0.25f);
            var maxDistance = MaxPlayerSpeed * elapsed + 0.75f;
            var delta = requested - session.Position;
            if (!float.IsFinite(delta.Length())) return true;
            if (delta.Length() > maxDistance && delta.LengthSquared() > 0)
                requested = session.Position + delta.Normalized() * maxDistance;
            requested.Y = Math.Clamp(requested.Y, -50f, 500f);
            session.Position = requested;
            session.LastMoveUtc = now;
            var position = new[] { requested.X, requested.Y, requested.Z };
            await BroadcastAsync(new
            {
                type = "player_state",
                user_id = session.UserId,
                position
            }, session.Key, ct);
            await SendSessionAsync(session, new
            {
                type = "player_correction",
                user_id = session.UserId,
                position
            }, ct);
            return true;
        }
        if (kind == "remote_fire")
        {
            var name = GetString(message, "name", "RemoteEvent");
            var payload = message.TryGetProperty("payload", out var value) ? value.Clone() : JsonDocument.Parse("null").RootElement.Clone();
            await RunServerScriptsAsync("RemoteEvent", session, name, payload, ct);
            return true;
        }
        return true;
    }

    private static string TicketFingerprint(string ticket) =>
        Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(ticket))).ToLowerInvariant();

    private static async Task<long> RedeemTicketAsync(string ticket, CancellationToken ct)
    {
        using var response = await CallApiAsync(HttpMethod.Post,
            $"/altoriaplay-service/internal/game-servers/{Uri.EscapeDataString(_serverId)}/tickets/redeem",
            new { ticket }, ct);
        using var responseDoc = JsonDocument.Parse(await response.Content.ReadAsStringAsync(ct));
        return GetLong(GetData(responseDoc.RootElement), "user_id");
    }

    private static async Task RunPlayerLifecycleAsync(string eventName, PlayerSession player, CancellationToken ct)
    {
        if (eventName == "PlayerAdded")
            await RunServerScriptsAsync("PlayerAdded", player, "", default, ct);
        else if (eventName == "CharacterAdded")
            await RunServerScriptsAsync("CharacterAdded", player, "", default, ct);
    }

    private static async Task RunServerScriptsAsync(string eventName, PlayerSession? player, string remoteName, JsonElement payload, CancellationToken ct)
    {
        if (ServerScripts.Count == 0) return;
        if (LuauRuntime.ResolveExecutable() == null)
        {
            if (!_luauUnavailableLogged)
            {
                _luauUnavailableLogged = true;
                Console.Error.WriteLine("Server Luau scripts were loaded but not executed: install the official `luau` CLI and set ALTORIAPLAY_LUAU_EXECUTABLE/PATH.");
            }
            return;
        }

        // The script host is process-per-callback. Serialize callbacks so their
        // action journals and lifecycle order cannot race across player sockets.
        await ServerLuauSemaphore.WaitAsync(ct);
        try
        {
            foreach (var source in ServerScripts)
            {
                ct.ThrowIfCancellationRequested();
                var context = BuildServerContextJson(eventName, player, remoteName, payload);
                var result = await LuauRuntime.RunWithContextAsync(source, context, ct);
                if (!string.IsNullOrWhiteSpace(result.Output)) Console.WriteLine(result.Output);
                if (!result.Ok) Console.Error.WriteLine("Server Luau script failed: " + result.Output);
                foreach (var action in result.Actions)
                    await HandleServerLuauActionAsync(action, ct);
            }
        }
        finally
        {
            ServerLuauSemaphore.Release();
        }
    }

    private static string BuildServerContextJson(string eventName, PlayerSession? eventPlayer, string remoteName, JsonElement payload)
    {
        var services = new JsonObject
        {
            ["Workspace"] = NewDataModelNode("Workspace", "Workspace", "Workspace"),
            ["Players"] = NewDataModelNode("Players", "Players", "Players"),
            ["ReplicatedStorage"] = NewDataModelNode("ReplicatedStorage", "ReplicatedStorage", "ReplicatedStorage"),
            ["ServerStorage"] = NewDataModelNode("ServerStorage", "ServerStorage", "ServerStorage"),
            ["ServerScriptService"] = NewDataModelNode("ServerScriptService", "ServerScriptService", "ServerScriptService"),
            ["StarterPlayer"] = NewDataModelNode("StarterPlayer", "StarterPlayer", "StarterPlayer"),
            ["StarterGui"] = NewDataModelNode("StarterGui", "StarterGui", "StarterGui"),
            ["Lighting"] = NewDataModelNode("Lighting", "Lighting", "Lighting"),
            ["ReplicatedFirst"] = NewDataModelNode("ReplicatedFirst", "ReplicatedFirst", "ReplicatedFirst"),
            ["RunService"] = NewDataModelNode("RunService", "RunService", "RunService"),
            ["Teams"] = NewDataModelNode("Teams", "Teams", "Teams"),
            ["SoundService"] = NewDataModelNode("SoundService", "SoundService", "SoundService"),
            ["TweenService"] = NewDataModelNode("TweenService", "TweenService", "TweenService"),
            ["HttpService"] = NewDataModelNode("HttpService", "HttpService", "HttpService"),
            ["CollectionService"] = NewDataModelNode("CollectionService", "CollectionService", "CollectionService")
        };
        var objects = new Dictionary<string, JsonObject>(StringComparer.Ordinal);
        foreach (var service in services)
        {
            if (service.Value is JsonObject node)
                IndexDataModelTree(node, objects);
        }

        // Preserve ATPF parent_id hierarchy and map serialized service instances
        // onto the real DataModel service roots instead of duplicating them.
        var serviceNames = new HashSet<string>(services.Select(pair => pair.Key), StringComparer.OrdinalIgnoreCase);
        var placeNodes = new Dictionary<string, JsonObject>(StringComparer.Ordinal);
        var serviceAliases = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var record in ServerPlaceInstances)
        {
            var id = record["id"]?.GetValue<string>() ?? "";
            var className = record["className"]?.GetValue<string>() ?? "Folder";
            var name = record["name"]?.GetValue<string>() ?? "Instance";
            var serviceName = serviceNames.Contains(className) ? className : (serviceNames.Contains(name) ? name : "");
            if (serviceName.Length > 0)
            {
                serviceAliases[id] = serviceName;
                objects[id] = services[serviceName]!.AsObject();
                continue;
            }
            var copy = (JsonObject)record.DeepClone();
            copy.Remove("parentId");
            placeNodes[id] = copy;
            objects[id] = copy;
        }
        foreach (var entry in placeNodes)
        {
            var parentId = ServerPlaceParentById.TryGetValue(entry.Key, out var storedParentId) ? storedParentId : "";
            if (string.IsNullOrWhiteSpace(parentId)) parentId = "Workspace";
            if (objects.TryGetValue(parentId, out var parent))
            {
                if (parent["children"] is not JsonArray parentChildren) parent["children"] = parentChildren = new JsonArray();
                parentChildren.Add(entry.Value);
            }
            else
            {
                services["Workspace"]!["children"]!.AsArray().Add(entry.Value);
            }
        }
        foreach (var alias in serviceAliases)
            objects[alias.Key] = services[alias.Value]!.AsObject();
        foreach (var root in services.Select(pair => pair.Value).OfType<JsonObject>())
            IndexDataModelTree(root, objects);
        foreach (var alias in serviceAliases)
            objects[alias.Key] = services[alias.Value]!.AsObject();

        // The server Lua host is a short-lived process per callback. Rebuild its
        // DataModel from the persisted action journal so Instances, ModuleScripts,
        // attributes and RemoteEvents survive subsequent lifecycle callbacks.
        foreach (var action in ServerDataModelActions.ToArray())
            ApplyStoredDataModelAction(action, objects);

        if (!string.IsNullOrWhiteSpace(remoteName) &&
            FindDataModelChild(services["ReplicatedStorage"]!.AsObject(), remoteName) == null)
        {
            var remote = NewDataModelNode("RemoteEvent:" + remoteName, remoteName, "RemoteEvent");
            services["ReplicatedStorage"]!["children"]!.AsArray().Add(remote);
            objects["RemoteEvent:" + remoteName] = remote;
        }

        var players = new JsonArray();
        foreach (var session in Sessions.Values)
            players.Add(JsonSerializer.SerializeToNode(CreatePlayerDescriptor(session)));
        object? eventPlayerDescriptor = eventPlayer == null ? null : CreatePlayerDescriptor(eventPlayer);
        var snapshot = new JsonObject
        {
            ["role"] = "server",
            ["eventName"] = eventName,
            ["eventData"] = new JsonObject
            {
                ["player"] = eventPlayerDescriptor == null ? null : JsonSerializer.SerializeToNode(eventPlayerDescriptor),
                ["name"] = remoteName,
                ["payload"] = payload.ValueKind == JsonValueKind.Undefined ? null : JsonNode.Parse(payload.GetRawText())
            },
            ["services"] = services,
            ["players"] = players,
            ["localPlayerId"] = null,
            ["actionPrefix"] = "server_" + Guid.NewGuid().ToString("N")
        };
        return snapshot.ToJsonString();
    }

    private static JsonObject NewDataModelNode(string id, string name, string className) => new()
    {
        ["id"] = id,
        ["name"] = name,
        ["className"] = className,
        ["children"] = new JsonArray()
    };

    private static void IndexDataModelTree(JsonObject node, Dictionary<string, JsonObject> objects)
    {
        var id = node["id"]?.GetValue<string>();
        if (!string.IsNullOrWhiteSpace(id)) objects[id] = node;
        if (node["children"] is JsonArray children)
        {
            foreach (var child in children.OfType<JsonObject>())
                IndexDataModelTree(child, objects);
        }
    }

    private static JsonObject? FindDataModelChild(JsonObject parent, string name)
    {
        if (parent["children"] is not JsonArray children) return null;
        foreach (var child in children)
        {
            if (child is JsonObject item && string.Equals(item["name"]?.GetValue<string>(), name, StringComparison.Ordinal))
                return item;
        }
        return null;
    }

    private static void ApplyStoredDataModelAction(JsonElement action, Dictionary<string, JsonObject> objects)
    {
        var op = GetString(action, "op");
        var id = GetString(action, "id");
        if (op == "create" && !string.IsNullOrWhiteSpace(id))
        {
            var className = GetString(action, "className", "Folder");
            objects[id] = NewDataModelNode(id, className, className);
            return;
        }
        if (string.IsNullOrWhiteSpace(id) || !objects.TryGetValue(id, out var target)) return;

        if (op == "set" && action.TryGetProperty("value", out var value))
        {
            var property = GetString(action, "property");
            if (property == "Name")
            {
                target["name"] = value.ValueKind == JsonValueKind.String ? value.GetString() : value.ToString();
            }
            else if (property is "Position" or "Rotation" or "RotationDegrees" or "CFrame")
            {
                JsonElement coordinate = value;
                if (property == "CFrame")
                {
                    if (value.ValueKind != JsonValueKind.Object || !value.TryGetProperty("Position", out coordinate))
                        return;
                }
                if (TryReadVector3Value(coordinate, out var vector))
                {
                    var key = property is "Position" or "CFrame" ? "position" : "rotation";
                    target[key] = new JsonArray(vector.X, vector.Y, vector.Z);
                }
            }
            else
            {
                target[property] = JsonNode.Parse(value.GetRawText());
            }
        }
        else if (op == "set_attribute" && action.TryGetProperty("value", out var attributeValue))
        {
            var attributes = target["attributes"] as JsonObject;
            if (attributes == null) target["attributes"] = attributes = new JsonObject();
            attributes[GetString(action, "name", "Attribute")] = JsonNode.Parse(attributeValue.GetRawText());
        }
        else if (op == "parent")
        {
            var parentId = GetString(action, "parentId");
            foreach (var candidate in objects.Values)
            {
                if (candidate["children"] is not JsonArray siblings) continue;
                for (var index = siblings.Count - 1; index >= 0; index--)
                {
                    if (siblings[index] is JsonObject child && string.Equals(child["id"]?.GetValue<string>(), id, StringComparison.Ordinal))
                        siblings.RemoveAt(index);
                }
            }
            if (parentId.Length == 0) return; // Parent=nil detaches but keeps the Instance addressable.
            if (!objects.TryGetValue(parentId, out var parent)) return;
            if (parent["children"] is not JsonArray children) parent["children"] = children = new JsonArray();
            children.Add(target);
        }
        else if (op == "destroy")
        {
            foreach (var candidate in objects.Values)
            {
                if (candidate["children"] is not JsonArray siblings) continue;
                for (var index = siblings.Count - 1; index >= 0; index--)
                {
                    if (siblings[index] is JsonObject child && string.Equals(child["id"]?.GetValue<string>(), id, StringComparison.Ordinal))
                        siblings.RemoveAt(index);
                }
            }
            RemoveDataModelObjectTree(target, objects);
        }
    }

    private static void RemoveDataModelObjectTree(JsonObject node, Dictionary<string, JsonObject> objects)
    {
        if (node["children"] is JsonArray children)
        {
            foreach (var child in children.OfType<JsonObject>().ToArray())
                RemoveDataModelObjectTree(child, objects);
        }
        var id = node["id"]?.GetValue<string>();
        if (!string.IsNullOrWhiteSpace(id)) objects.Remove(id);
    }

    private static bool TryReadVector3Value(JsonElement value, out Vector3 vector)
    {
        vector = Vector3.Zero;
        if (value.ValueKind == JsonValueKind.Array && value.GetArrayLength() >= 3)
        {
            vector = new Vector3(ReadFloat(value[0]), ReadFloat(value[1]), ReadFloat(value[2]));
            return float.IsFinite(vector.X) && float.IsFinite(vector.Y) && float.IsFinite(vector.Z);
        }
        if (value.ValueKind == JsonValueKind.Object)
        {
            var x = value.TryGetProperty("x", out var lowerX) ? lowerX : GetProperty(value, "X");
            var y = value.TryGetProperty("y", out var lowerY) ? lowerY : GetProperty(value, "Y");
            var z = value.TryGetProperty("z", out var lowerZ) ? lowerZ : GetProperty(value, "Z");
            vector = new Vector3(ReadFloat(x), ReadFloat(y), ReadFloat(z));
            return float.IsFinite(vector.X) && float.IsFinite(vector.Y) && float.IsFinite(vector.Z);
        }
        return false;
    }

    private static object CreatePlayerDescriptor(PlayerSession player) => new
    {
        id = "Player:" + player.UserId,
        name = "Player_" + player.UserId,
        className = "Player",
        userId = player.UserId,
        displayName = "Player " + player.UserId,
        isLocalPlayer = false,
        character = new
        {
            id = "Character:" + player.UserId,
            name = "Character",
            className = "Model",
            children = new[] { new { id = "Humanoid:" + player.UserId, name = "Humanoid", className = "Humanoid", Health = 100, MaxHealth = 100, WalkSpeed = 16, JumpPower = 50, children = Array.Empty<object>() } },
            position = new[] { player.Position.X, player.Position.Y, player.Position.Z }
        }
    };

    private static async Task HandleServerLuauActionAsync(JsonElement action, CancellationToken ct)
    {
        var op = GetString(action, "op");
        if (op == "remote_broadcast")
        {
            var name = GetString(action, "name", "RemoteEvent");
            var payload = action.TryGetProperty("payload", out var data) ? data.Clone() : JsonDocument.Parse("null").RootElement.Clone();
            var targetUserId = GetLong(action, "userId");
            var packet = new { type = "remote_event", name, payload, user_id = 0L };
            if (targetUserId > 0)
            {
                var target = Sessions.Values.FirstOrDefault(p => p.UserId == targetUserId);
                if (target != null) await SendSessionAsync(target, packet, ct);
            }
            else
            {
                await BroadcastAsync(packet, null, ct);
            }
            return;
        }
        if (op is "create" or "set" or "parent" or "set_attribute" or "destroy")
        {
            var snapshot = action.Clone();
            ServerDataModelActions.Enqueue(snapshot);
            var count = Interlocked.Increment(ref _serverDataModelActionCount);
            while (count > 8192 && ServerDataModelActions.TryDequeue(out _))
                count = Interlocked.Decrement(ref _serverDataModelActionCount);

            // Keep ServerStorage and ServerScriptService private. New objects are
            // journaled immediately but only replicated once parented beneath a
            // client-visible service or an already replicated object.
            var actionId = GetString(snapshot, "id");
            var shouldReplicate = false;
            if (op == "parent")
            {
                var parentId = GetString(snapshot, "parentId");
                bool wasReplicated;
                bool newlyReplicated = false;
                lock (ServerDataModelSync)
                {
                    shouldReplicate = ReplicatedServerDataModelObjectIds.Contains(parentId);
                    wasReplicated = ReplicatedServerDataModelObjectIds.Contains(actionId);
                    if (shouldReplicate && !string.IsNullOrWhiteSpace(actionId))
                        newlyReplicated = ReplicatedServerDataModelObjectIds.Add(actionId);
                }
                if (shouldReplicate && newlyReplicated)
                {
                    foreach (var pending in ServerDataModelActions.ToArray())
                    {
                        if (GetString(pending, "id") == actionId && GetString(pending, "op") != "parent")
                            await BroadcastAsync(new { type = "datamodel_action", action = pending }, null, ct);
                    }
                }
                else if (!shouldReplicate && wasReplicated)
                {
                    // Moving a formerly replicated object into a server-only
                    // container removes it (and its descendants) on clients.
                    var remove = JsonSerializer.SerializeToElement(new { op = "destroy", id = actionId });
                    await BroadcastAsync(new { type = "datamodel_action", action = remove }, null, ct);
                    RemoveReplicatedSubtree(actionId);
                }
            }
            else if (op == "create")
            {
                shouldReplicate = false; // Parent assignment determines visibility.
            }
            else
            {
                lock (ServerDataModelSync)
                    shouldReplicate = ReplicatedServerDataModelObjectIds.Contains(actionId);
            }

            if (shouldReplicate)
            {
                await BroadcastAsync(new { type = "datamodel_action", action = snapshot }, null, ct);
                if (op == "parent")
                    await ReplicateServerDataModelDescendantsAsync(actionId, ct);
                else if (op == "destroy" && !string.IsNullOrWhiteSpace(actionId))
                    RemoveReplicatedSubtree(actionId);
            }
        }
    }

    private static async Task ReplicateServerDataModelDescendantsAsync(string parentId, CancellationToken ct)
    {
        var journal = ServerDataModelActions.ToArray();
        var latestParentAction = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
        foreach (var action in journal)
        {
            if (GetString(action, "op") == "parent")
                latestParentAction[GetString(action, "id")] = action;
        }

        foreach (var entry in latestParentAction)
        {
            if (GetString(entry.Value, "parentId") != parentId) continue;
            bool added;
            lock (ServerDataModelSync)
                added = ReplicatedServerDataModelObjectIds.Add(entry.Key);
            if (!added) continue;

            foreach (var pending in journal)
            {
                if (GetString(pending, "id") == entry.Key && GetString(pending, "op") != "parent")
                    await BroadcastAsync(new { type = "datamodel_action", action = pending }, null, ct);
            }
            await BroadcastAsync(new { type = "datamodel_action", action = entry.Value }, null, ct);
            await ReplicateServerDataModelDescendantsAsync(entry.Key, ct);
        }
    }

    private static void RemoveReplicatedSubtree(string rootId)
    {
        var parentByChild = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var action in ServerDataModelActions)
        {
            if (GetString(action, "op") == "parent")
                parentByChild[GetString(action, "id")] = GetString(action, "parentId");
        }
        var pending = new Stack<string>();
        pending.Push(rootId);
        lock (ServerDataModelSync)
        {
            while (pending.Count > 0)
            {
                var current = pending.Pop();
                if (!ReplicatedServerDataModelObjectIds.Remove(current)) continue;
                foreach (var pair in parentByChild)
                    if (pair.Value == current) pending.Push(pair.Key);
            }
        }
    }

    private static async Task BroadcastAsync(object message, string? excludeKey, CancellationToken ct)
    {
        foreach (var player in Sessions.Values)
        {
            if (excludeKey != null && player.Key == excludeKey) continue;
            try { await SendSessionAsync(player, message, ct); }
            catch (Exception ex) when (ex is IOException or SocketException or ObjectDisposedException)
            {
                Console.Error.WriteLine($"Could not send game state to {player.Key}: {ex.Message}");
            }
        }
    }

    private static async Task SendSessionAsync(PlayerSession session, object message, CancellationToken ct)
    {
        var bytes = JsonSerializer.SerializeToUtf8Bytes(message);
        if (session.Transport == "udp")
        {
            var udp = _udpTransport;
            if (udp == null || session.UdpEndPoint == null) return;
            using var messageDocument = JsonDocument.Parse(bytes);
            var messageFields = new Dictionary<string, object?>();
            foreach (var property in messageDocument.RootElement.EnumerateObject()) messageFields[property.Name] = property.Value.Clone();
            messageFields["session_token"] = session.SessionToken;
            var authenticatedBytes = JsonSerializer.SerializeToUtf8Bytes(messageFields);
            if (authenticatedBytes.Length > MaxUdpDatagramBytes) throw new InvalidDataException("UDP datagram exceeds the 60 KiB application limit.");
            await udp.SendAsync(authenticatedBytes, session.UdpEndPoint, ct);
            return;
        }
        if (session.Stream == null) return;
        await session.SendLock.WaitAsync(ct);
        try { await WriteFrameAsync(session.Stream, bytes, ct); }
        finally { session.SendLock.Release(); }
    }

    private static async Task SendUdpAsync(UdpClient udp, IPEndPoint endpoint, object message, CancellationToken ct)
    {
        var bytes = JsonSerializer.SerializeToUtf8Bytes(message);
        if (bytes.Length > MaxUdpDatagramBytes) throw new InvalidDataException("UDP datagram exceeds the 60 KiB application limit.");
        await udp.SendAsync(bytes, endpoint, ct);
    }

    private static bool FixedTimeTokenEquals(string expected, string actual)
    {
        if (expected.Length == 0 || actual.Length != expected.Length) return false;
        return CryptographicOperations.FixedTimeEquals(Encoding.ASCII.GetBytes(expected), Encoding.ASCII.GetBytes(actual));
    }

    private static async Task UdpStaleSessionLoopAsync(CancellationToken ct)
    {
        using var timer = new PeriodicTimer(TimeSpan.FromSeconds(5));
        while (await timer.WaitForNextTickAsync(ct))
        {
            var cutoff = DateTime.UtcNow - TimeSpan.FromSeconds(30);
            foreach (var session in Sessions.Values)
            {
                if (session.Transport == "udp" && session.LastSeenUtc < cutoff)
                    await RemovePlayerSessionAsync(session, ct);
            }
        }
    }

    private static async Task RemovePlayerSessionAsync(PlayerSession session, CancellationToken ct)
    {
        if (!Sessions.TryRemove(session.Key, out _)) return;
        try
        {
            await RunServerScriptsAsync("CharacterRemoving", session, "", default, ct);
            await RunServerScriptsAsync("PlayerRemoving", session, "", default, ct);
            await BroadcastAsync(new { type = "player_left", user_id = session.UserId }, session.Key, ct);
        }
        catch (Exception ex) when (ex is not OperationCanceledException)
        {
            Console.Error.WriteLine("PlayerRemoving script failed: " + ex.Message);
        }
        Interlocked.Decrement(ref _playerCount);
        _playerSlots.Release();
        Console.WriteLine($"Player {session.UserId} left. Active: {Volatile.Read(ref _playerCount)}");
    }

    private static async Task RemoveAllPlayersAsync(CancellationToken ct)
    {
        foreach (var session in Sessions.Values)
            await RemovePlayerSessionAsync(session, ct);
    }

    private static bool TryReadVector3(JsonElement root, string propertyName, out Vector3 value)
    {
        value = Vector3.Zero;
        if (root.ValueKind != JsonValueKind.Object || !root.TryGetProperty(propertyName, out var coordinate)) return false;
        if (coordinate.ValueKind == JsonValueKind.Array && coordinate.GetArrayLength() >= 3)
        {
            value = new Vector3(ReadFloat(coordinate[0]), ReadFloat(coordinate[1]), ReadFloat(coordinate[2]));
            return float.IsFinite(value.X) && float.IsFinite(value.Y) && float.IsFinite(value.Z);
        }
        if (coordinate.ValueKind == JsonValueKind.Object)
        {
            value = new Vector3(ReadFloat(GetProperty(coordinate, "x")), ReadFloat(GetProperty(coordinate, "y")), ReadFloat(GetProperty(coordinate, "z")));
            return float.IsFinite(value.X) && float.IsFinite(value.Y) && float.IsFinite(value.Z);
        }
        return false;
    }

    private static float ReadFloat(JsonElement value) => value.ValueKind == JsonValueKind.Number && value.TryGetSingle(out var number) ? number : float.NaN;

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

    private static JsonElement GetProperty(JsonElement root, string name) =>
        root.ValueKind == JsonValueKind.Object && root.TryGetProperty(name, out var value) ? value : default;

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

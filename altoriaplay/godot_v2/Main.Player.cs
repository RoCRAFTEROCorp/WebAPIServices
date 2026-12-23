#nullable enable
using Godot;
using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using AltoriaPlay.Formats;

namespace AltoriaPlay;

public partial class Main
{
    private TcpClient? _playerTcpClient;
    private NetworkStream? _playerNetworkStream;
    private UdpClient? _playerUdpClient;
    private CancellationTokenSource? _playerReceiveCancellation;
    private Task? _playerReceiveTask;
    private readonly SemaphoreSlim _playerSendLock = new(1, 1);
    private string _playerTransport = "";
    private string _playerSessionToken = "";
    private long _activePlayerGameId;
    private long _activePlayerUserId;
    private long _playerMoveSequence;
    private double _playerMoveAccumulator;
    private double _playerPingAccumulator;
    private string _activePlayerGameName = "";
    private Node3D? _playerWorldRoot;
    private Camera3D? _playerCamera;
    private AltoriaDataModel? _playerDataModel;
    private AltoriaPlayer? _localPlayerNode;
    private CoreGuiRuntime? _playerCoreGui;
    private Button? _playerLeaveButton;
    private Label? _playerConnectionStatus;
    private JsonElement _activePlayerBuildDocument;
    private byte[] _activePlayerBuildBytes = Array.Empty<byte>();
    private readonly List<(string Name, string Source)> _activeClientScripts = new();
    private readonly SemaphoreSlim _playerLuauSemaphore = new(1, 1);
    private readonly Dictionary<long, AltoriaPlayer> _remotePlayerNodes = new();

    private bool IsPlayerGameConnected =>
        (_playerTransport == "tcp" && _playerTcpClient?.Connected == true) ||
        (_playerTransport == "udp" && _playerUdpClient != null);

    private async Task BuildPlayerPage()
    {
        ClearPage();
        AddSectionHeader("▶ AltoriaPlay Player");
        if (!IsAuthenticated()) { AddError("Inicia sesión para descubrir y jugar."); return; }
        if (_pageContainer == null) return;

        _playerConnectionStatus = new Label
        {
            Text = IsPlayerGameConnected
                ? $"Conectado a {_activePlayerGameName} (ID {_activePlayerGameId}) · {_playerTransport.ToUpperInvariant()}"
                : "Sin juego activo",
            AutowrapMode = TextServer.AutowrapMode.WordSmart
        };
        _pageContainer.AddChild(_playerConnectionStatus);

        var actions = new HBoxContainer();
        _pageContainer.AddChild(actions);
        var refresh = new Button { Text = "Actualizar juegos" };
        refresh.Pressed += async () => await BuildPlayerPage();
        actions.AddChild(refresh);
        _playerLeaveButton = new Button { Text = "Salir del juego", Disabled = !IsPlayerGameConnected };
        _playerLeaveButton.Pressed += async () => await LeavePlayerGameAsync();
        actions.AddChild(_playerLeaveButton);
        var resetCamera = new Button { Text = "Centrar cámara" };
        resetCamera.Pressed += ResetPlayerCamera;
        actions.AddChild(resetCamera);

        var viewportContainer = CreateStudio3DViewport(
            "AltoriaPlayer", out var viewport, out var worldRoot, out var camera, new Vector3(7, 5, 9));
        viewportContainer.CustomMinimumSize = new Vector2(700, 420);
        _playerWorldRoot = worldRoot;
        _playerCamera = camera;
        _playerDataModel = viewport.GetChild(0) as AltoriaDataModel;
        _localPlayerNode = null;
        _remotePlayerNodes.Clear();
        if (_playerDataModel != null) BindPlayerDataModel(_playerDataModel);
        _pageContainer.AddChild(viewportContainer);

        var playerHelp = new Label
        {
            Text = "Controles del personaje: W/A/S/D para moverte, ESPACIO para saltar. La cámara sigue al avatar. El servidor valida y replica la posición.",
            AutowrapMode = TextServer.AutowrapMode.WordSmart
        };
        _pageContainer.AddChild(playerHelp);

        _playerCoreGui = new CoreGuiRuntime();
        viewport.AddChild(_playerCoreGui);
        _playerCoreGui.CommandSubmitted += command =>
        {
            var trimmed = command.Trim();
            if (string.Equals(trimmed, "help", StringComparison.OrdinalIgnoreCase))
                _playerCoreGui?.WriteLine("Comandos: help, status, clear. Los scripts Luau se cargan desde el ATPF; la consola no evalúa texto arbitrario.");
            else if (string.Equals(trimmed, "status", StringComparison.OrdinalIgnoreCase))
                _playerCoreGui?.WriteLine(IsPlayerGameConnected ? $"Conectado por {_playerTransport.ToUpperInvariant()}" : "Desconectado");
            else if (string.Equals(trimmed, "clear", StringComparison.OrdinalIgnoreCase))
                _playerCoreGui?.ClearLog();
            else
                _playerCoreGui?.WriteLine("Comando no reconocido: " + trimmed);
        };
        _playerCoreGui.SetStatus(IsPlayerGameConnected
            ? $"Conectado · {_activePlayerGameName} · {_playerTransport.ToUpperInvariant()}"
            : "Player listo · sin conexión");

        if (IsPlayerGameConnected && _activePlayerBuildDocument.ValueKind == JsonValueKind.Object)
        {
            DisplayPlayerAtpfScene(_activePlayerBuildBytes, _activePlayerBuildDocument);
            RecreatePlayerNodesAfterPageRebuild();
        }

        AddSectionHeader("Juegos publicados");
        var games = await GetGamesAsync();
        if (!games.Ok) { AddError("No se pudieron cargar los juegos: " + games.Error); return; }
        var gameArray = FindArray(games.Data, "games", "items");
        if (gameArray.ValueKind != JsonValueKind.Array || gameArray.GetArrayLength() == 0)
        {
            AddEmpty("No hay juegos publicados disponibles.");
            return;
        }

        foreach (var game in gameArray.EnumerateArray())
        {
            var id = Long(game, "id", 0);
            if (id <= 0) continue;
            var name = Str(game, "name", "Juego " + id);
            var description = Str(game, "description", "");
            AddCard(name, description + " · ID " + id,
                ("Jugar", async () => await StartPlayerJoinAsync(id, name))
            );
        }
    }

    private bool HasLivePlayerDataModel() =>
        _playerDataModel != null && GodotObject.IsInstanceValid(_playerDataModel) &&
        !_playerDataModel.IsQueuedForDeletion() && _playerDataModel.IsInsideTree();

    private void BindPlayerDataModel(AltoriaDataModel dataModel)
    {
        dataModel.PlayerAdded += player => _ = RunClientScriptsAsync("PlayerAdded", player);
        dataModel.PlayerRemoving += player => _ = RunClientScriptsAsync("PlayerRemoving", player);
        dataModel.CharacterAdded += (player, _character) =>
        {
            _ = RunClientScriptsAsync("CharacterAdded", player);
        };
        dataModel.CharacterRemoving += (player, _character) =>
        {
            _ = RunClientScriptsAsync("CharacterRemoving", player);
        };
        dataModel.RemoteServerEvent += (name, payload) => _ = SendPlayerRemoteEventAsync(name, payload);
    }

    private void RecreatePlayerNodesAfterPageRebuild()
    {
        if (!HasLivePlayerDataModel() || _activePlayerUserId <= 0) return;
        _localPlayerNode = _playerDataModel!.AddPlayer(_activePlayerUserId, GetLocalPlayerDisplayName(), true);
        _playerDataModel!.SpawnCharacter(_localPlayerNode, ReadPlayerSpawnPosition(_activePlayerBuildDocument));
        PlacePlayerCameraOnCharacter();
    }

    private string GetLocalPlayerDisplayName()
    {
        var displayName = Str(User, "display_name", Str(User, "username", ""));
        return string.IsNullOrWhiteSpace(displayName) ? "Player_" + _activePlayerUserId : displayName;
    }

    private async Task StartPlayerJoinAsync(long gameId, string gameName)
    {
        if (!IsAuthenticated()) { Toast("Inicia sesión antes de jugar.", true); return; }
        if (gameId <= 0) { Toast("ID de juego no válido.", true); return; }
        if (IsPlayerGameConnected) await LeavePlayerGameAsync();

        TcpClient? newTcpClient = null;
        UdpClient? newUdpClient = null;
        try
        {
            Toast($"Solicitando servidor para {gameName}…");
            var join = await JoinGameAsync(gameId);
            if (!join.Ok) { Toast("Matchmaking rechazó la unión: " + join.Error, true); return; }

            var data = join.Data;
            var server = GetJsonProperty(data, "server");
            var host = Str(server, "host", Str(data, "host", ""));
            var port = Int(server, "port", Int(data, "port", 0));
            var transport = Str(server, "transport", Str(data, "transport", "tcp")).Trim().ToLowerInvariant();
            var ticket = Str(data, "ticket", "");
            var versionId = Long(data, "game_version_id", Long(data, "version_id", 0));
            var expectedHash = Str(data, "sha256", "").Trim().ToLowerInvariant();

            if (string.IsNullOrWhiteSpace(host) || port is < 1 or > 65535 ||
                string.IsNullOrWhiteSpace(ticket) || versionId <= 0 || transport is not ("tcp" or "udp"))
            {
                Toast("La respuesta de matchmaking no contiene servidor, transporte, ticket o versión ATPF válidos.", true);
                return;
            }

            var downloadsDir = Path.Combine(OS.GetUserDataDir(), "downloads", "games");
            Directory.CreateDirectory(downloadsDir);
            var buildPath = Path.Combine(downloadsDir, $"{gameId}_v{versionId}.atpf");
            Toast("Descargando versión publicada…");
            var download = await DownloadGameVersionAsync(gameId, versionId, buildPath);
            if (!download.Ok) { Toast("No se pudo descargar la versión publicada: " + download.Error, true); return; }

            var buildBytes = File.ReadAllBytes(buildPath);
            var decoded = AtpfCodec.Decode(buildBytes);
            if (!decoded.ok) { Toast("La versión descargada no es un ATPF válido: " + decoded.error, true); return; }
            if (!string.IsNullOrWhiteSpace(expectedHash))
            {
                if (expectedHash.StartsWith("sha256:", StringComparison.Ordinal)) expectedHash = expectedHash[7..];
                var actualHash = Convert.ToHexString(SHA256.HashData(buildBytes)).ToLowerInvariant();
                if (!CryptographicOperations.FixedTimeEquals(
                    Encoding.ASCII.GetBytes(actualHash),
                    Encoding.ASCII.GetBytes(expectedHash)))
                {
                    Toast("La verificación SHA-256 de la versión descargada ha fallado.", true);
                    return;
                }
            }

            byte[] responseBytes;
            string sessionToken = "";
            if (transport == "udp")
            {
                Toast($"Conectando por UDP a {host}:{port}…");
                var family = host.Contains(":", StringComparison.Ordinal) ? AddressFamily.InterNetworkV6 : AddressFamily.InterNetwork;
                newUdpClient = new UdpClient(family);
                newUdpClient.Connect(host, port);
                var ticketFrame = JsonSerializer.SerializeToUtf8Bytes(new { type = "join", ticket });
                byte[]? udpResponse = null;
                for (var attempt = 0; attempt < 4 && udpResponse == null; attempt++)
                {
                    await newUdpClient.SendAsync(ticketFrame);
                    using var udpTimeout = new CancellationTokenSource(TimeSpan.FromSeconds(2.5));
                    try
                    {
                        var responsePacket = await newUdpClient.ReceiveAsync(udpTimeout.Token);
                        udpResponse = responsePacket.Buffer;
                    }
                    catch (OperationCanceledException) when (attempt < 3)
                    {
                        // UDP may drop the initial join datagram or its reply. The
                        // server treats the same endpoint's join retry as idempotent.
                    }
                }
                responseBytes = udpResponse ?? throw new TimeoutException("El servidor UDP no respondió al saludo tras cuatro intentos.");
            }
            else
            {
                Toast($"Conectando por TCP a {host}:{port}…");
                newTcpClient = new TcpClient();
                await newTcpClient.ConnectAsync(host, port);
                var stream = newTcpClient.GetStream();
                var ticketFrame = JsonSerializer.SerializeToUtf8Bytes(new { type = "join", ticket });
                await WritePlayerFrameAsync(stream, ticketFrame);
                responseBytes = await ReadPlayerFrameAsync(stream);
            }

            using var responseDoc = JsonDocument.Parse(responseBytes);
            var response = responseDoc.RootElement.Clone();
            var accepted = response.ValueKind == JsonValueKind.Object &&
                response.TryGetProperty("accepted", out var acceptedValue) &&
                acceptedValue.ValueKind == JsonValueKind.True;
            if (!accepted)
            {
                var reason = Str(response, "error", "El servidor no aceptó el ticket.");
                Toast("Unión rechazada: " + reason, true);
                newTcpClient?.Dispose();
                newUdpClient?.Dispose();
                return;
            }

            if (transport == "udp")
            {
                sessionToken = Str(response, "session_token", "");
                if (sessionToken.Length < 32)
                    throw new InvalidDataException("El servidor UDP no devolvió un token de sesión válido.");
                _playerUdpClient = newUdpClient;
                newUdpClient = null;
            }
            else
            {
                _playerTcpClient = newTcpClient;
                _playerNetworkStream = newTcpClient!.GetStream();
                newTcpClient = null;
            }

            _playerTransport = transport;
            _playerSessionToken = sessionToken;
            _activePlayerGameId = gameId;
            _activePlayerGameName = gameName;
            _activePlayerUserId = Long(response, "user_id", 0);
            if (_activePlayerUserId <= 0)
                throw new InvalidDataException("El servidor no devolvió una identidad válida para el jugador.");

            _activePlayerBuildDocument = decoded.document;
            _activePlayerBuildBytes = buildBytes;
            LoadClientScripts(_activePlayerBuildDocument);
            DisplayPlayerAtpfScene(_activePlayerBuildBytes, _activePlayerBuildDocument);

            if (_playerDataModel == null || !_playerDataModel.IsInsideTree())
                throw new InvalidOperationException("El DataModel de Godot no está disponible en la escena Player.");
            _localPlayerNode = _playerDataModel.AddPlayer(_activePlayerUserId, GetLocalPlayerDisplayName(), true);
            var character = _playerDataModel.SpawnCharacter(_localPlayerNode, ReadPlayerSpawnPosition(_activePlayerBuildDocument));
            character.SetMeta("NetworkOwnerUserId", _activePlayerUserId);
            PlacePlayerCameraOnCharacter();
            await RunClientScriptsAsync("ClientStart", _localPlayerNode);

            _playerConnectionStatus?.SetDeferred("text", $"Conectado a {gameName} (ID {gameId}) · {transport.ToUpperInvariant()} {host}:{port}");
            if (_playerLeaveButton != null) _playerLeaveButton.Disabled = false;

            StartPlayerReceiveLoop();
            var presence = await StartPresenceAsync("game", gameId);
            if (!presence.Ok)
                Toast("Juego conectado, pero no se pudo abrir la sesión de presencia: " + presence.Error, true);

            _playerCoreGui?.SetStatus($"Conectado · {gameName} · {transport.ToUpperInvariant()} {host}:{port}");
            _playerCoreGui?.WriteLine($"Build ATPF verificado: {Path.GetFileName(buildPath)}");
            _playerCoreGui?.WriteLine($"Sesión autenticada. Usuario servidor: {_activePlayerUserId}.");
            _playerCoreGui?.WriteLine("DataModel activo: game, Workspace, Players, ReplicatedStorage, ServerStorage, ServerScriptService.");
            if (LuauRuntime.ResolveExecutable() == null && _activeClientScripts.Count > 0)
                _playerCoreGui?.WriteLine("Hay scripts cliente Luau, pero falta instalar el ejecutable oficial `luau`.");
            Toast($"Conectado a {gameName} por {transport.ToUpperInvariant()}");
        }
        catch (Exception ex)
        {
            newTcpClient?.Dispose();
            newUdpClient?.Dispose();
            if (_activePlayerGameId > 0 || _activePlayerUserId > 0)
            {
                try { await LeavePlayerGameAsync(); }
                catch { await ClearPlayerTransportAsync(); }
            }
            else
            {
                await ClearPlayerTransportAsync();
            }
            Toast("No se pudo iniciar el juego: " + ex.Message, true);
        }
    }

    private void LoadClientScripts(JsonElement document)
    {
        _activeClientScripts.Clear();
        var seen = new HashSet<string>(StringComparer.Ordinal);

        void AddScript(JsonElement script, string fallbackClass = "Script")
        {
            var properties = TryGetProperty(script, "properties");
            var name = JsonString(script, "name", "Script.client.luau");
            var className = JsonString(script, "class", JsonString(script, "class_name", fallbackClass));
            var source = JsonString(script, "source", JsonString(script, "Source", ""));
            if (source.Length == 0)
                source = JsonString(properties, "source", JsonString(properties, "Source", ""));
            if (source.Length == 0) return;

            var role = JsonString(script, "context", JsonString(script, "role", ""));
            if (role.Length == 0)
                role = JsonString(properties, "context", JsonString(properties, "role", JsonString(properties, "run_context", "")));
            role = role.Trim().ToLowerInvariant();
            if (string.IsNullOrWhiteSpace(role))
            {
                if (name.EndsWith(".client.luau", StringComparison.OrdinalIgnoreCase)) role = "client";
                else if (name.EndsWith(".server.luau", StringComparison.OrdinalIgnoreCase)) role = "server";
                else if (className.Equals("LocalScript", StringComparison.OrdinalIgnoreCase)) role = "client";
                else if (className.Equals("Script", StringComparison.OrdinalIgnoreCase)) role = "server";
                else role = "client";
            }
            if (role != "client") return;
            var key = name + "\n" + source;
            if (seen.Add(key)) _activeClientScripts.Add((name, source));
        }

        if (document.ValueKind != JsonValueKind.Object) return;
        var scripts = TryGetProperty(document, "scripts");
        if (scripts.ValueKind == JsonValueKind.Array)
            foreach (var script in scripts.EnumerateArray()) AddScript(script);

        // The canonical ATPF schema stores Script/LocalScript/ModuleScript
        // objects in instances[], with source in properties.source.
        var instances = TryGetProperty(document, "instances");
        if (instances.ValueKind == JsonValueKind.Array)
        {
            var byId = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
            foreach (var instance in instances.EnumerateArray())
            {
                var id = JsonString(instance, "id", "");
                if (id.Length > 0) byId[id] = instance;
            }

            bool IsClientScriptAccessible(JsonElement instance)
            {
                var cursor = JsonString(instance, "parent_id", "");
                var visited = new HashSet<string>(StringComparer.Ordinal);
                for (var depth = 0; cursor.Length > 0 && depth < 1024 && visited.Add(cursor); depth++)
                {
                    if (!byId.TryGetValue(cursor, out var parent)) break;
                    var parentClass = JsonString(parent, "class", JsonString(parent, "class_name", ""));
                    var parentName = JsonString(parent, "name", "");
                    if (parentClass.Equals("ServerStorage", StringComparison.OrdinalIgnoreCase) ||
                        parentClass.Equals("ServerScriptService", StringComparison.OrdinalIgnoreCase) ||
                        parentName.Equals("ServerStorage", StringComparison.OrdinalIgnoreCase) ||
                        parentName.Equals("ServerScriptService", StringComparison.OrdinalIgnoreCase))
                        return false;
                    cursor = JsonString(parent, "parent_id", "");
                }
                return true;
            }

            var index = 0;
            foreach (var instance in instances.EnumerateArray())
            {
                index++;
                var className = JsonString(instance, "class", JsonString(instance, "class_name", ""));
                if (!className.Equals("Script", StringComparison.OrdinalIgnoreCase) &&
                    !className.Equals("LocalScript", StringComparison.OrdinalIgnoreCase))
                    continue; // ModuleScript source remains in the DataModel for require().
                if (!IsClientScriptAccessible(instance)) continue;
                AddScript(instance, className);
            }
        }
    }

    private static JsonElement TryGetProperty(JsonElement element, string name)
    {
        if (element.ValueKind != JsonValueKind.Object) return default;
        if (element.TryGetProperty(name, out var value)) return value;
        return default;
    }

    private static string JsonString(JsonElement element, string name, string fallback)
    {
        var value = TryGetProperty(element, name);
        if (value.ValueKind == JsonValueKind.String) return value.GetString() ?? fallback;
        return value.ValueKind is JsonValueKind.Number or JsonValueKind.True or JsonValueKind.False ? value.ToString() : fallback;
    }

    private async Task RunClientScriptsAsync(string eventName, AltoriaPlayer? player = null, string remoteName = "", JsonElement payload = default)
    {
        var dataModel = _playerDataModel;
        if (dataModel == null || !GodotObject.IsInstanceValid(dataModel) || dataModel.IsQueuedForDeletion() || !dataModel.IsInsideTree() || _activeClientScripts.Count == 0) return;
        if (LuauRuntime.ResolveExecutable() == null) return;
        await _playerLuauSemaphore.WaitAsync();
        try
        {
            foreach (var script in _activeClientScripts)
            {
                if (!GodotObject.IsInstanceValid(dataModel) || dataModel.IsQueuedForDeletion() || !dataModel.IsInsideTree()) return;
                var context = dataModel.BuildLuauSnapshotJson("client", eventName, player, remoteName, payload);
                var result = await LuauRuntime.RunWithContextAsync(script.Source, context);
                if (!string.IsNullOrWhiteSpace(result.Output) && _playerCoreGui != null && GodotObject.IsInstanceValid(_playerCoreGui))
                    _playerCoreGui.WriteLine($"[{script.Name}] {result.Output}");
                if (!result.Ok && _playerCoreGui != null && GodotObject.IsInstanceValid(_playerCoreGui))
                    _playerCoreGui.WriteLine($"[{script.Name}] Error: {result.Output}");
                if (!GodotObject.IsInstanceValid(dataModel) || dataModel.IsQueuedForDeletion() || !dataModel.IsInsideTree()) return;
                foreach (var action in result.Actions)
                {
                    if (!dataModel.ApplyLuauAction(action) && _playerCoreGui != null && GodotObject.IsInstanceValid(_playerCoreGui))
                        _playerCoreGui.WriteLine($"[{script.Name}] Acción no aplicada: {action}");
                }
            }
        }
        finally
        {
            _playerLuauSemaphore.Release();
        }
    }

    private Vector3 ReadPlayerSpawnPosition(JsonElement document)
    {
        var spawn = GetJsonProperty(document, "spawn_position");
        if (spawn.ValueKind == JsonValueKind.Undefined)
            spawn = GetJsonProperty(document, "spawnPosition");
        if (spawn.ValueKind == JsonValueKind.Array && spawn.GetArrayLength() >= 3)
            return new Vector3(ReadJsonFloat(spawn[0], 0), ReadJsonFloat(spawn[1], 0), ReadJsonFloat(spawn[2], 0));

        var instances = GetJsonProperty(document, "instances");
        if (instances.ValueKind == JsonValueKind.Array)
        {
            foreach (var instance in instances.EnumerateArray())
            {
                var className = JsonString(instance, "class", JsonString(instance, "class_name", ""));
                var name = JsonString(instance, "name", "");
                if (!className.Equals("SpawnLocation", StringComparison.OrdinalIgnoreCase) &&
                    !name.Equals("SpawnLocation", StringComparison.OrdinalIgnoreCase) &&
                    !name.Equals("Spawn", StringComparison.OrdinalIgnoreCase))
                    continue;
                var position = GetJsonProperty(instance, "position");
                if (position.ValueKind == JsonValueKind.Array && position.GetArrayLength() >= 3)
                    return new Vector3(ReadJsonFloat(position[0], 0), ReadJsonFloat(position[1], 0), ReadJsonFloat(position[2], 0));
                if (AtpfCodec.TryReadTransform(instance, out var matrixPosition, out _, out _))
                    return matrixPosition;
            }
        }
        return Vector3.Zero;
    }

    private static float ReadJsonFloat(JsonElement value, float fallback) =>
        value.ValueKind == JsonValueKind.Number && value.TryGetSingle(out var number) && float.IsFinite(number) ? number : fallback;

    private void PlacePlayerCameraOnCharacter()
    {
        if (_playerCamera == null || !GodotObject.IsInstanceValid(_playerCamera) ||
            _localPlayerNode == null || !GodotObject.IsInstanceValid(_localPlayerNode) ||
            _localPlayerNode.Character == null || !GodotObject.IsInstanceValid(_localPlayerNode.Character)) return;
        var target = _localPlayerNode.Character.GlobalPosition;
        _playerCamera.GlobalPosition = target + new Vector3(0, 3.2f, 6.2f);
        _playerCamera.LookAt(target + new Vector3(0, 1.1f, 0), Vector3.Up);
    }

    private void ResetPlayerCamera()
    {
        if (_localPlayerNode != null && GodotObject.IsInstanceValid(_localPlayerNode) &&
            _localPlayerNode.Character != null && GodotObject.IsInstanceValid(_localPlayerNode.Character))
        {
            PlacePlayerCameraOnCharacter();
            return;
        }
        if (_playerCamera == null || !GodotObject.IsInstanceValid(_playerCamera)) return;
        _playerCamera.Position = new Vector3(7, 5, 9);
        _playerCamera.Fov = 65;
        _playerCamera.LookAt(new Vector3(0, 0.8f, 0), Vector3.Up);
    }

    private void DisplayPlayerAtpfScene(byte[] atpfBytes, JsonElement document)
    {
        if (_playerWorldRoot == null || !HasLivePlayerDataModel())
            throw new InvalidOperationException("La escena 3D del jugador todavía no está creada.");
        if (atpfBytes.Length == 0)
            throw new InvalidDataException("No hay bytes ATPF para importar la escena publicada.");

        _playerDataModel.ClearGameContent();
        var decoded = AltoriaFormatDecoder.DecodeAtpf(atpfBytes);
        var placeName = Str(document, "name", "AltoriaPlace");
        var importedRoot = AltoriaPlaceImporter.ImportDecoded(decoded, placeName);
        _playerDataModel.ImportAtpfScene(importedRoot);
        _playerCamera?.LookAt(new Vector3(0, 0.8f, 0), Vector3.Up);
    }

    public override void _PhysicsProcess(double delta)
    {
        if (!IsPlayerGameConnected || !HasLivePlayerDataModel() ||
            _localPlayerNode == null || !GodotObject.IsInstanceValid(_localPlayerNode) ||
            _localPlayerNode.Character is not CharacterBody3D character ||
            !GodotObject.IsInstanceValid(character) || !character.IsInsideTree() ||
            _playerCamera == null || !GodotObject.IsInstanceValid(_playerCamera) || !_playerCamera.IsInsideTree())
            return;

        var forward = -_playerCamera.GlobalBasis.Z;
        forward.Y = 0;
        if (forward.LengthSquared() > 0.0001f) forward = forward.Normalized();
        var right = _playerCamera.GlobalBasis.X;
        right.Y = 0;
        if (right.LengthSquared() > 0.0001f) right = right.Normalized();

        var direction = Vector3.Zero;
        if (Input.IsPhysicalKeyPressed(Key.W)) direction += forward;
        if (Input.IsPhysicalKeyPressed(Key.S)) direction -= forward;
        if (Input.IsPhysicalKeyPressed(Key.D)) direction += right;
        if (Input.IsPhysicalKeyPressed(Key.A)) direction -= right;
        if (direction.LengthSquared() > 1f) direction = direction.Normalized();

        var walkSpeed = 6.0f;
        var jumpSpeed = 5.2f;
        var humanoid = character.GetNodeOrNull<Node>("Humanoid");
        if (humanoid != null)
        {
            walkSpeed = Math.Clamp(humanoid.GetMeta("Luau_WalkSpeed", 16.0f).AsSingle() * 0.375f, 0, 50);
            jumpSpeed = Math.Clamp(humanoid.GetMeta("Luau_JumpPower", 50.0f).AsSingle() * 0.104f, 0, 20);
        }
        var velocity = character.Velocity;
        velocity.X = direction.X * walkSpeed;
        velocity.Z = direction.Z * walkSpeed;
        if (character.IsOnFloor())
        {
            if (Input.IsPhysicalKeyPressed(Key.Space)) velocity.Y = jumpSpeed;
            else velocity.Y = 0;
        }
        else
        {
            velocity.Y -= 9.8f * (float)delta;
        }
        character.Velocity = velocity;
        character.MoveAndSlide();

        var target = character.GlobalPosition + new Vector3(0, 1.0f, 0);
        var desiredCamera = character.GlobalPosition + new Vector3(0, 3.2f, 6.2f);
        _playerCamera.GlobalPosition = _playerCamera.GlobalPosition.Lerp(desiredCamera, 0.12f);
        _playerCamera.LookAt(target, Vector3.Up);

        _playerMoveAccumulator += delta;
        if (_playerMoveAccumulator >= 0.08)
        {
            _playerMoveAccumulator = 0;
            var seq = Interlocked.Increment(ref _playerMoveSequence);
            _ = SendPlayerPacketAsync(new
            {
                type = "move",
                sequence = seq,
                position = new[] { character.GlobalPosition.X, character.GlobalPosition.Y, character.GlobalPosition.Z }
            });
        }

        _playerPingAccumulator += delta;
        if (_playerPingAccumulator >= 8.0)
        {
            _playerPingAccumulator = 0;
            _ = SendPlayerPacketAsync(new { type = "ping" });
        }
    }

    private void StartPlayerReceiveLoop()
    {
        _playerReceiveCancellation?.Cancel();
        _playerReceiveCancellation?.Dispose();
        _playerReceiveCancellation = new CancellationTokenSource();
        _playerReceiveTask = ReceivePlayerMessagesAsync(_playerReceiveCancellation.Token);
    }

    private async Task ReceivePlayerMessagesAsync(CancellationToken ct)
    {
        try
        {
            if (_playerTransport == "udp" && _playerUdpClient != null)
            {
                while (!ct.IsCancellationRequested && _playerUdpClient != null)
                {
                    var packet = await _playerUdpClient.ReceiveAsync(ct);
                    using var document = JsonDocument.Parse(packet.Buffer);
                    var message = document.RootElement.Clone();
                    if (!FixedTimeTokenEquals(_playerSessionToken, Str(message, "session_token", ""))) continue;
                    await HandlePlayerServerMessageAsync(message);
                }
            }
            else if (_playerTransport == "tcp" && _playerNetworkStream != null)
            {
                while (!ct.IsCancellationRequested && _playerNetworkStream != null)
                {
                    var frame = await ReadPlayerFrameAsync(_playerNetworkStream);
                    using var document = JsonDocument.Parse(frame);
                    await HandlePlayerServerMessageAsync(document.RootElement.Clone());
                }
            }
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested) { }
        catch (Exception ex) when (ex is IOException or SocketException or ObjectDisposedException or InvalidDataException)
        {
            if (!ct.IsCancellationRequested) _playerCoreGui?.WriteLine("Conexión de juego interrumpida: " + ex.Message);
        }
        catch (Exception ex)
        {
            if (!ct.IsCancellationRequested) _playerCoreGui?.WriteLine("Error recibiendo datos del juego: " + ex.Message);
        }
    }

    private async Task HandlePlayerServerMessageAsync(JsonElement message)
    {
        var kind = Str(message, "type", "");
        if (kind is "player_state" or "player_correction")
        {
            var userId = Long(message, "user_id", 0);
            var position = ReadStudio3DVector(message, "position", Vector3.Zero);
            if (userId == _activePlayerUserId && kind == "player_correction")
            {
                if (HasLivePlayerDataModel() && _localPlayerNode != null && GodotObject.IsInstanceValid(_localPlayerNode) &&
                    _localPlayerNode.Character != null && GodotObject.IsInstanceValid(_localPlayerNode.Character))
                    _localPlayerNode.Character.GlobalPosition = position;
                return;
            }
            if (userId <= 0 || userId == _activePlayerUserId || !HasLivePlayerDataModel()) return;
            var player = _playerDataModel!.FindPlayer(userId);
            if (player == null)
            {
                player = _playerDataModel.AddPlayer(userId, "Player_" + userId, false);
                _remotePlayerNodes[userId] = player;
                _playerDataModel.SpawnCharacter(player, position);
            }
            else if (player.Character != null)
            {
                player.Character.GlobalPosition = position;
            }
            return;
        }
        if (kind == "datamodel_action")
        {
            if (HasLivePlayerDataModel() && message.TryGetProperty("action", out var action))
                _playerDataModel!.ApplyLuauAction(action);
            return;
        }
        if (kind == "player_left")
        {
            var departedUserId = Long(message, "user_id", 0);
            if (departedUserId > 0)
            {
                if (HasLivePlayerDataModel()) _playerDataModel!.RemovePlayer(departedUserId);
                _remotePlayerNodes.Remove(departedUserId);
            }
            return;
        }
        if (kind == "remote_event")
        {
            var name = Str(message, "name", "RemoteEvent");
            var payload = message.TryGetProperty("payload", out var data) ? data.Clone() : JsonDocument.Parse("null").RootElement.Clone();
            if (HasLivePlayerDataModel()) _playerDataModel!.ReceiveRemoteEvent(name, payload);
            await RunClientScriptsAsync("RemoteEvent", _localPlayerNode, name, payload);
        }
        else if (kind == "pong")
        {
            // Receipt proves that the UDP/TCP session is still alive.
        }
    }

    private static bool FixedTimeTokenEquals(string expected, string actual)
    {
        if (expected.Length == 0 || actual.Length != expected.Length) return false;
        return CryptographicOperations.FixedTimeEquals(Encoding.ASCII.GetBytes(expected), Encoding.ASCII.GetBytes(actual));
    }

    private async Task SendPlayerRemoteEventAsync(string name, JsonElement payload)
    {
        if (!IsPlayerGameConnected) return;
        await SendPlayerPacketAsync(new { type = "remote_fire", name, payload });
    }

    private async Task SendPlayerPacketAsync(object message)
    {
        if (!IsPlayerGameConnected) return;
        var packet = JsonSerializer.SerializeToUtf8Bytes(message);
        if (_playerTransport == "udp")
        {
            if (_playerUdpClient == null) return;
            using var messageDoc = JsonDocument.Parse(packet);
            var fields = new Dictionary<string, object?>();
            foreach (var property in messageDoc.RootElement.EnumerateObject()) fields[property.Name] = property.Value.Clone();
            fields["session_token"] = _playerSessionToken;
            var authenticatedPacket = JsonSerializer.SerializeToUtf8Bytes(fields);
            if (authenticatedPacket.Length > 60 * 1024) throw new InvalidDataException("UDP message exceeds the 60 KiB application limit.");
            await _playerUdpClient.SendAsync(authenticatedPacket);
            return;
        }
        if (_playerNetworkStream == null) return;
        await _playerSendLock.WaitAsync();
        try { await WritePlayerFrameAsync(_playerNetworkStream, packet); }
        finally { _playerSendLock.Release(); }
    }

    private async Task ClearPlayerTransportAsync()
    {
        _playerReceiveCancellation?.Cancel();
        _playerReceiveCancellation?.Dispose();
        _playerReceiveCancellation = null;
        _playerNetworkStream?.Dispose();
        _playerTcpClient?.Dispose();
        _playerUdpClient?.Dispose();
        _playerNetworkStream = null;
        _playerTcpClient = null;
        _playerUdpClient = null;
        _playerTransport = "";
        _playerSessionToken = "";
        await Task.CompletedTask;
    }

    private async Task LeavePlayerGameAsync()
    {
        try
        {
            if (IsPlayerGameConnected)
                await SendPlayerPacketAsync(new { type = "leave" });
        }
        catch { }

        _playerReceiveCancellation?.Cancel();
        await ClearPlayerTransportAsync();

        if (HasLivePlayerDataModel() && _activePlayerUserId > 0)
            _playerDataModel!.RemovePlayer(_activePlayerUserId);
        foreach (var userId in new List<long>(_remotePlayerNodes.Keys))
            if (HasLivePlayerDataModel()) _playerDataModel!.RemovePlayer(userId);
        _remotePlayerNodes.Clear();
        _localPlayerNode = null;

        if (_activePlayerGameId > 0) await EndPresenceAsync("game");
        _activePlayerGameId = 0;
        _activePlayerUserId = 0;
        _activePlayerGameName = "";
        _activePlayerBuildDocument = default;
        _activePlayerBuildBytes = Array.Empty<byte>();
        _activeClientScripts.Clear();
        _playerMoveAccumulator = 0;
        _playerPingAccumulator = 0;
        if (_playerLeaveButton != null) _playerLeaveButton.Disabled = true;
        _playerConnectionStatus?.SetDeferred("text", "Sin juego activo");
        _playerCoreGui?.SetStatus("Desconectado");
        _playerCoreGui?.WriteLine("Sesión de juego finalizada.");
    }

    private static async Task WritePlayerFrameAsync(NetworkStream stream, byte[] payload)
    {
        if (payload.Length > 1024 * 1024) throw new InvalidDataException("Player frame exceeds 1 MiB.");
        var header = new byte[4];
        BinaryPrimitives.WriteInt32LittleEndian(header, payload.Length);
        await stream.WriteAsync(header);
        await stream.WriteAsync(payload);
        await stream.FlushAsync();
    }

    private static async Task<byte[]> ReadPlayerFrameAsync(NetworkStream stream)
    {
        var header = new byte[4];
        await ReadPlayerExactAsync(stream, header);
        var length = BinaryPrimitives.ReadInt32LittleEndian(header);
        if (length <= 0 || length > 1024 * 1024) throw new InvalidDataException("Invalid Player frame length.");
        var payload = new byte[length];
        await ReadPlayerExactAsync(stream, payload);
        return payload;
    }

    private static async Task ReadPlayerExactAsync(NetworkStream stream, byte[] destination)
    {
        var offset = 0;
        while (offset < destination.Length)
        {
            var read = await stream.ReadAsync(destination.AsMemory(offset, destination.Length - offset));
            if (read == 0) throw new EndOfStreamException("The game server closed the connection.");
            offset += read;
        }
    }
}

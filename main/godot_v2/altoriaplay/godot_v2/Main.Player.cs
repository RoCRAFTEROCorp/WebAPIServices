#nullable enable
using Godot;
using System;
using System.Buffers.Binary;
using System.IO;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;

namespace AltoriaPlay;

public partial class Main
{
    private TcpClient? _playerTcpClient;
    private NetworkStream? _playerNetworkStream;
    private long _activePlayerGameId;
    private string _activePlayerGameName = "";
    private Node3D? _playerWorldRoot;
    private Camera3D? _playerCamera;
    private CoreGuiRuntime? _playerCoreGui;
    private Button? _playerLeaveButton;
    private Label? _playerConnectionStatus;
    private JsonElement _activePlayerBuildDocument;

    private async Task BuildPlayerPage()
    {
        ClearPage();
        AddSectionHeader("▶ AltoriaPlay Player");
        if (!IsAuthenticated()) { AddError("Inicia sesión para descubrir y jugar."); return; }
        if (_pageContainer == null) return;

        _playerConnectionStatus = new Label
        {
            Text = _playerTcpClient?.Connected == true
                ? $"Conectado a {_activePlayerGameName} (ID {_activePlayerGameId})"
                : "Sin juego activo",
            AutowrapMode = TextServer.AutowrapMode.WordSmart
        };
        _pageContainer.AddChild(_playerConnectionStatus);

        var actions = new HBoxContainer();
        _pageContainer.AddChild(actions);
        var refresh = new Button { Text = "Actualizar juegos" };
        refresh.Pressed += async () => await BuildPlayerPage();
        actions.AddChild(refresh);
        _playerLeaveButton = new Button { Text = "Salir del juego", Disabled = _playerTcpClient?.Connected != true };
        _playerLeaveButton.Pressed += async () => await LeavePlayerGameAsync();
        actions.AddChild(_playerLeaveButton);
        var resetCamera = new Button { Text = "Centrar cámara" };
        resetCamera.Pressed += ResetPlayerCamera;
        actions.AddChild(resetCamera);
        var zoomIn = new Button { Text = "Zoom +" };
        zoomIn.Pressed += () => ZoomStudio3DCamera(_playerCamera, 0.85f);
        actions.AddChild(zoomIn);
        var zoomOut = new Button { Text = "Zoom −" };
        zoomOut.Pressed += () => ZoomStudio3DCamera(_playerCamera, 1.18f);
        actions.AddChild(zoomOut);

        var viewportContainer = CreateStudio3DViewport(
            "AltoriaPlayer", out var viewport, out var worldRoot, out var camera, new Vector3(7, 5, 9));
        viewportContainer.CustomMinimumSize = new Vector2(700, 420);
        _playerWorldRoot = worldRoot;
        _playerCamera = camera;
        _pageContainer.AddChild(viewportContainer);
        var playerHelp = new Label
        {
            Text = "Controles de cámara: W/A/S/D para desplazarte, ESPACIO para subir y las flechas ←/→ para girar. Usa Zoom y Centrar cámara para recuperar la vista.",
            AutowrapMode = TextServer.AutowrapMode.WordSmart
        };
        _pageContainer.AddChild(playerHelp);

        _playerCoreGui = new CoreGuiRuntime();
        viewport.AddChild(_playerCoreGui);
        _playerCoreGui.CommandSubmitted += command =>
        {
            if (string.Equals(command.Trim(), "help", StringComparison.OrdinalIgnoreCase))
                _playerCoreGui?.WriteLine("Comandos: help, status, clear. Los comandos de juego deben implementarse en el runtime del juego.");
            else if (string.Equals(command.Trim(), "status", StringComparison.OrdinalIgnoreCase))
                _playerCoreGui?.WriteLine(_playerTcpClient?.Connected == true ? "Conectado" : "Desconectado");
            else if (string.Equals(command.Trim(), "clear", StringComparison.OrdinalIgnoreCase))
                _playerCoreGui?.ClearLog();
            else
                _playerCoreGui?.WriteLine("Comando no reconocido: " + command);
        };
        _playerCoreGui.SetStatus(_playerTcpClient?.Connected == true
            ? $"Conectado · {_activePlayerGameName}"
            : "Player listo · sin conexión");
        if (_playerTcpClient?.Connected == true && _activePlayerBuildDocument.ValueKind == JsonValueKind.Object)
            DisplayPlayerAtpfScene(_activePlayerBuildDocument);

        var movement = new Timer { WaitTime = 0.016, Autostart = true };
        movement.Timeout += () =>
        {
            if (_playerCamera != null && _playerTcpClient?.Connected == true)
                UpdateStudio3DClientMovement(_playerCamera);
        };
        viewport.AddChild(movement);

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

    private async Task StartPlayerJoinAsync(long gameId, string gameName)
    {
        if (!IsAuthenticated()) { Toast("Inicia sesión antes de jugar.", true); return; }
        if (gameId <= 0) { Toast("ID de juego no válido.", true); return; }
        if (_playerTcpClient?.Connected == true) await LeavePlayerGameAsync();

        TcpClient? newClient = null;
        try
        {
            Toast($"Solicitando servidor para {gameName}…");
            var join = await JoinGameAsync(gameId);
            if (!join.Ok) { Toast("Matchmaking rechazó la unión: " + join.Error, true); return; }

            var data = join.Data;
            var server = GetJsonProperty(data, "server");
            var host = Str(server, "host", Str(data, "host", ""));
            var port = Int(server, "port", Int(data, "port", 0));
            var ticket = Str(data, "ticket", "");
            var versionId = Long(data, "game_version_id", Long(data, "version_id", 0));
            var expectedHash = Str(data, "sha256", "").Trim().ToLowerInvariant();

            if (string.IsNullOrWhiteSpace(host) || port is < 1 or > 65535 ||
                string.IsNullOrWhiteSpace(ticket) || versionId <= 0)
            {
                Toast("La respuesta de matchmaking no contiene servidor, ticket o versión ATPF válidos.", true);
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

            Toast($"Conectando a {host}:{port}…");
            newClient = new TcpClient();
            await newClient.ConnectAsync(host, port);
            var stream = newClient.GetStream();
            var ticketFrame = JsonSerializer.SerializeToUtf8Bytes(new { type = "join", ticket });
            await WritePlayerFrameAsync(stream, ticketFrame);
            var responseBytes = await ReadPlayerFrameAsync(stream);
            using var responseDoc = JsonDocument.Parse(responseBytes);
            var response = responseDoc.RootElement;
            var accepted = response.ValueKind == JsonValueKind.Object &&
                response.TryGetProperty("accepted", out var acceptedValue) &&
                acceptedValue.ValueKind == JsonValueKind.True;
            if (!accepted)
            {
                var reason = Str(response, "error", "El servidor no aceptó el ticket.");
                Toast("Unión rechazada: " + reason, true);
                newClient.Dispose();
                return;
            }

            _playerTcpClient = newClient;
            _playerNetworkStream = stream;
            _activePlayerGameId = gameId;
            _activePlayerGameName = gameName;

            // Render de primitivas ATPF compatible con el editor C# actual.
            _activePlayerBuildDocument = decoded.document;
            DisplayPlayerAtpfScene(_activePlayerBuildDocument);
            _playerConnectionStatus?.SetDeferred("text", $"Conectado a {gameName} (ID {gameId}) · {host}:{port}");
            if (_playerLeaveButton != null) _playerLeaveButton.Disabled = false;

            var presence = await StartPresenceAsync("game", gameId);
            if (!presence.Ok)
                Toast("Juego conectado, pero no se pudo abrir la sesión de presencia: " + presence.Error, true);

            _playerCoreGui?.SetStatus($"Conectado · {gameName} · {host}:{port}");
            _playerCoreGui?.WriteLine($"Build ATPF verificado: {Path.GetFileName(buildPath)}");
            _playerCoreGui?.WriteLine($"Sesión autenticada. Usuario servidor: {Str(response, "user_id", "?")}.");
            Toast($"Conectado a {gameName}");
        }
        catch (Exception ex)
        {
            newClient?.Dispose();
            _playerTcpClient = null;
            _playerNetworkStream = null;
            Toast("No se pudo iniciar el juego: " + ex.Message, true);
        }
    }

    private void ResetPlayerCamera()
    {
        if (_playerCamera == null) return;
        _playerCamera.Position = new Vector3(7, 5, 9);
        _playerCamera.Fov = 65;
        _playerCamera.LookAt(new Vector3(0, 0.8f, 0), Vector3.Up);
    }

    private void DisplayPlayerAtpfScene(JsonElement document)
    {
        if (_playerWorldRoot == null) return;
        foreach (Node child in _playerWorldRoot.GetChildren())
        {
            // Godot Node.Name es StringName. Convertir a string evita usar
            // patrones constantes sobre StringName, que no compilan en C#.
            var childName = child.Name.ToString();
            if (childName is "Ground" or "KeyLight" or "AltoriaPlayerCamera")
                continue;

            _playerWorldRoot.RemoveChild(child);
            child.QueueFree();
        }

        var instances = FindArray(document, "instances", "objects", "nodes");
        if (instances.ValueKind == JsonValueKind.Array)
        {
            var index = 0;
            foreach (var item in instances.EnumerateArray())
            {
                var name = Str(item, "name", $"Objeto_{++index}");
                var type = NormalizeStudio3DType(Str(item, "type", Str(item, "class", "box")));
                var position = ReadStudio3DVector(item, "position", Vector3.Zero);
                var rotation = ReadStudio3DVector(item, "rotation", Vector3.Zero);
                var scale = ReadStudio3DVector(item, "scale", Vector3.One);
                if (AtpfCodec.TryReadTransform(item, out var matrixPosition, out var matrixRotation, out var matrixScale))
                {
                    if (!item.TryGetProperty("position", out _)) position = matrixPosition;
                    if (!item.TryGetProperty("rotation", out _)) rotation = matrixRotation;
                    if (!item.TryGetProperty("scale", out _)) scale = matrixScale;
                }
                CreateStudio3DPrimitiveNode(_playerWorldRoot, type, name, position, rotation, scale);
            }
        }
        _playerCamera?.LookAt(new Vector3(0, 0.8f, 0), Vector3.Up);
    }

    private async Task LeavePlayerGameAsync()
    {
        try
        {
            if (_playerNetworkStream != null && _playerNetworkStream.CanWrite)
            {
                var leave = JsonSerializer.SerializeToUtf8Bytes(new { type = "leave" });
                await WritePlayerFrameAsync(_playerNetworkStream, leave);
            }
        }
        catch { }

        _playerNetworkStream?.Dispose();
        _playerTcpClient?.Dispose();
        _playerNetworkStream = null;
        _playerTcpClient = null;
        if (_activePlayerGameId > 0) await EndPresenceAsync("game");
        _activePlayerGameId = 0;
        _activePlayerGameName = "";
        _activePlayerBuildDocument = default;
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

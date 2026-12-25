#nullable enable
using Godot;
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text.Json;

namespace AltoriaPlay;

/// <summary>
/// Godot-backed Roblox-inspired DataModel. Services are real Godot Nodes and
/// Workspace contains the actual rendered/physics nodes of the running place.
/// This is intentionally a compatible subset, not a claim of Roblox API parity.
/// </summary>
public sealed partial class AltoriaDataModel : Node
{
    private readonly Dictionary<string, Node> _luauObjects = new(StringComparer.Ordinal);
    private readonly Dictionary<long, AltoriaPlayer> _playersById = new();
    private readonly Dictionary<string, AltoriaRemoteEvent> _remoteEvents = new(StringComparer.Ordinal);
    private long _nextObjectId;

    public Node3D Workspace { get; private set; } = null!;
    public Node Players { get; private set; } = null!;
    public Node ReplicatedStorage { get; private set; } = null!;
    public Node ServerStorage { get; private set; } = null!;
    public Node ServerScriptService { get; private set; } = null!;
    public Node StarterPlayer { get; private set; } = null!;
    public Node StarterGui { get; private set; } = null!;
    public Node Lighting { get; private set; } = null!;
    public Node ReplicatedFirst { get; private set; } = null!;
    public Node RunService { get; private set; } = null!;
    public Node Teams { get; private set; } = null!;
    public Node SoundService { get; private set; } = null!;
    public Node TweenService { get; private set; } = null!;
    public Node HttpService { get; private set; } = null!;
    public Node CollectionService { get; private set; } = null!;
    public AltoriaPlayer? LocalPlayer { get; private set; }

    public event Action<AltoriaPlayer>? PlayerAdded;
    public event Action<AltoriaPlayer>? PlayerRemoving;
    public event Action<AltoriaPlayer, CharacterBody3D>? CharacterAdded;
    public event Action<AltoriaPlayer, CharacterBody3D>? CharacterRemoving;
    public event Action<string, JsonElement>? RemoteServerEvent;
    public event Action<string, JsonElement>? RemoteClientEvent;

    public override void _Ready()
    {
        if (Workspace != null) return;
        Initialize(new Node3D { Name = "Workspace" });
    }

    public void Initialize(Node3D workspace)
    {
        if (Workspace != null)
        {
            if (Workspace.GetParent() == this) RemoveChild(Workspace);
            Workspace.QueueFree();
        }

        Name = "game";
        Workspace = workspace;
        Workspace.Name = "Workspace";
        AddChild(Workspace);
        Players = AddService("Players");
        ReplicatedStorage = AddService("ReplicatedStorage");
        ServerStorage = AddService("ServerStorage");
        ServerScriptService = AddService("ServerScriptService");
        StarterPlayer = AddService("StarterPlayer");
        StarterGui = AddService("StarterGui");
        Lighting = AddService("Lighting");
        ReplicatedFirst = AddService("ReplicatedFirst");
        RunService = AddService("RunService");
        Teams = AddService("Teams");
        SoundService = AddService("SoundService");
        TweenService = AddService("TweenService");
        HttpService = AddService("HttpService");
        CollectionService = AddService("CollectionService");

        _luauObjects.Clear();
        RegisterObject("Workspace", Workspace);
        RegisterObject("Players", Players);
        RegisterObject("ReplicatedStorage", ReplicatedStorage);
        RegisterObject("ServerStorage", ServerStorage);
        RegisterObject("ServerScriptService", ServerScriptService);
        RegisterObject("StarterPlayer", StarterPlayer);
        RegisterObject("StarterGui", StarterGui);
        RegisterObject("Lighting", Lighting);
        RegisterObject("ReplicatedFirst", ReplicatedFirst);
        RegisterObject("RunService", RunService);
        RegisterObject("Teams", Teams);
        RegisterObject("SoundService", SoundService);
        RegisterObject("TweenService", TweenService);
        RegisterObject("HttpService", HttpService);
        RegisterObject("CollectionService", CollectionService);
    }

    private Node AddService(string name)
    {
        var service = new Node { Name = name };
        service.SetMeta("AltoriaService", true);
        service.SetMeta("LuauClassName", name);
        AddChild(service);
        return service;
    }

    public Node? GetService(string name)
    {
        return name.Trim().ToLowerInvariant() switch
        {
            "workspace" => Workspace,
            "players" => Players,
            "replicatedstorage" => ReplicatedStorage,
            "serverstorage" => ServerStorage,
            "serverscriptservice" => ServerScriptService,
            "starterplayer" => StarterPlayer,
            "startergui" => StarterGui,
            "lighting" => Lighting,
            "replicatedfirst" => ReplicatedFirst,
            "runservice" => RunService,
            "teams" => Teams,
            "soundservice" => SoundService,
            "tweenservice" => TweenService,
            "httpservice" => HttpService,
            "collectionservice" => CollectionService,
            _ => null
        };
    }

    public AltoriaRemoteEvent GetOrCreateRemoteEvent(string name)
    {
        if (_remoteEvents.TryGetValue(name, out var existing)) return existing;
        var remote = new AltoriaRemoteEvent
        {
            Name = SafeNodeName(name, "RemoteEvent"),
            SendToServer = payload => RemoteServerEvent?.Invoke(name, payload),
            SendToClient = payload => RemoteClientEvent?.Invoke(name, payload)
        };
        ReplicatedStorage.AddChild(remote);
        _remoteEvents[name] = remote;
        RegisterObject("RemoteEvent:" + name, remote);
        return remote;
    }

    public AltoriaPlayer AddPlayer(long userId, string displayName, bool localPlayer)
    {
        if (_playersById.TryGetValue(userId, out var prior))
        {
            if (localPlayer) LocalPlayer = prior;
            return prior;
        }

        var player = new AltoriaPlayer
        {
            Name = SafeNodeName(displayName, "Player_" + userId.ToString(CultureInfo.InvariantCulture)),
            UserId = userId,
            DisplayName = string.IsNullOrWhiteSpace(displayName) ? "Player" : displayName,
            IsLocalPlayer = localPlayer
        };
        Players.AddChild(player);
        _playersById[userId] = player;
        RegisterObject("Player:" + userId.ToString(CultureInfo.InvariantCulture), player);
        if (localPlayer) LocalPlayer = player;
        PlayerAdded?.Invoke(player);
        return player;
    }

    public CharacterBody3D SpawnCharacter(AltoriaPlayer player, Vector3 position)
    {
        if (player.Character != null)
            RemoveCharacter(player);

        var character = new CharacterBody3D
        {
            Name = "Character",
            Position = position,
            UpDirection = Vector3.Up,
            FloorSnapLength = 0.18f
        };
        var collider = new CollisionShape3D
        {
            Name = "BodyCollider",
            Shape = new CapsuleShape3D { Radius = 0.38f, Height = 1.8f },
            Position = new Vector3(0, 0.9f, 0)
        };
        character.AddChild(collider);

        var body = new MeshInstance3D
        {
            Name = "Body",
            Mesh = new CapsuleMesh { Radius = 0.38f, Height = 1.8f, RadialSegments = 20, Rings = 10 },
            Position = new Vector3(0, 0.9f, 0),
            MaterialOverride = new StandardMaterial3D { AlbedoColor = player.IsLocalPlayer ? new Color(0.20f, 0.68f, 0.96f) : new Color(0.90f, 0.62f, 0.27f), Roughness = 0.8f }
        };
        character.AddChild(body);
        var head = new MeshInstance3D
        {
            Name = "Head",
            Mesh = new SphereMesh { Radius = 0.27f, Height = 0.54f, RadialSegments = 16, Rings = 8 },
            Position = new Vector3(0, 1.96f, 0),
            MaterialOverride = new StandardMaterial3D { AlbedoColor = new Color(0.93f, 0.77f, 0.61f), Roughness = 0.85f }
        };
        character.AddChild(head);
        var humanoid = new Node { Name = "Humanoid" };
        humanoid.SetMeta("LuauClassName", "Humanoid");
        humanoid.SetMeta("Luau_Health", 100.0f);
        humanoid.SetMeta("Luau_MaxHealth", 100.0f);
        humanoid.SetMeta("Luau_WalkSpeed", 16.0f);
        humanoid.SetMeta("Luau_JumpPower", 50.0f);
        character.AddChild(humanoid);
        Workspace.AddChild(character);
        player.SetCharacter(character);
        RegisterObject("Character:" + player.UserId.ToString(CultureInfo.InvariantCulture), character);
        CharacterAdded?.Invoke(player, character);
        return character;
    }

    public void RemoveCharacter(AltoriaPlayer player)
    {
        var character = player.Character;
        if (character == null) return;
        CharacterRemoving?.Invoke(player, character);
        player.SetCharacter(null);
        _luauObjects.Remove("Character:" + player.UserId.ToString(CultureInfo.InvariantCulture));
        character.QueueFree();
    }

    public void RemovePlayer(long userId)
    {
        if (!_playersById.TryGetValue(userId, out var player)) return;
        RemoveCharacter(player);
        PlayerRemoving?.Invoke(player);
        _playersById.Remove(userId);
        _luauObjects.Remove("Player:" + userId.ToString(CultureInfo.InvariantCulture));
        if (LocalPlayer == player) LocalPlayer = null;
        player.QueueFree();
    }

    public AltoriaPlayer? FindPlayer(long userId) => _playersById.TryGetValue(userId, out var player) ? player : null;

    public void ReceiveRemoteEvent(string name, JsonElement payload)
    {
        var remote = GetOrCreateRemoteEvent(name);
        remote.ReceiveFromServer(payload);
        RemoteClientEvent?.Invoke(name, payload);
    }

    public string CreateLuauObjectId() => "luau_" + (++_nextObjectId).ToString(CultureInfo.InvariantCulture);

    public void RegisterGodotObject(string id, Node node)
    {
        if (string.IsNullOrWhiteSpace(id)) throw new ArgumentException("Object ID cannot be empty.", nameof(id));
        ArgumentNullException.ThrowIfNull(node);
        RegisterObject(id, node);
    }

    private void RegisterObject(string id, Node node)
    {
        _luauObjects[id] = node;
        node.SetMeta("LuauObjectId", id);
    }

    /// <summary>Clears the previous place while preserving the base viewport ground, lighting and camera.</summary>
    public void ClearGameContent()
    {
        foreach (var playerId in new List<long>(_playersById.Keys)) RemovePlayer(playerId);
        _remoteEvents.Clear();
        var roots = new Node[] { Workspace, Players, ReplicatedStorage, ServerStorage, ServerScriptService,
            StarterPlayer, StarterGui, Lighting, ReplicatedFirst, RunService, Teams, SoundService,
            TweenService, HttpService, CollectionService };
        foreach (var root in roots)
        {
            foreach (Node child in root.GetChildren())
            {
                if (root == Workspace && child.HasMeta("AltoriaPersistentSceneNode") && child.GetMeta("AltoriaPersistentSceneNode").AsBool())
                    continue;
                root.RemoveChild(child);
                UnregisterObjectTree(child);
                child.QueueFree();
            }
        }
        _luauObjects.Clear();
        RegisterObject("Workspace", Workspace);
        RegisterObject("Players", Players);
        RegisterObject("ReplicatedStorage", ReplicatedStorage);
        RegisterObject("ServerStorage", ServerStorage);
        RegisterObject("ServerScriptService", ServerScriptService);
        RegisterObject("StarterPlayer", StarterPlayer);
        RegisterObject("StarterGui", StarterGui);
        RegisterObject("Lighting", Lighting);
        RegisterObject("ReplicatedFirst", ReplicatedFirst);
        RegisterObject("RunService", RunService);
        RegisterObject("Teams", Teams);
        RegisterObject("SoundService", SoundService);
        RegisterObject("TweenService", TweenService);
        RegisterObject("HttpService", HttpService);
        RegisterObject("CollectionService", CollectionService);
    }

    /// <summary>Moves imported ATPF nodes under their real DataModel service nodes and registers stable IDs.</summary>
    public void ImportAtpfScene(Node3D importedRoot)
    {
        ArgumentNullException.ThrowIfNull(importedRoot);
        foreach (Node child in importedRoot.GetChildren())
        {
            if (child is not Node3D importedNode) continue;
            var serviceName = importedNode.GetMeta("LuauClassName", "").AsString();
            var service = GetService(serviceName);
            if (service == null) service = GetService(importedNode.Name.ToString());
            if (service != null)
            {
                var isServerOnly = ReferenceEquals(service, ServerStorage) || ReferenceEquals(service, ServerScriptService);
                var importedId = importedNode.GetMeta("LuauObjectId", "").AsString();
                if (!isServerOnly && !string.IsNullOrWhiteSpace(importedId)) RegisterObject(importedId, service);
                if (!isServerOnly)
                {
                    foreach (Node serviceChild in importedNode.GetChildren())
                    {
                        importedNode.RemoveChild(serviceChild);
                        service.AddChild(serviceChild);
                        RegisterImportedTree(serviceChild);
                    }
                }
                importedRoot.RemoveChild(importedNode);
                importedNode.QueueFree();
                continue;
            }

            importedRoot.RemoveChild(importedNode);
            Workspace.AddChild(importedNode);
            RegisterImportedTree(importedNode);
        }
        importedRoot.QueueFree();
    }

    private void RegisterImportedTree(Node node)
    {
        var id = node.GetMeta("LuauObjectId", "").AsString();
        if (!string.IsNullOrWhiteSpace(id)) _luauObjects[id] = node;
        foreach (Node child in node.GetChildren()) RegisterImportedTree(child);
    }

    public string BuildLuauSnapshotJson(string role, string eventName, AltoriaPlayer? eventPlayer = null, string remoteName = "", JsonElement eventPayload = default)
    {
        var services = new Dictionary<string, object?>
        {
            ["Workspace"] = DescribeNode(Workspace, 16),
            ["Players"] = DescribeNode(Players, 0),
            ["ReplicatedStorage"] = DescribeNode(ReplicatedStorage, 16),
            ["ServerStorage"] = DescribeNode(ServerStorage, 16),
            ["ServerScriptService"] = DescribeNode(ServerScriptService, 16),
            ["StarterPlayer"] = DescribeNode(StarterPlayer, 16),
            ["StarterGui"] = DescribeNode(StarterGui, 16),
            ["Lighting"] = DescribeNode(Lighting, 16),
            ["ReplicatedFirst"] = DescribeNode(ReplicatedFirst, 16),
            ["RunService"] = DescribeNode(RunService, 16),
            ["Teams"] = DescribeNode(Teams, 16),
            ["SoundService"] = DescribeNode(SoundService, 16),
            ["TweenService"] = DescribeNode(TweenService, 16),
            ["HttpService"] = DescribeNode(HttpService, 16),
            ["CollectionService"] = DescribeNode(CollectionService, 16)
        };
        var players = new List<object>();
        foreach (var player in _playersById.Values)
        {
            players.Add(new
            {
                id = "Player:" + player.UserId.ToString(CultureInfo.InvariantCulture),
                name = player.Name.ToString(),
                className = "Player",
                userId = player.UserId,
                displayName = player.DisplayName,
                isLocalPlayer = player.IsLocalPlayer,
                character = player.Character == null ? null : DescribeNode(player.Character, 2)
            });
        }
        object? payload = eventPayload.ValueKind == JsonValueKind.Undefined ? null : eventPayload.Clone();
        object? playerPayload = eventPlayer == null ? null : new
        {
            id = "Player:" + eventPlayer.UserId.ToString(CultureInfo.InvariantCulture),
            name = eventPlayer.Name.ToString(),
            className = "Player",
            userId = eventPlayer.UserId,
            displayName = eventPlayer.DisplayName,
            isLocalPlayer = eventPlayer.IsLocalPlayer,
            character = eventPlayer.Character == null ? null : DescribeNode(eventPlayer.Character, 2)
        };
        return JsonSerializer.Serialize(new
        {
            role,
            eventName,
            eventData = new { player = playerPayload, name = remoteName, payload },
            services,
            players,
            localPlayerId = LocalPlayer?.UserId,
            actionPrefix = "client_" + Guid.NewGuid().ToString("N")
        });
    }

    private object DescribeNode(Node node, int depth)
    {
        var id = node.GetMeta("LuauObjectId", "").AsString();
        if (string.IsNullOrWhiteSpace(id))
        {
            id = "node_" + node.GetInstanceId().ToString(CultureInfo.InvariantCulture);
            RegisterObject(id, node);
        }

        var metadataClass = node.GetMeta("LuauClassName", "").AsString();
        var className = node switch
        {
            AltoriaPlayer => "Player",
            AltoriaRemoteEvent => "RemoteEvent",
            _ when !string.IsNullOrWhiteSpace(metadataClass) => metadataClass,
            MeshInstance3D => "Part",
            Node3D => "Model",
            _ => "Folder"
        };
        var children = new List<object>();
        if (depth > 0)
        {
            foreach (Node child in node.GetChildren())
                children.Add(DescribeNode(child, depth - 1));
        }
        var descriptor = new Dictionary<string, object?>
        {
            ["id"] = id,
            ["name"] = node.Name.ToString(),
            ["className"] = className,
            ["children"] = children
        };
        if (node is Node3D spatial)
        {
            descriptor["position"] = new[] { spatial.Position.X, spatial.Position.Y, spatial.Position.Z };
            descriptor["rotation"] = new[] { spatial.RotationDegrees.X, spatial.RotationDegrees.Y, spatial.RotationDegrees.Z };
        }
        if (node is AltoriaPlayer player)
        {
            descriptor["userId"] = player.UserId;
            descriptor["displayName"] = player.DisplayName;
        }
        if (className == "Humanoid")
        {
            descriptor["Health"] = node.GetMeta("Luau_Health", 100.0f).AsSingle();
            descriptor["MaxHealth"] = node.GetMeta("Luau_MaxHealth", 100.0f).AsSingle();
            descriptor["WalkSpeed"] = node.GetMeta("Luau_WalkSpeed", 16.0f).AsSingle();
            descriptor["JumpPower"] = node.GetMeta("Luau_JumpPower", 50.0f).AsSingle();
        }
        var attributes = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
        foreach (var metaName in node.GetMetaList())
        {
            var key = metaName.ToString();
            const string prefix = "LuauAttributeJson_";
            if (!key.StartsWith(prefix, StringComparison.Ordinal)) continue;
            var attributeName = key[prefix.Length..];
            try
            {
                using var attributeDocument = JsonDocument.Parse(node.GetMeta(metaName).AsString());
                attributes[attributeName] = attributeDocument.RootElement.Clone();
            }
            catch (JsonException) { }
        }
        if (attributes.Count > 0) descriptor["attributes"] = attributes;
        var properties = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
        foreach (var metaName in node.GetMetaList())
        {
            var key = metaName.ToString();
            const string prefix = "LuauPropertyJson_";
            if (!key.StartsWith(prefix, StringComparison.Ordinal)) continue;
            try
            {
                using var propertyDocument = JsonDocument.Parse(node.GetMeta(metaName).AsString());
                properties[key[prefix.Length..]] = propertyDocument.RootElement.Clone();
            }
            catch (JsonException) { }
        }
        if (node.HasMeta("LuauSource"))
            properties["Source"] = JsonSerializer.SerializeToElement(node.GetMeta("LuauSource").AsString());
        if (properties.Count > 0) descriptor["properties"] = properties;
        return descriptor;
    }

    public bool ApplyLuauAction(JsonElement action)
    {
        var op = ReadString(action, "op");
        if (op == "remote_fire")
        {
            var eventName = ReadString(action, "name", "RemoteEvent");
            var payload = action.TryGetProperty("payload", out var remotePayload) ? remotePayload.Clone() : JsonDocument.Parse("null").RootElement.Clone();
            RemoteServerEvent?.Invoke(eventName, payload);
            return true;
        }
        if (op == "remote_broadcast")
        {
            var eventName = ReadString(action, "name", "RemoteEvent");
            var payload = action.TryGetProperty("payload", out var remotePayload) ? remotePayload.Clone() : JsonDocument.Parse("null").RootElement.Clone();
            RemoteClientEvent?.Invoke(eventName, payload);
            return true;
        }
        var id = ReadString(action, "id");
        if (string.IsNullOrWhiteSpace(id)) return false;

        if (op == "create")
        {
            var className = ReadString(action, "className", "Folder");
            Node node = className switch
            {
                "Part" or "MeshPart" or "SpawnLocation" => new MeshInstance3D { Mesh = new BoxMesh { Size = Vector3.One }, MaterialOverride = new StandardMaterial3D { AlbedoColor = new Color(0.68f, 0.48f, 0.88f) } },
                "Model" => new Node3D(),
                "RemoteEvent" => new AltoriaRemoteEvent(),
                _ => new Node()
            };
            node.Name = SafeNodeName(className, "Instance");
            node.SetMeta("LuauClassName", className);
            node.SetMeta("LuauObjectId", id);
            if (node is AltoriaRemoteEvent createdRemote)
            {
                var remoteName = node.Name.ToString();
                createdRemote.SendToServer = payload => RemoteServerEvent?.Invoke(remoteName, payload);
                createdRemote.SendToClient = payload => RemoteClientEvent?.Invoke(remoteName, payload);
                _remoteEvents[remoteName] = createdRemote;
            }
            _luauObjects[id] = node;
            return true;
        }
        if (!_luauObjects.TryGetValue(id, out var target)) return false;

        if (op == "set")
        {
            var property = ReadString(action, "property");
            if (!action.TryGetProperty("value", out var value)) return false;
            var previousName = target.Name.ToString();
            target.SetMeta("LuauPropertyJson_" + property, value.GetRawText());
            ApplyProperty(target, property, value);
            if (target is AltoriaRemoteEvent remote && property == "Name")
            {
                if (_remoteEvents.TryGetValue(previousName, out var previous) && previous == remote)
                    _remoteEvents.Remove(previousName);
                _luauObjects.Remove("RemoteEvent:" + previousName);
                var remoteName = target.Name.ToString();
                remote.SendToServer = payload => RemoteServerEvent?.Invoke(remoteName, payload);
                remote.SendToClient = payload => RemoteClientEvent?.Invoke(remoteName, payload);
                _remoteEvents[remoteName] = remote;
                RegisterObject("RemoteEvent:" + remoteName, remote);
            }
            return true;
        }
        if (op == "parent")
        {
            var parentId = ReadString(action, "parentId");
            if (parentId.Length == 0)
            {
                if (target.HasMeta("AltoriaService")) return false;
                target.GetParent()?.RemoveChild(target);
                return true;
            }
            if (!_luauObjects.TryGetValue(parentId, out var parent)) return false;
            if (ReferenceEquals(target, parent) || target.IsAncestorOf(parent)) return false;
            if (target.GetParent() == parent) return true;
            if (target.GetParent() != null) target.GetParent()!.RemoveChild(target);
            parent.AddChild(target);
            return true;
        }
        if (op == "set_attribute")
        {
            var attributeName = ReadString(action, "name");
            if (action.TryGetProperty("value", out var attributeValue))
                target.SetMeta("LuauAttributeJson_" + attributeName, attributeValue.GetRawText());
            return true;
        }
        if (op == "destroy")
        {
            if (target.HasMeta("AltoriaService") || ReferenceEquals(target, Workspace) || ReferenceEquals(target, Players))
                return false;
            UnregisterObjectTree(target);
            target.QueueFree();
            return true;
        }
        return false;
    }

    private void UnregisterObjectTree(Node node)
    {
        foreach (Node child in node.GetChildren())
            UnregisterObjectTree(child);

        var id = node.GetMeta("LuauObjectId", "").AsString();
        if (!string.IsNullOrWhiteSpace(id)) _luauObjects.Remove(id);
        if (node is AltoriaRemoteEvent remote)
        {
            var remoteName = remote.Name.ToString();
            if (_remoteEvents.TryGetValue(remoteName, out var registered) && registered == remote)
                _remoteEvents.Remove(remoteName);
            _luauObjects.Remove("RemoteEvent:" + remoteName);
        }
    }

    private static void ApplyProperty(Node target, string property, JsonElement value)
    {
        switch (property)
        {
            case "Name":
                target.Name = SafeNodeName(value.ValueKind == JsonValueKind.String ? value.GetString() : value.ToString(), "Instance");
                break;
            case "Position" when target is Node3D node3D:
                node3D.Position = ReadVector3(value, node3D.Position);
                break;
            case "Rotation" when target is Node3D:
            case "RotationDegrees" when target is Node3D:
                var rotated = (Node3D)target;
                rotated.RotationDegrees = ReadVector3(value, rotated.RotationDegrees);
                break;
            case "CFrame" when target is Node3D framed:
                var cframePosition = GetProperty(value, "Position");
                if (cframePosition.ValueKind != JsonValueKind.Undefined)
                    framed.Position = ReadVector3(cframePosition, framed.Position);
                break;
            case "Scale" when target is Node3D scalable:
                scalable.Scale = ReadVector3(value, scalable.Scale);
                break;
            case "Size" when target is MeshInstance3D meshInstance && meshInstance.Mesh is BoxMesh box:
                box.Size = ReadVector3(value, box.Size);
                break;
            case "Anchored" when target is MeshInstance3D:
                // The compact client runtime has static world parts by default.
                // Dynamic physics bodies are not synthesized from this property yet.
                target.SetMeta("Luau_Anchored", value.ValueKind == JsonValueKind.True);
                break;
            case "Color" when target is MeshInstance3D colored:
                if (TryReadColor(value, out var color))
                    colored.MaterialOverride = new StandardMaterial3D { AlbedoColor = color, Roughness = 0.8f };
                break;
            case "Source":
                target.SetMeta("LuauSource", value.ValueKind == JsonValueKind.String ? value.GetString() : value.ToString());
                break;
            case "Health" when target.GetMeta("LuauClassName", "").AsString() == "Humanoid":
            case "MaxHealth" when target.GetMeta("LuauClassName", "").AsString() == "Humanoid":
            case "WalkSpeed" when target.GetMeta("LuauClassName", "").AsString() == "Humanoid":
            case "JumpPower" when target.GetMeta("LuauClassName", "").AsString() == "Humanoid":
                target.SetMeta("Luau_" + property, ReadFloat(value, 0));
                break;
            default:
                target.SetMeta("Luau_" + property, value.ToString());
                break;
        }
    }

    private static Vector3 ReadVector3(JsonElement value, Vector3 fallback)
    {
        if (value.ValueKind == JsonValueKind.Array && value.GetArrayLength() >= 3)
            return new Vector3(ReadFloat(value[0], fallback.X), ReadFloat(value[1], fallback.Y), ReadFloat(value[2], fallback.Z));
        if (value.ValueKind == JsonValueKind.Object)
            return new Vector3(ReadFloat(GetProperty(value, "x"), fallback.X), ReadFloat(GetProperty(value, "y"), fallback.Y), ReadFloat(GetProperty(value, "z"), fallback.Z));
        return fallback;
    }

    private static bool TryReadColor(JsonElement value, out Color color)
    {
        color = Colors.White;
        if (value.ValueKind != JsonValueKind.Object) return false;
        color = new Color(ReadFloat(GetProperty(value, "r"), 1), ReadFloat(GetProperty(value, "g"), 1), ReadFloat(GetProperty(value, "b"), 1), ReadFloat(GetProperty(value, "a"), 1));
        return true;
    }

    private static float ReadFloat(JsonElement value, float fallback) => value.ValueKind == JsonValueKind.Number && value.TryGetSingle(out var number) && float.IsFinite(number) ? number : fallback;
    private static JsonElement GetProperty(JsonElement value, string name) => value.ValueKind == JsonValueKind.Object && value.TryGetProperty(name, out var result) ? result : default;
    private static string ReadString(JsonElement value, string name, string fallback = "") => value.ValueKind == JsonValueKind.Object && value.TryGetProperty(name, out var result) && result.ValueKind == JsonValueKind.String ? result.GetString() ?? fallback : fallback;
    private static string SafeNodeName(string? value, string fallback) => string.IsNullOrWhiteSpace(value) ? fallback : value.Trim().Replace("/", "_").Replace("\\", "_");
}

public sealed partial class AltoriaPlayer : Node
{
    public long UserId { get; internal set; }
    public string DisplayName { get; internal set; } = "Player";
    public bool IsLocalPlayer { get; internal set; }
    public CharacterBody3D? Character { get; private set; }
    public event Action<CharacterBody3D>? CharacterAdded;
    public event Action<CharacterBody3D>? CharacterRemoving;

    internal void SetCharacter(CharacterBody3D? character)
    {
        if (Character != null && character == null) CharacterRemoving?.Invoke(Character);
        Character = character;
        if (character != null) CharacterAdded?.Invoke(character);
    }
}

public sealed partial class AltoriaRemoteEvent : Node
{
    public event Action<JsonElement>? OnClientEvent;
    public event Action<JsonElement>? OnServerEvent;
    internal Action<JsonElement>? SendToServer { get; set; }
    internal Action<JsonElement>? SendToClient { get; set; }

    public void FireServer(JsonElement payload)
    {
        OnServerEvent?.Invoke(payload);
        SendToServer?.Invoke(payload);
    }

    public void FireClient(JsonElement payload)
    {
        OnClientEvent?.Invoke(payload);
        SendToClient?.Invoke(payload);
    }

    public void ReceiveFromServer(JsonElement payload) => OnClientEvent?.Invoke(payload);
}

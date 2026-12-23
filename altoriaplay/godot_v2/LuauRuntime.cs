#nullable enable
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace AltoriaPlay;

public sealed record LuauBridgeResult(bool Ok, string Output, IReadOnlyList<JsonElement> Actions);

/// <summary>
/// Host adapter for the official Luau CLI. A small Roblox-inspired host prelude
/// exposes DataModel services, Instance, signals, Vector3/Color3 and RemoteEvent.
/// The CLI is intentionally kept out-of-process; it must be installed separately.
/// </summary>
public static class LuauRuntime
{
    private const int MaxSourceBytes = 1024 * 1024;
    private const int MaxOutputChars = 256_000;
    private const string ActionPrefix = "__ALTORIA_ACTION__";
    private const string LogPrefix = "[Luau] ";

    public static string? ResolveExecutable()
    {
        var configured = Environment.GetEnvironmentVariable("ALTORIAPLAY_LUAU_EXECUTABLE");
        if (!string.IsNullOrWhiteSpace(configured) && File.Exists(configured)) return configured;

        var executableName = OperatingSystem.IsWindows() ? "luau.exe" : "luau";
        var path = Environment.GetEnvironmentVariable("PATH") ?? "";
        foreach (var directory in path.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries))
        {
            var candidate = Path.Combine(directory.Trim('"'), executableName);
            if (File.Exists(candidate)) return candidate;
        }
        return null;
    }

    public static Task<(bool Ok, string Output)> RunAsync(string source, CancellationToken cancellationToken = default) =>
        RunProcessAsync(source, cancellationToken);

    public static async Task<LuauBridgeResult> RunWithContextAsync(
        string source,
        string contextJson,
        CancellationToken cancellationToken = default)
    {
        if (Encoding.UTF8.GetByteCount(source) > MaxSourceBytes)
            return new LuauBridgeResult(false, "El script supera el límite de 1 MiB.", Array.Empty<JsonElement>());

        JsonElement context;
        try
        {
            using var document = JsonDocument.Parse(string.IsNullOrWhiteSpace(contextJson) ? "{}" : contextJson);
            context = document.RootElement.Clone();
        }
        catch (JsonException ex)
        {
            return new LuauBridgeResult(false, "Contexto DataModel no válido: " + ex.Message, Array.Empty<JsonElement>());
        }

        var wrapped = BuildHostScript(source, context);
        var result = await RunProcessAsync(wrapped, cancellationToken);
        var actions = new List<JsonElement>();
        var output = new StringBuilder();
        foreach (var line in result.Output.Split('\n'))
        {
            var trimmed = line.TrimEnd('\r');
            if (trimmed.StartsWith(ActionPrefix, StringComparison.Ordinal))
            {
                try
                {
                    using var actionDoc = JsonDocument.Parse(trimmed[ActionPrefix.Length..]);
                    actions.Add(actionDoc.RootElement.Clone());
                }
                catch (JsonException)
                {
                    output.AppendLine("[AltoriaPlay] Se ignoró una acción Luau mal formada.");
                }
            }
            else if (!string.IsNullOrWhiteSpace(trimmed))
            {
                output.AppendLine(trimmed.StartsWith(LogPrefix, StringComparison.Ordinal) ? trimmed : LogPrefix + trimmed);
            }
        }
        return new LuauBridgeResult(result.Ok, output.ToString().TrimEnd(), actions);
    }

    private static async Task<(bool Ok, string Output)> RunProcessAsync(string source, CancellationToken cancellationToken)
    {
        var executable = ResolveExecutable();
        if (executable == null)
            return (false, "No se encontró el ejecutable `luau`. Instálalo y establece ALTORIAPLAY_LUAU_EXECUTABLE o añádelo a PATH.");

        var workDir = Path.Combine(Path.GetTempPath(), "AltoriaPlayLuau");
        Directory.CreateDirectory(workDir);
        var scriptPath = Path.Combine(workDir, $"script_{Guid.NewGuid():N}.luau");
        await File.WriteAllTextAsync(scriptPath, source, new UTF8Encoding(false), cancellationToken);

        try
        {
            using var process = new Process
            {
                StartInfo = new ProcessStartInfo
                {
                    FileName = executable,
                    WorkingDirectory = workDir,
                    UseShellExecute = false,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    CreateNoWindow = true
                }
            };
            process.StartInfo.ArgumentList.Add(scriptPath);
            if (!process.Start()) return (false, "No se pudo iniciar Luau.");

            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(TimeSpan.FromSeconds(15));
            var stdoutTask = process.StandardOutput.ReadToEndAsync(timeout.Token);
            var stderrTask = process.StandardError.ReadToEndAsync(timeout.Token);
            try
            {
                await process.WaitForExitAsync(timeout.Token);
            }
            catch (OperationCanceledException)
            {
                try { process.Kill(entireProcessTree: true); } catch { }
                return (false, "La ejecución de Luau superó el límite de 15 segundos o fue cancelada.");
            }

            var output = (await stdoutTask) + (await stderrTask);
            if (output.Length > MaxOutputChars) output = output[..MaxOutputChars] + "\n[Salida truncada]";
            return (process.ExitCode == 0, output.Trim());
        }
        catch (Exception ex)
        {
            return (false, "Error ejecutando Luau: " + ex.Message);
        }
        finally
        {
            try { File.Delete(scriptPath); } catch { }
        }
    }

    private static string BuildHostScript(string userSource, JsonElement context)
    {
        var snapshot = ToLuaLiteral(context);
        var contextMarker = "__ALTORIA_CONTEXT_" + Guid.NewGuid().ToString("N") + "__";
        var sourceMarker = "__ALTORIA_USER_SOURCE_" + Guid.NewGuid().ToString("N") + "__";
        return HostPrelude.Replace("__ALTORIA_CONTEXT__", contextMarker, StringComparison.Ordinal)
            .Replace("__ALTORIA_USER_SOURCE__", sourceMarker, StringComparison.Ordinal)
            .Replace(contextMarker, snapshot, StringComparison.Ordinal)
            .Replace(sourceMarker, LuaQuote(userSource), StringComparison.Ordinal);
    }

    private static string ToLuaLiteral(JsonElement value)
    {
        return value.ValueKind switch
        {
            JsonValueKind.Null or JsonValueKind.Undefined => "nil",
            JsonValueKind.True => "true",
            JsonValueKind.False => "false",
            JsonValueKind.String => LuaQuote(value.GetString() ?? ""),
            JsonValueKind.Number => value.GetRawText(),
            JsonValueKind.Array => "{" + string.Join(",", value.EnumerateArray().Select(ToLuaLiteral)) + "}",
            JsonValueKind.Object => "{" + string.Join(",", value.EnumerateObject().Select(p => "[" + LuaQuote(p.Name) + "]=" + ToLuaLiteral(p.Value))) + "}",
            _ => "nil"
        };
    }

    private static string LuaQuote(string value)
    {
        var result = new StringBuilder(value.Length + 2).Append('"');
        foreach (var ch in value)
        {
            result.Append(ch switch
            {
                '\\' => "\\\\",
                '"' => "\\\"",
                '\n' => "\\n",
                '\r' => "\\r",
                '\t' => "\\t",
                '\0' => "\\0",
                _ => ch.ToString()
            });
        }
        return result.Append('"').ToString();
    }

    private const string HostPrelude = @"
local __nativePrint = print
local __snapshot = __ALTORIA_CONTEXT__
local __objectCounter = 0

local function __jsonString(value)
    local out = {'""'}
    for i = 1, #value do
        local b = string.byte(value, i)
        if b == 34 then table.insert(out, '\\""')
        elseif b == 92 then table.insert(out, '\\\\')
        elseif b == 8 then table.insert(out, '\\b')
        elseif b == 9 then table.insert(out, '\\t')
        elseif b == 10 then table.insert(out, '\\n')
        elseif b == 12 then table.insert(out, '\\f')
        elseif b == 13 then table.insert(out, '\\r')
        elseif b < 32 then table.insert(out, string.format('\\u%04x', b))
        else table.insert(out, string.char(b)) end
    end
    table.insert(out, '""')
    return table.concat(out)
end

local function __json(value, seen)
    local kind = type(value)
    if value == nil then return 'null' end
    if kind == 'boolean' or kind == 'number' then return tostring(value) end
    if kind == 'string' then return __jsonString(value) end
    if kind ~= 'table' then return __jsonString(tostring(value)) end
    seen = seen or {}
    if seen[value] then return 'null' end
    seen[value] = true
    local count, maxIndex = 0, 0
    for k in pairs(value) do
        if type(k) == 'number' and k >= 1 and math.floor(k) == k then
            count += 1
            if k > maxIndex then maxIndex = k end
        end
    end
    local parts = {}
    if count > 0 and count == maxIndex then
        for i = 1, maxIndex do table.insert(parts, __json(value[i], seen)) end
        seen[value] = nil
        return '[' .. table.concat(parts, ',') .. ']'
    end
    local keys = {}
    for k in pairs(value) do
        if type(k) == 'string' and string.sub(k, 1, 2) ~= '__' then table.insert(keys, k) end
    end
    table.sort(keys)
    for _, k in ipairs(keys) do
        table.insert(parts, __jsonString(k) .. ':' .. __json(value[k], seen))
    end
    seen[value] = nil
    return '{' .. table.concat(parts, ',') .. '}'
end

local function __emit(op, data)
    data = data or {}
    data.op = op
    __nativePrint('__ALTORIA_ACTION__' .. __json(data))
end

print = function(...)
    local values = {}
    for i = 1, select('#', ...) do values[i] = tostring(select(i, ...)) end
    __nativePrint('[Luau] ' .. table.concat(values, '\t'))
end
warn = function(...)
    local values = {}
    for i = 1, select('#', ...) do values[i] = tostring(select(i, ...)) end
    __nativePrint('[Luau] WARN: ' .. table.concat(values, '\t'))
end

local function __signal()
    local handlers = {}
    local signal = {}
    function signal:Connect(callback)
        assert(type(callback) == 'function', 'Connect expects a function')
        local connection = {Connected = true}
        function connection:Disconnect() self.Connected = false end
        table.insert(handlers, {callback = callback, connection = connection})
        return connection
    end
    function signal:Once(callback)
        local connection
        connection = self:Connect(function(...)
            if connection then connection:Disconnect() end
            callback(...)
        end)
        return connection
    end
    function signal:Fire(...)
        for _, entry in ipairs(handlers) do
            if entry.connection.Connected then
                local ok, err = pcall(entry.callback, ...)
                if not ok then warn(err) end
            end
        end
    end
    function signal:Wait()
        error('Signal:Wait is not available in the one-shot CLI host; use Connect.')
    end
    return signal
end

local __hydrate

local function __object(id, className, name, hydrate)
    local props = {Name = name or className, ClassName = className}
    local children = {}
    local object = {__id = id, __class = className, __props = props, __children = children}
    local methods = {}
    object.__methods = methods
    function methods:GetChildren() return children end
    function methods:GetDescendants()
        local result = {}
        local function visit(parent)
            for _, child in ipairs(parent.__children) do
                table.insert(result, child)
                visit(child)
            end
        end
        visit(self)
        return result
    end
    function methods:FindFirstChild(childName)
        for _, child in ipairs(children) do if child.Name == childName then return child end end
        return nil
    end
    function methods:WaitForChild(childName) return self:FindFirstChild(childName) end
    function methods:IsA(wanted)
        if self.ClassName == wanted then return true end
        if wanted == 'BasePart' then return self.ClassName == 'Part' or self.ClassName == 'MeshPart' or self.ClassName == 'SpawnLocation' end
        if wanted == 'Instance' then return true end
        if wanted == 'PVInstance' then return self.ClassName == 'Part' or self.ClassName == 'MeshPart' or self.ClassName == 'Model' end
        return false
    end
    function methods:GetFullName()
        local parent = self.Parent
        if parent then return parent:GetFullName() .. '.' .. self.Name end
        return self.Name
    end
    function methods:GetAttribute(key)
        if not self.__attributes then return nil end
        return self.__attributes[key]
    end
    function methods:GetAttributes() return self.__attributes or {} end
    function methods:SetAttribute(key, value)
        self.__attributes = self.__attributes or {}
        self.__attributes[key] = value
        __emit('set_attribute', {id = self.__id, name = key, value = value})
    end
    function methods:GetPropertyChangedSignal(property)
        local signals = rawget(self, '__propertySignals') or {}
        rawset(self, '__propertySignals', signals)
        signals[property] = signals[property] or __signal()
        return signals[property]
    end
    function methods:FindFirstChildOfClass(className)
        for _, child in ipairs(children) do if child.ClassName == className then return child end end
        return nil
    end
    function methods:FindFirstChildWhichIsA(className) return self:FindFirstChildOfClass(className) end
    function methods:ClearAllChildren()
        local copy = table.clone(children)
        for _, child in ipairs(copy) do child:Destroy() end
        table.clear(children)
    end
    function methods:IsDescendantOf(ancestor)
        local parent = self.Parent
        while parent do if parent == ancestor then return true end; parent = parent.Parent end
        return false
    end
    function methods:Destroy() __emit('destroy', {id = self.__id}) end
    function methods:Clone()
        local copy = __object('clone_' .. tostring(__objectCounter + 1), self.ClassName, self.Name)
        for key, value in pairs(self.__props) do if key ~= 'Parent' then copy.__props[key] = value end end
        __emit('create', {id = copy.__id, className = copy.ClassName})
        return copy
    end
    setmetatable(object, {
        __index = function(self, key)
            if methods[key] then return methods[key] end
            if key == 'Parent' then return rawget(self, '__parent') end
            if key == 'Changed' then rawset(self, '__changed', rawget(self, '__changed') or __signal()); return rawget(self, '__changed') end
            return props[key]
        end,
        __newindex = function(self, key, value)
            if string.sub(tostring(key), 1, 2) == '__' then rawset(self, key, value); return end
            if key == 'Parent' then
                local oldParent = rawget(self, '__parent')
                if oldParent then
                    for i, child in ipairs(oldParent.__children) do if child == self then table.remove(oldParent.__children, i); break end end
                end
                rawset(self, '__parent', value)
                if value then table.insert(value.__children, self) end
                __emit('parent', {id = self.__id, parentId = value and value.__id or ''})
                return
            end
            props[key] = value
            __emit('set', {id = self.__id, property = tostring(key), value = value})
            local changed = rawget(self, '__changed')
            if changed then changed:Fire(tostring(key)) end
            local signals = rawget(self, '__propertySignals')
            if signals and signals[key] then signals[key]:Fire() end
        end
    })
    if hydrate and type(hydrate.children) == 'table' then
        for _, childData in ipairs(hydrate.children) do
            local child = __hydrate and __hydrate(childData) or __object(childData.id, childData.className, childData.name, childData)
            rawset(child, '__parent', object)
            table.insert(children, child)
        end
    end
    return object
end

local function __remote(object)
    object.__props.OnServerEvent = __signal()
    object.__props.OnClientEvent = __signal()
    local methods = object.__methods
    methods.FireServer = function(self, payload)
        __emit('remote_fire', {name = self.Name, payload = payload})
    end
    methods.FireClient = function(self, player, payload)
        __emit('remote_broadcast', {name = self.Name, payload = payload, userId = player and player.UserId or 0})
    end
    methods.FireAllClients = function(self, payload)
        __emit('remote_broadcast', {name = self.Name, payload = payload})
    end
    return object
end

local Vector3 = {}
local function __vector3(x, y, z)
    x, y, z = x or 0, y or 0, z or 0
    return setmetatable({__type = 'Vector3', x = x, y = y, z = z, X = x, Y = y, Z = z}, {
        __index = function(v, key)
            if key == 'Magnitude' then return math.sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z) end
            if key == 'Unit' then
                local magnitude = math.sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z)
                if magnitude == 0 then return __vector3(0, 0, 0) end
                return __vector3(v.X / magnitude, v.Y / magnitude, v.Z / magnitude)
            end
            if key == 'Dot' then return function(a, b) return a.X * b.X + a.Y * b.Y + a.Z * b.Z end end
            if key == 'Cross' then return function(a, b) return __vector3(a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X) end end
            if key == 'Lerp' then return function(a, b, alpha) return a + (b - a) * alpha end end
        end,
        __add = function(a, b) return __vector3(a.X + b.X, a.Y + b.Y, a.Z + b.Z) end,
        __sub = function(a, b) return __vector3(a.X - b.X, a.Y - b.Y, a.Z - b.Z) end,
        __unm = function(a) return __vector3(-a.X, -a.Y, -a.Z) end,
        __mul = function(a, b)
            if type(a) == 'number' then return __vector3(a * b.X, a * b.Y, a * b.Z) end
            if type(b) == 'number' then return __vector3(a.X * b, a.Y * b, a.Z * b) end
            return __vector3(a.X * b.X, a.Y * b.Y, a.Z * b.Z)
        end,
        __div = function(a, b) return __vector3(a.X / b, a.Y / b, a.Z / b) end,
        __eq = function(a, b) return a.X == b.X and a.Y == b.Y and a.Z == b.Z end,
        __tostring = function(v) return string.format('%g, %g, %g', v.X, v.Y, v.Z) end
    })
end
function Vector3.new(x, y, z) return __vector3(x, y, z) end
Vector3.zero = Vector3.new(0, 0, 0)
Vector3.one = Vector3.new(1, 1, 1)
Vector3.up = Vector3.new(0, 1, 0)
Vector3.xAxis = Vector3.new(1, 0, 0)
Vector3.yAxis = Vector3.new(0, 1, 0)
Vector3.zAxis = Vector3.new(0, 0, 1)
Vector3.new = Vector3.new
local Color3 = {}
function Color3.new(r, g, b)
    r, g, b = r or 0, g or 0, b or 0
    return {__type = 'Color3', r = r, g = g, b = b, a = 1, R = r, G = g, B = b}
end
function Color3.fromRGB(r, g, b) return Color3.new((r or 0) / 255, (g or 0) / 255, (b or 0) / 255) end

local CFrame = {}
local function __cframe(position)
    position = position or Vector3.zero
    return setmetatable({__type = 'CFrame', Position = position, p = position, X = position.X, Y = position.Y, Z = position.Z}, {
        __index = function(frame, key)
            if key == 'Position' or key == 'p' then return frame.Position end
            if key == 'LookVector' then return Vector3.new(0, 0, -1) end
            if key == 'RightVector' then return Vector3.new(1, 0, 0) end
            if key == 'UpVector' then return Vector3.up end
        end,
        __mul = function(a, b)
            if type(b) == 'table' and b.__type == 'Vector3' then return a.Position + b end
            if type(b) == 'table' and b.__type == 'CFrame' then return __cframe(a.Position + b.Position) end
            error('CFrame multiplication expects a Vector3 or CFrame')
        end,
        __add = function(a, b) return __cframe(a.Position + b) end,
        __sub = function(a, b) return __cframe(a.Position - b) end
    })
end
function CFrame.new(x, y, z)
    if type(x) == 'table' and x.__type == 'Vector3' then return __cframe(x) end
    return __cframe(Vector3.new(x or 0, y or 0, z or 0))
end
function CFrame.Angles(rx, ry, rz) return __cframe(Vector3.zero) end
CFrame.identity = CFrame.new(0, 0, 0)

__hydrate = function(desc)
    local obj = __object(desc.id, desc.className, desc.name, desc)
    if desc.className == 'RemoteEvent' then __remote(obj) end
    if desc.className == 'Player' then
        obj.__props.CharacterAdded = __signal()
        obj.__props.CharacterRemoving = __signal()
    end
    for key, value in pairs(desc) do
        if key ~= 'id' and key ~= 'name' and key ~= 'className' and key ~= 'children' and key ~= 'position' and key ~= 'rotation' and key ~= 'attributes' and key ~= 'properties' and key ~= 'parentId' then
            obj.__props[key] = value
        end
    end
    -- Transform fields are serialized separately from editable ATPF properties.
    -- Expose Roblox-style Vector3/CFrame values rather than dropping them.
    if type(desc.position) == 'table' then
        obj.__props.Position = Vector3.new(desc.position[1] or desc.position.x or 0,
            desc.position[2] or desc.position.y or 0, desc.position[3] or desc.position.z or 0)
        obj.__props.CFrame = CFrame.new(obj.__props.Position)
    end
    if type(desc.rotation) == 'table' then
        obj.__props.Rotation = Vector3.new(desc.rotation[1] or desc.rotation.x or 0,
            desc.rotation[2] or desc.rotation.y or 0, desc.rotation[3] or desc.rotation.z or 0)
    end
    if type(desc.attributes) == 'table' then
        obj.__attributes = table.clone(desc.attributes)
    end
    if type(desc.properties) == 'table' then
        for key, value in pairs(desc.properties) do
            local propertyName = key
            if propertyName == 'source' then propertyName = 'Source' end
            if propertyName == 'position' and type(value) == 'table' then
                obj.__props.Position = Vector3.new(value[1] or value.x or 0, value[2] or value.y or 0, value[3] or value.z or 0)
            elseif propertyName == 'rotation' and type(value) == 'table' then
                obj.__props.Rotation = Vector3.new(value[1] or value.x or 0, value[2] or value.y or 0, value[3] or value.z or 0)
            else
                obj.__props[propertyName] = value
            end
        end
    end
    if type(desc.attributes) == 'table' then obj.__attributes = table.clone(desc.attributes) end
    if desc.position then
        local x, y, z = desc.position[1], desc.position[2], desc.position[3]
        obj.__props.Position = Vector3.new(x, y, z)
    end
    if desc.rotation then
        local x, y, z = desc.rotation[1], desc.rotation[2], desc.rotation[3]
        obj.__props.Rotation = Vector3.new(x, y, z)
    end
    return obj
end

local __services = {}
for name, desc in pairs(__snapshot.services or {}) do
    local serverOnly = name == 'ServerStorage' or name == 'ServerScriptService'
    if not (__snapshot.role == 'client' and serverOnly) then
        __services[name] = __hydrate(desc)
    end
end
local game = {Name = 'game'}
function game:GetService(name)
    if __snapshot.role == 'client' and (name == 'ServerStorage' or name == 'ServerScriptService') then
        error(name .. ' is not accessible from a client script')
    end
    local service = __services[name]
    assert(service, 'Unknown DataModel service: ' .. tostring(name))
    return service
end
function game:FindService(name)
    if __snapshot.role == 'client' and (name == 'ServerStorage' or name == 'ServerScriptService') then return nil end
    return __services[name]
end
function game:GetChildren()
    local result = {}
    for _, service in pairs(__services) do table.insert(result, service) end
    return result
end
function game:FindFirstChild(name) return __services[name] end
function game:GetDescendants()
    local result = {}
    for _, service in pairs(__services) do table.insert(result, service); for _, child in ipairs(service:GetDescendants()) do table.insert(result, child) end end
    return result
end
for name, service in pairs(__services) do game[name] = service end
workspace = __services.Workspace
Players = __services.Players
local ReplicatedStorage = __services.ReplicatedStorage
local ServerStorage = __services.ServerStorage
local ServerScriptService = __services.ServerScriptService
local StarterPlayer = __services.StarterPlayer
local StarterGui = __services.StarterGui
local Lighting = __services.Lighting
local ReplicatedFirst = __services.ReplicatedFirst
local RunService = __services.RunService
local Teams = __services.Teams
local SoundService = __services.SoundService
local TweenService = __services.TweenService
local HttpService = __services.HttpService
local CollectionService = __services.CollectionService
if RunService then
    RunService.__methods.IsServer = function() return __snapshot.role == 'server' end
    RunService.__methods.IsClient = function() return __snapshot.role == 'client' end
    RunService.__methods.IsRunning = function() return true end
end

local function __addPlayerSignals()
    Players.PlayerAdded = __signal()
    Players.PlayerRemoving = __signal()
    Players.CharacterAdded = __signal()
    Players.CharacterRemoving = __signal()
    function Players:GetPlayers()
        local result = {}
        for _, child in ipairs(self:GetChildren()) do if child.ClassName == 'Player' then table.insert(result, child) end end
        return result
    end
    function Players:GetPlayerByUserId(userId)
        for _, player in ipairs(self:GetPlayers()) do if player.UserId == userId then return player end end
        return nil
    end
    function Players:GetPlayerFromCharacter(character)
        for _, player in ipairs(self:GetPlayers()) do if player.Character == character then return player end end
        return nil
    end
    Players.LocalPlayer = nil
    for _, playerData in ipairs(__snapshot.players or {}) do
        local player = __hydrate(playerData)
        player.__props.UserId = playerData.userId
        player.__props.DisplayName = playerData.displayName
        player.__props.Character = playerData.character and __hydrate(playerData.character) or nil
        player.__props.CharacterAdded = player.__props.CharacterAdded or __signal()
        player.__props.CharacterRemoving = player.__props.CharacterRemoving or __signal()
        rawset(player, '__parent', Players)
        table.insert(Players.__children, player)
        if playerData.isLocalPlayer then Players.LocalPlayer = player end
    end
    if __snapshot.localPlayerId then
        for _, player in ipairs(Players:GetPlayers()) do
            if player.UserId == __snapshot.localPlayerId then Players.LocalPlayer = player; break end
        end
    end
end
__addPlayerSignals()

local Instance = {}
function Instance.new(className)
    __objectCounter += 1
    local id = 'luau_' .. tostring(__snapshot.actionPrefix or 'session') .. '_' .. tostring(__objectCounter)
    local obj = __object(id, className, className)
    if className == 'RemoteEvent' then __remote(obj) end
    __emit('create', {id = id, className = className})
    return obj
end

local __nativeRequire = require
local __moduleCache = {}
function require(module)
    if type(module) == 'table' and module.ClassName == 'ModuleScript' then
        if __moduleCache[module] ~= nil then return __moduleCache[module] end
        local loader, err = loadstring(module.Source or '', '@' .. tostring(module.Name))
        if not loader then error(err) end
        local ok, result = pcall(loader)
        if not ok then error(result) end
        if result == nil then result = true end
        __moduleCache[module] = result
        return result
    end
    if __nativeRequire then return __nativeRequire(module) end
    error('require expects a ModuleScript instance')
end

HttpService.__methods.JSONEncode = function(_, value) return __json(value) end
HttpService.__methods.JSONDecode = function() error('JSONDecode is not provided by the compact Luau host') end
game.HttpService = HttpService

local task = {}
function task.spawn(fn, ...) return fn(...) end
function task.defer(fn, ...) return fn(...) end
function task.delay(_, fn, ...) return fn(...) end
function task.wait(seconds) return seconds or 0 end
wait = task.wait

local script = __object('Script:current', 'Script', 'Script')
local context = __snapshot
local eventName = context.eventName or ''
local eventData = context.eventData or {}
local __userSource = __ALTORIA_USER_SOURCE__
script.__props.Source = __userSource

-- loadstring creates a separate chunk, so export this host's API into the
-- Luau global environment before executing user code.
_G.game = game
_G.workspace = workspace
_G.Players = Players
_G.ReplicatedStorage = ReplicatedStorage
_G.ServerStorage = ServerStorage
_G.ServerScriptService = ServerScriptService
_G.StarterPlayer = StarterPlayer
_G.StarterGui = StarterGui
_G.Lighting = Lighting
_G.ReplicatedFirst = ReplicatedFirst
_G.RunService = RunService
_G.Teams = Teams
_G.SoundService = SoundService
_G.TweenService = TweenService
_G.HttpService = HttpService
_G.CollectionService = CollectionService
_G.Instance = Instance
_G.Vector3 = Vector3
_G.Color3 = Color3
_G.CFrame = CFrame
_G.task = task
_G.script = script
_G.context = context
_G.eventName = eventName
_G.eventData = eventData
_G.typeof = function(value)
    if type(value) == 'table' then
        if value.__type then return value.__type end
        if value.__class then return value.__class end
    end
    return type(value)
end

local __userChunk, __compileError = loadstring(__userSource, '@AltoriaPlayScript')
if not __userChunk then error(__compileError) end
local __ok, __result = pcall(__userChunk)
if not __ok then error(__result) end

local function __dispatch()
    local player = nil
    if eventData.player then
        local wantedId = eventData.player.userId
        for _, candidate in ipairs(Players:GetPlayers()) do
            if candidate.UserId == wantedId then player = candidate; break end
        end
        if not player then
            player = __hydrate(eventData.player)
            player.__props.UserId = eventData.player.userId
            player.__props.DisplayName = eventData.player.displayName
            player.__props.Character = eventData.player.character and __hydrate(eventData.player.character) or nil
            player.__props.CharacterAdded = player.__props.CharacterAdded or __signal()
            player.__props.CharacterRemoving = player.__props.CharacterRemoving or __signal()
            rawset(player, '__parent', Players)
            table.insert(Players.__children, player)
        end
    end
    if eventName == 'PlayerAdded' then Players.PlayerAdded:Fire(player)
    elseif eventName == 'PlayerRemoving' then Players.PlayerRemoving:Fire(player)
    elseif eventName == 'CharacterAdded' then
        if player and player.CharacterAdded then player.CharacterAdded:Fire(player.Character) end
        Players.CharacterAdded:Fire(player, player and player.Character or nil)
    elseif eventName == 'CharacterRemoving' then
        if player and player.CharacterRemoving then player.CharacterRemoving:Fire(player.Character) end
        Players.CharacterRemoving:Fire(player, player and player.Character or nil)
    elseif eventName == 'RemoteEvent' then
        local remote = ReplicatedStorage:FindFirstChild(eventData.name or 'RemoteEvent')
        if remote and remote.OnServerEvent then remote.OnServerEvent:Fire(player, eventData.payload) end
        if remote and remote.OnClientEvent then remote.OnClientEvent:Fire(eventData.payload) end
    end
end
__dispatch()
";
}

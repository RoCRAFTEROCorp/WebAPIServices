#nullable enable
using System;
using System.Text.Json;
using Godot;

namespace AltoriaPlay.Formats;

internal static class AltoriaFormatJson
{
    public static JsonElement Get(JsonElement element, string name)
    {
        if (element.ValueKind != JsonValueKind.Object) return default;
        foreach (var property in element.EnumerateObject())
            if (string.Equals(property.Name, name, StringComparison.OrdinalIgnoreCase)) return property.Value;
        return default;
    }

    public static string String(JsonElement element, string name, string fallback = "")
    {
        var value = Get(element, name);
        return value.ValueKind == JsonValueKind.String ? value.GetString() ?? fallback : fallback;
    }

    public static float Number(JsonElement element, string name, float fallback = 0f)
    {
        var value = Get(element, name);
        return value.ValueKind == JsonValueKind.Number && value.TryGetSingle(out var number) && float.IsFinite(number) ? number : fallback;
    }

    public static int Integer(JsonElement element, string name, int fallback = 0)
    {
        var value = Get(element, name);
        return value.ValueKind == JsonValueKind.Number && value.TryGetInt32(out var number) ? number : fallback;
    }

    public static bool Boolean(JsonElement element, string name, bool fallback = false)
    {
        var value = Get(element, name);
        return value.ValueKind is JsonValueKind.True or JsonValueKind.False ? value.GetBoolean() : fallback;
    }

    public static Vector3 Vector3(JsonElement element, string name, Vector3 fallback)
    {
        var value = Get(element, name);
        if (value.ValueKind == JsonValueKind.Array && value.GetArrayLength() >= 3)
            return new Vector3(Read(value[0], fallback.X), Read(value[1], fallback.Y), Read(value[2], fallback.Z));
        if (value.ValueKind == JsonValueKind.Object)
            return new Vector3(Read(Get(value, "x"), fallback.X), Read(Get(value, "y"), fallback.Y), Read(Get(value, "z"), fallback.Z));
        return fallback;
    }

    public static Color Color(JsonElement element, string name, Color fallback)
    {
        var value = Get(element, name);
        if (value.ValueKind == JsonValueKind.Array && value.GetArrayLength() >= 3)
            return new Color(Read(value[0], fallback.R), Read(value[1], fallback.G), Read(value[2], fallback.B), value.GetArrayLength() >= 4 ? Read(value[3], fallback.A) : fallback.A);
        if (value.ValueKind == JsonValueKind.Object)
            return new Color(Read(Get(value, "r"), fallback.R), Read(Get(value, "g"), fallback.G), Read(Get(value, "b"), fallback.B), Read(Get(value, "a"), fallback.A));
        if (value.ValueKind == JsonValueKind.String && Godot.Color.HtmlIsValid(value.GetString()))
            return Godot.Color.FromHtml(value.GetString());
        return fallback;
    }

    public static float Read(JsonElement value, float fallback)
    {
        return value.ValueKind == JsonValueKind.Number && value.TryGetSingle(out var number) && float.IsFinite(number) ? number : fallback;
    }

    public static bool TryUInt(JsonElement element, string name, out uint value)
    {
        value = 0;
        var json = Get(element, name);
        return json.ValueKind == JsonValueKind.Number && json.TryGetUInt32(out value);
    }

    public static bool TryULong(JsonElement element, string name, out ulong value)
    {
        value = 0;
        var json = Get(element, name);
        return json.ValueKind == JsonValueKind.Number && json.TryGetUInt64(out value);
    }
}

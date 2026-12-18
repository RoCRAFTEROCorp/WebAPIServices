#nullable enable
using Godot;
using System.Text.Json;
using System.Threading.Tasks;

namespace AltoriaPlay;

public partial class PlayerAvatar : Node3D
{
    [Export] public MeshInstance3D? HeadMesh;
    [Export] public MeshInstance3D? TorsoMesh;
    [Export] public MeshInstance3D? LeftArmMesh;
    [Export] public MeshInstance3D? RightArmMesh;
    [Export] public MeshInstance3D? LeftLegMesh;
    [Export] public MeshInstance3D? RightLegMesh;

    private Main? _main;

    public override void _Ready()
    {
        _main = GetNode<Main>("/root/Main");
    }

    /// <summary>
    /// Aplica los datos de avatar devueltos por GET /users/me/avatar.
    /// El backend incluye body_colors con claves head, torso, left_arm,
    /// right_arm, left_leg y right_leg en formato #RRGGBB.
    /// </summary>
    public void ApplyAvatarData(JsonElement data)
    {
        if (data.ValueKind != JsonValueKind.Object) return;

        if (data.TryGetProperty("body_colors", out var colors) && colors.ValueKind == JsonValueKind.Object)
        {
            ApplyColor(HeadMesh, colors, "head");
            ApplyColor(TorsoMesh, colors, "torso");
            ApplyColor(LeftArmMesh, colors, "left_arm");
            ApplyColor(RightArmMesh, colors, "right_arm");
            ApplyColor(LeftLegMesh, colors, "left_leg");
            ApplyColor(RightLegMesh, colors, "right_leg");
        }
    }

    private static void ApplyColor(MeshInstance3D? mesh, JsonElement colors, string key)
    {
        if (mesh == null) return;
        if (!colors.TryGetProperty(key, out var hex) || hex.ValueKind != JsonValueKind.String) return;

        var color = Color.FromHtml(hex.GetString() ?? "#FFFFFF");
        var material = mesh.GetActiveMaterial(0) as StandardMaterial3D;
        if (material == null)
        {
            material = new StandardMaterial3D();
            mesh.MaterialOverride = material;
        }
        material.AlbedoColor = color;
    }
}
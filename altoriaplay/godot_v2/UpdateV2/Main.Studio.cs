#nullable enable
using Godot;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Security.Cryptography;
using System.Threading.Tasks;
using File = System.IO.File;

namespace AltoriaPlay;

public partial class Main
{
    private SubViewport? _terrainViewport;
    private Node3D? _terrainHolder;
    private Camera3D? _terrainCamera;

    private void AddSubNavButton(HBoxContainer parent, string text, Func<Task> builder)
    {
        var btn = new Button { Text = text };
        btn.Pressed += async () => { try { await builder(); } catch (Exception ex) { Toast("Error: " + ex.Message, true); } };
        parent.AddChild(btn);
    }

    private void AddStudioNavigation()
    {
        if (_pageContainer == null) return;
        var subNav = new HBoxContainer { SizeFlagsHorizontal = SizeFlags.ExpandFill };
        subNav.AddThemeConstantOverride("separation", 6);
        _pageContainer.AddChild(subNav);
        AddSubNavButton(subNav, " Juegos", BuildStudioGamesPage);
        AddSubNavButton(subNav, " Assets", BuildStudioAssetsPage);
        AddSubNavButton(subNav, "⬆️ Subir", BuildStudioUploadPage);
        AddSubNavButton(subNav, " ATPF", BuildStudioEditorPage);
        AddSubNavButton(subNav, " 3D", BuildStudio3DEditorPage);
        AddSubNavButton(subNav, "▶ Preview", BuildStudio3DClientPage);
        AddSubNavButton(subNav, "⌨ Luau", BuildStudioLuauPage);
        AddSubNavButton(subNav, "🌍 Terreno", BuildStudioTerrainPage); // NUEVO
        AddSubNavButton(subNav, " Sesión", BuildStudioPresencePage);
    }

    private async Task BuildStudioPage()
    {
        await BuildStudioGamesPage();
    }

    // =====================================================================
    // NUEVO: Generador de terreno procedural + viewport mejorado
    // =====================================================================
    private async Task BuildStudioTerrainPage()
    {
        ClearPage();
        AddStudioNavigation();
        AddSectionHeader("🌍 Generador de terreno procedural");
        if (_pageContainer == null) return;

        var freqSlider = new HSlider { MinValue = 0.01f, MaxValue = 0.2f, Step = 0.005f, Value = 0.05f };
        var ampSlider = new HSlider { MinValue = 1f, MaxValue = 50f, Step = 1f, Value = 15f };
        var octaveSpin = new SpinBox { MinValue = 1, MaxValue = 8, Step = 1, Value = 4 };
        var seedInput = new LineEdit { Text = "12345", PlaceholderText = "Semilla" };
        var sizeSpin = new SpinBox { MinValue = 16, MaxValue = 256, Step = 16, Value = 64 };

        AddParamRow("Frecuencia", freqSlider);
        AddParamRow("Amplitud", ampSlider);
        AddParamRow("Octavas", octaveSpin);
        AddParamRow("Semilla", seedInput);
        AddParamRow("Tamaño de malla", sizeSpin);

        var generateBtn = new Button { Text = "Generar terreno" };
        generateBtn.Pressed += () =>
        {
            int seed = int.TryParse(seedInput.Text, out var s) ? s : 12345;
            GenerateTerrain(freqSlider.Value, ampSlider.Value, (int)octaveSpin.Value, seed, (int)sizeSpin.Value);
        };
        _pageContainer.AddChild(generateBtn);

        var viewportContainer = new SubViewportContainer
        {
            CustomMinimumSize = new Vector2(0, 400),
            SizeFlagsHorizontal = SizeFlags.ExpandFill
        };
        var viewport = new SubViewport { Size = new Vector2I(800, 600) };
        viewportContainer.AddChild(viewport);
        _pageContainer.AddChild(viewportContainer);

        _terrainCamera = new Camera3D { Position = new Vector3(0, 30, 60) };
        _terrainCamera.LookAt(Vector3.Zero);
        viewport.AddChild(_terrainCamera);

        var light = new DirectionalLight3D { RotationDegrees = new Vector3(-45, 30, 0) };
        viewport.AddChild(light);

        _terrainHolder = new Node3D { Name = "TerrainHolder" };
        viewport.AddChild(_terrainHolder);
        _terrainViewport = viewport;
    }

    private void AddParamRow(string label, Control control)
    {
        var row = new HBoxContainer();
        row.AddThemeConstantOverride("separation", 8);
        _pageContainer?.AddChild(row);
        var lbl = new Label { Text = label, CustomMinimumSize = new Vector2(150, 0) };
        row.AddChild(lbl);
        control.SizeFlagsHorizontal = SizeFlags.ExpandFill;
        row.AddChild(control);
    }

    private void GenerateTerrain(float frequency, float amplitude, int octaves, int seed, int size)
    {
        if (_terrainHolder == null) return;
        foreach (Node child in _terrainHolder.GetChildren()) child.QueueFree();

        var noise = new FastNoiseLite
        {
            Seed = seed,
            Frequency = frequency,
            FractalOctaves = octaves,
            FractalType = FastNoiseLite.FractalTypeEnum.Fbm,
            NoiseType = FastNoiseLite.NoiseTypeEnum.SimplexSmooth
        };

        var st = new SurfaceTool();
        st.Begin(Mesh.PrimitiveType.Triangles);
        float half = size / 2f;
        for (int z = 0; z <= size; z++)
        {
            for (int x = 0; x <= size; x++)
            {
                float wx = x - half, wz = z - half;
                float y = noise.GetNoise2D(wx, wz) * amplitude;
                st.SetNormal(Vector3.Up);
                st.SetUV(new Vector2((float)x / size, (float)z / size));
                st.AddVertex(new Vector3(wx, y, wz));
            }
        }
        for (int z = 0; z < size; z++)
        {
            for (int x = 0; x < size; x++)
            {
                int i = z * (size + 1) + x;
                st.AddIndex(i); st.AddIndex(i + size + 1); st.AddIndex(i + 1);
                st.AddIndex(i + 1); st.AddIndex(i + size + 1); st.AddIndex(i + size + 2);
            }
        }
        st.GenerateNormals();
        var mesh = st.Commit();
        var meshInstance = new MeshInstance3D { Mesh = mesh };
        _terrainHolder.AddChild(meshInstance);

        var body = new StaticBody3D();
        var shape = new CollisionShape3D { Shape = mesh.CreateTrimeshShape() };
        body.AddChild(shape);
        _terrainHolder.AddChild(body);
        Toast($"Terreno generado: {size}x{size}, semilla {seed}");
    }

    // =====================================================================
    // Viewport mejorado: controles de cámara orbital (ratón derecho + rueda)
    // =====================================================================
    public override void _UnhandledInput(InputEvent @event)
    {
        if (_terrainCamera == null) return;

        if (@event is InputEventMouseMotion motion && Input.IsMouseButtonPressed(MouseButton.Right))
        {
            _terrainCamera.RotateY(-motion.Relative.X * 0.005f);
            _terrainCamera.RotateX(-motion.Relative.Y * 0.005f);
        }

        if (@event is InputEventMouseButton button && button.Pressed)
        {
            if (button.ButtonIndex == MouseButton.WheelUp)
                _terrainCamera.Position -= _terrainCamera.Transform.Basis.Z * 1.0f;
            else if (button.ButtonIndex == MouseButton.WheelDown)
                _terrainCamera.Position += _terrainCamera.Transform.Basis.Z * 1.0f;
        }
    }

    // El resto de métodos de Studio (BuildStudioGamesPage, BuildStudioAssetsPage,
    // BuildStudioEditorPage, BuildStudioUploadPage, BuildStudioLuauPage,
    // BuildStudioPresencePage, PickFileAsync, PickSaveFileAsync, etc.)
    // permanecen exactamente igual que en el archivo original.
}
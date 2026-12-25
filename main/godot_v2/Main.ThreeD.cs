#nullable enable
using Godot;
using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Threading.Tasks;
using File = System.IO.File;

namespace AltoriaPlay;

public partial class Main
{
    // Escena local del editor. El archivo ATPF guarda las instancias y sus transformaciones.
    private sealed class Atpf3DDocument
    {
        public string name { get; set; } = "Escena 3D";
        public string engine_version { get; set; } = "4.8";
        public List<Atpf3DInstance> instances { get; set; } = new();
        public List<object> assets { get; set; } = new();
    }

    private sealed class Atpf3DInstance
    {
        public string name { get; set; } = "Objeto";
        public string type { get; set; } = "box";
        public float[] position { get; set; } = new[] { 0f, 0f, 0f };
        public float[] rotation { get; set; } = new[] { 0f, 0f, 0f };
        public float[] scale { get; set; } = new[] { 1f, 1f, 1f };
        public float[] color { get; set; } = new[] { 0.68f, 0.48f, 0.88f, 1f };
    }

    private Node3D? _studio3DEditorRoot;
    private Camera3D? _studio3DEditorCamera;
    private readonly List<MeshInstance3D> _studio3DEditorObjects = new();
    private OptionButton? _studio3DEditorSelector;
    private ItemList? _studio3DHierarchy;
    private LineEdit? _studio3DHierarchyFilter;
    private readonly List<int> _studio3DHierarchyIndices = new();
    private LineEdit? _studio3DEditorName;
    private SpinBox? _studio3DPositionX;
    private SpinBox? _studio3DPositionY;
    private SpinBox? _studio3DPositionZ;
    private SpinBox? _studio3DRotationX;
    private SpinBox? _studio3DRotationY;
    private SpinBox? _studio3DRotationZ;
    private SpinBox? _studio3DScaleX;
    private SpinBox? _studio3DScaleY;
    private SpinBox? _studio3DScaleZ;
    private ColorPickerButton? _studio3DMaterialColor;
    private MeshInstance3D? _studio3DSelectedObject;
    private byte[] _studio3DEditorBinaryTail = Array.Empty<byte>();
    private bool _studio3DUpdatingInspector;

    private Node3D? _studio3DClientContent;
    private Camera3D? _studio3DClientCamera;

    private Task BuildStudio3DEditorPage()
    {
        ClearPage();
        AddStudioNavigation();
        AddSectionHeader("🧊 Editor 3D — construcción de escenas");
        if (_pageContainer == null) return Task.CompletedTask;

        _studio3DEditorObjects.Clear();
        _studio3DSelectedObject = null;
        _studio3DEditorBinaryTail = Array.Empty<byte>();
        _studio3DEditorRoot = null;
        _studio3DEditorCamera = null;

        var toolbar = new HBoxContainer();
        toolbar.AddThemeConstantOverride("separation", 6);
        _pageContainer.AddChild(toolbar);

        Add3DToolbarButton(toolbar, "＋ Caja", () => AddStudio3DPrimitive("box"));
        Add3DToolbarButton(toolbar, "＋ Esfera", () => AddStudio3DPrimitive("sphere"));
        Add3DToolbarButton(toolbar, "＋ Cilindro", () => AddStudio3DPrimitive("cylinder"));
        Add3DToolbarButton(toolbar, "＋ Plano", () => AddStudio3DPrimitive("plane"));
        Add3DToolbarButton(toolbar, "＋ Cápsula", () => AddStudio3DPrimitive("capsule"));
        Add3DToolbarButton(toolbar, "＋ Cono", () => AddStudio3DPrimitive("cone"));
        Add3DToolbarButton(toolbar, "＋ Toro", () => AddStudio3DPrimitive("torus"));
        Add3DToolbarButton(toolbar, "Duplicar", DuplicateSelectedStudio3DObject);
        Add3DToolbarButton(toolbar, "Abrir .atpf", async () => await LoadStudio3DEditorSceneAsync());
        Add3DToolbarButton(toolbar, "Guardar .atpf", async () => await SaveStudio3DEditorSceneAsync());

        var layout = new HBoxContainer
        {
            SizeFlagsHorizontal = SizeFlags.ExpandFill,
            SizeFlagsVertical = SizeFlags.ExpandFill,
            CustomMinimumSize = new Vector2(0, 480)
        };
        layout.AddThemeConstantOverride("separation", 10);
        _pageContainer.AddChild(layout);

        var hierarchyPanel = new PanelContainer { CustomMinimumSize = new Vector2(190, 0) };
        layout.AddChild(hierarchyPanel);
        var hierarchyLayout = new VBoxContainer();
        hierarchyLayout.AddThemeConstantOverride("separation", 5);
        hierarchyPanel.AddChild(hierarchyLayout);
        hierarchyLayout.AddChild(new Label { Text = "Explorer · Jerarquía" });
        _studio3DHierarchyFilter = new LineEdit { PlaceholderText = "Buscar objetos…" };
        _studio3DHierarchyFilter.TextChanged += _ => RefreshStudio3DHierarchy();
        hierarchyLayout.AddChild(_studio3DHierarchyFilter);
        _studio3DHierarchy = new ItemList
        {
            SizeFlagsVertical = SizeFlags.ExpandFill,
            SelectMode = ItemList.SelectModeEnum.Single
        };
        _studio3DHierarchy.ItemSelected += index =>
        {
            if (index >= 0 && index < _studio3DHierarchyIndices.Count)
                SelectStudio3DEditorObject(_studio3DHierarchyIndices[(int)index]);
        };
        hierarchyLayout.AddChild(_studio3DHierarchy);

        var viewportContainer = CreateStudio3DViewport(
            "Studio3DEditor", out _, out var worldRoot, out var camera, new Vector3(7, 6, 9));
        _studio3DEditorRoot = worldRoot;
        _studio3DEditorCamera = camera;
        layout.AddChild(viewportContainer);

        var inspectorPanel = new PanelContainer { CustomMinimumSize = new Vector2(280, 0) };
        layout.AddChild(inspectorPanel);
        var inspector = new VBoxContainer();
        inspector.AddThemeConstantOverride("separation", 6);
        inspectorPanel.AddChild(inspector);

        inspector.AddChild(new Label { Text = "Inspector de objeto" });
        _studio3DEditorSelector = new OptionButton { SizeFlagsHorizontal = SizeFlags.ExpandFill };
        _studio3DEditorSelector.ItemSelected += index => SelectStudio3DEditorObject((int)index);
        inspector.AddChild(_studio3DEditorSelector);

        inspector.AddChild(new Label { Text = "Nombre" });
        _studio3DEditorName = new LineEdit { PlaceholderText = "Nombre del objeto" };
        inspector.AddChild(_studio3DEditorName);

        inspector.AddChild(new Label { Text = "Posición" });
        _studio3DPositionX = AddStudio3DSpinRow(inspector, "X", 0, -10000, 10000);
        _studio3DPositionY = AddStudio3DSpinRow(inspector, "Y", 0, -10000, 10000);
        _studio3DPositionZ = AddStudio3DSpinRow(inspector, "Z", 0, -10000, 10000);

        inspector.AddChild(new Label { Text = "Rotación (grados)" });
        _studio3DRotationX = AddStudio3DSpinRow(inspector, "X", 0, -3600, 3600);
        _studio3DRotationY = AddStudio3DSpinRow(inspector, "Y", 0, -3600, 3600);
        _studio3DRotationZ = AddStudio3DSpinRow(inspector, "Z", 0, -3600, 3600);

        inspector.AddChild(new Label { Text = "Escala" });
        _studio3DScaleX = AddStudio3DSpinRow(inspector, "X", 1, 0.01, 100);
        _studio3DScaleY = AddStudio3DSpinRow(inspector, "Y", 1, 0.01, 100);
        _studio3DScaleZ = AddStudio3DSpinRow(inspector, "Z", 1, 0.01, 100);

        inspector.AddChild(new Label { Text = "Color del material" });
        _studio3DMaterialColor = new ColorPickerButton { Color = new Color(0.68f, 0.48f, 0.88f) };
        _studio3DMaterialColor.CustomMinimumSize = new Vector2(120, 32);
        _studio3DMaterialColor.ColorChanged += color =>
        {
            if (_studio3DUpdatingInspector || _studio3DSelectedObject == null) return;
            if (_studio3DSelectedObject.MaterialOverride is StandardMaterial3D material)
                material.AlbedoColor = color;
        };
        inspector.AddChild(_studio3DMaterialColor);

        var applyButton = new Button { Text = "Aplicar transformaciones" };
        applyButton.Pressed += ApplySelectedStudio3DTransform;
        inspector.AddChild(applyButton);

        var removeButton = new Button { Text = "Eliminar objeto seleccionado" };
        removeButton.Pressed += RemoveSelectedStudio3DObject;
        inspector.AddChild(removeButton);

        var utilityRow = new HBoxContainer();
        var focusButton = new Button { Text = "Enfocar" };
        focusButton.Pressed += FocusSelectedStudio3DObject;
        utilityRow.AddChild(focusButton);
        var resetTransformButton = new Button { Text = "Reset transform" };
        resetTransformButton.Pressed += ResetSelectedStudio3DTransform;
        utilityRow.AddChild(resetTransformButton);
        inspector.AddChild(utilityRow);

        var snapRow = new HBoxContainer();
        snapRow.AddChild(new Label { Text = "Snap" });
        var snapStep = new OptionButton();
        foreach (var step in new[] { "0.1", "0.25", "0.5", "1", "5" }) snapStep.AddItem(step);
        snapStep.Select(2);
        snapRow.AddChild(snapStep);
        var snapButton = new Button { Text = "Ajustar posición" };
        snapButton.Pressed += () =>
        {
            if (_studio3DSelectedObject == null) return;
            var step = float.Parse(snapStep.GetItemText(snapStep.Selected), System.Globalization.CultureInfo.InvariantCulture);
            var pos = _studio3DSelectedObject.Position;
            _studio3DSelectedObject.Position = new Vector3(
                (float)(Math.Round(pos.X / step) * step),
                (float)(Math.Round(pos.Y / step) * step),
                (float)(Math.Round(pos.Z / step) * step));
            SelectStudio3DEditorObject(_studio3DEditorObjects.IndexOf(_studio3DSelectedObject));
            Toast($"Posición ajustada a una cuadrícula de {step}.");
        };
        snapRow.AddChild(snapButton);
        inspector.AddChild(snapRow);

        inspector.AddChild(new HSeparator());
        inspector.AddChild(new Label
        {
            Text = "Selecciona un objeto en la lista, ajusta sus transformaciones y guarda la escena como .atpf.",
            AutowrapMode = TextServer.AutowrapMode.WordSmart
        });

        var cameraBar = new HBoxContainer();
        cameraBar.AddThemeConstantOverride("separation", 6);
        _pageContainer.AddChild(cameraBar);
        Add3DToolbarButton(cameraBar, "Centrar cámara", ResetStudio3DEditorCamera);
        Add3DToolbarButton(cameraBar, "Zoom +", () => ZoomStudio3DCamera(_studio3DEditorCamera, 0.9f));
        Add3DToolbarButton(cameraBar, "Zoom −", () => ZoomStudio3DCamera(_studio3DEditorCamera, 1.1f));

        AddStudio3DPrimitive("box");
        return Task.CompletedTask;
    }

    private Task BuildStudio3DClientPage()
    {
        ClearPage();
        AddStudioNavigation();
        AddSectionHeader("▶ Cliente 3D — ejecución local de escenas ATPF");
        if (_pageContainer == null) return Task.CompletedTask;

        var toolbar = new HBoxContainer();
        toolbar.AddThemeConstantOverride("separation", 6);
        _pageContainer.AddChild(toolbar);

        var loadButton = new Button { Text = "Abrir mundo .atpf" };
        loadButton.Pressed += async () => await LoadStudio3DClientSceneAsync();
        toolbar.AddChild(loadButton);

        var resetButton = new Button { Text = "Reiniciar cámara" };
        resetButton.Pressed += ResetStudio3DClientCamera;
        toolbar.AddChild(resetButton);

        var help = new Label
        {
            Text = "Controles: W / A / S / D para moverte, ESPACIO para subir y ← / → para girar la cámara.",
            AutowrapMode = TextServer.AutowrapMode.WordSmart
        };
        _pageContainer.AddChild(help);

        var viewportContainer = CreateStudio3DViewport(
            "Studio3DClient", out _, out var worldRoot, out var camera, new Vector3(0, 2.5f, 8));
        _studio3DClientCamera = camera;
        _studio3DClientContent = new Node3D { Name = "ClientContent" };
        worldRoot.AddChild(_studio3DClientContent);
        _pageContainer.AddChild(viewportContainer);

        var movementTimer = new Timer
        {
            Name = "ClientMovementTimer",
            WaitTime = 0.016,
            Autostart = true
        };
        movementTimer.Timeout += () => UpdateStudio3DClientMovement(camera);
        worldRoot.AddChild(movementTimer);

        return Task.CompletedTask;
    }

    private static void Add3DToolbarButton(HBoxContainer parent, string text, Action action)
    {
        var button = new Button { Text = text };
        button.Pressed += action;
        parent.AddChild(button);
    }

    private SubViewportContainer CreateStudio3DViewport(
        string name,
        out SubViewport viewport,
        out Node3D worldRoot,
        out Camera3D camera,
        Vector3 cameraPosition)
    {
        var container = new SubViewportContainer
        {
            Name = name + "Container",
            CustomMinimumSize = new Vector2(620, 440),
            SizeFlagsHorizontal = SizeFlags.ExpandFill,
            SizeFlagsVertical = SizeFlags.ExpandFill,
            Stretch = true
        };

        viewport = new SubViewport
        {
            Name = name + "Viewport",
            RenderTargetUpdateMode = SubViewport.UpdateMode.Always,
            OwnWorld3D = true
        };
        container.AddChild(viewport);

        worldRoot = new Node3D { Name = name + "World" };
        var dataModel = new AltoriaDataModel();
        dataModel.Initialize(worldRoot);
        viewport.AddChild(dataModel);

        var ground = new MeshInstance3D
        {
            Name = "Ground",
            Mesh = new PlaneMesh { Size = new Vector2(30, 30) },
            Position = new Vector3(0, -0.06f, 0),
            MaterialOverride = new StandardMaterial3D
            {
                AlbedoColor = new Color(0.19f, 0.21f, 0.24f),
                Roughness = 0.95f
            }
        };
        ground.SetMeta("AltoriaPersistentSceneNode", true);
        worldRoot.AddChild(ground);

        var groundPhysics = new StaticBody3D { Name = "GroundPhysics" };
        groundPhysics.AddChild(new CollisionShape3D
        {
            Name = "GroundCollider",
            Shape = new BoxShape3D { Size = new Vector3(30, 0.12f, 30) },
            Position = new Vector3(0, -0.06f, 0)
        });
        groundPhysics.SetMeta("AltoriaPersistentSceneNode", true);
        worldRoot.AddChild(groundPhysics);

        var light = new DirectionalLight3D
        {
            Name = "KeyLight",
            RotationDegrees = new Vector3(-55, -35, 0),
            LightEnergy = 1.15f,
            ShadowEnabled = true
        };
        light.SetMeta("AltoriaPersistentSceneNode", true);
        worldRoot.AddChild(light);

        camera = new Camera3D
        {
            Name = name + "Camera",
            Current = true,
            Fov = 65
        };
        camera.SetMeta("AltoriaPersistentSceneNode", true);
        worldRoot.AddChild(camera);
        camera.Position = cameraPosition;
        camera.LookAt(new Vector3(0, 0.5f, 0), Vector3.Up);

        return container;
    }

    private SpinBox AddStudio3DSpinRow(VBoxContainer parent, string label, double value, double minimum, double maximum)
    {
        var row = new HBoxContainer();
        row.AddThemeConstantOverride("separation", 6);
        row.AddChild(new Label { Text = label, CustomMinimumSize = new Vector2(22, 0) });
        var spin = new SpinBox
        {
            MinValue = minimum,
            MaxValue = maximum,
            Step = 0.1,
            Value = value,
            SizeFlagsHorizontal = SizeFlags.ExpandFill
        };
        row.AddChild(spin);
        parent.AddChild(row);
        return spin;
    }

    private void AddStudio3DPrimitive(string type)
    {
        if (_studio3DEditorRoot == null) return;
        var index = _studio3DEditorObjects.Count + 1;
        var node = CreateStudio3DPrimitiveNode(
            _studio3DEditorRoot,
            type,
            type switch
            {
                "sphere" => $"Esfera_{index}",
                "cylinder" => $"Cilindro_{index}",
                "plane" => $"Plano_{index}",
                _ => $"Caja_{index}"
            },
            new Vector3((index - 1) * 1.25f, type == "plane" ? 0.02f : 0.55f, 0),
            Vector3.Zero,
            Vector3.One);
        _studio3DEditorObjects.Add(node);
        RefreshStudio3DEditorSelector(node);
    }

    private static MeshInstance3D CreateStudio3DPrimitiveNode(
        Node3D parent, string type, string name, Vector3 position, Vector3 rotationDegrees, Vector3 scale, Color? colorOverride = null)
    {
        var normalizedType = NormalizeStudio3DType(type);
        Mesh mesh = normalizedType switch
        {
            "sphere" => new SphereMesh { Radius = 0.5f, Height = 1.0f, RadialSegments = 24, Rings = 12 },
            "cylinder" => new CylinderMesh { TopRadius = 0.5f, BottomRadius = 0.5f, Height = 1.0f, RadialSegments = 24 },
            "plane" => new BoxMesh { Size = new Vector3(2.0f, 0.05f, 2.0f) },
            "capsule" => new CapsuleMesh { Radius = 0.5f, Height = 1.5f, RadialSegments = 24, Rings = 12 },
            "cone" => new CylinderMesh { BottomRadius = 0.5f, TopRadius = 0.0f, Height = 1.0f, RadialSegments = 24 },
            "torus" => new TorusMesh { InnerRadius = 0.3f, OuterRadius = 0.5f, Rings = 24, RingSegments = 12 },
            _ => new BoxMesh { Size = Vector3.One }
        };

        var material = new StandardMaterial3D
        {
            AlbedoColor = colorOverride ?? (normalizedType switch
            {
                "sphere" => new Color(0.22f, 0.62f, 0.92f),
                "cylinder" => new Color(0.92f, 0.58f, 0.20f),
                "plane" => new Color(0.35f, 0.75f, 0.48f),
                "capsule" => new Color(0.82f, 0.36f, 0.52f),
                "cone" => new Color(0.92f, 0.78f, 0.24f),
                "torus" => new Color(0.25f, 0.78f, 0.72f),
                _ => new Color(0.68f, 0.48f, 0.88f)
            }),
            Roughness = 0.78f
        };

        var node = new MeshInstance3D
        {
            Name = string.IsNullOrWhiteSpace(name) ? "Objeto" : name,
            Mesh = mesh,
            MaterialOverride = material,
            Position = position,
            RotationDegrees = rotationDegrees,
            Scale = scale
        };
        parent.AddChild(node);
        return node;
    }

    private static string NormalizeStudio3DType(string type)
    {
        var value = (type ?? "box").Trim().ToLowerInvariant();
        if (value.Contains("sphere") || value.Contains("esfera")) return "sphere";
        if (value.Contains("cylinder") || value.Contains("cilind")) return "cylinder";
        if (value.Contains("plane") || value.Contains("plano")) return "plane";
        if (value.Contains("capsule") || value.Contains("cápsula")) return "capsule";
        if (value.Contains("cone") || value.Contains("cono")) return "cone";
        if (value.Contains("torus") || value.Contains("toro")) return "torus";
        return "box";
    }

    private static string GetStudio3DPrimitiveType(MeshInstance3D node)
    {
        if (node.Mesh is SphereMesh) return "sphere";
        if (node.Mesh is CylinderMesh cylinder) return Mathf.IsZeroApprox(cylinder.TopRadius) ? "cone" : "cylinder";
        if (node.Mesh is CapsuleMesh) return "capsule";
                if (node.Mesh is TorusMesh) return "torus";
        if (node.Mesh is BoxMesh box && box.Size.Y < 0.1f) return "plane";
        return "box";
    }

    private void RefreshStudio3DEditorSelector(MeshInstance3D? select = null)
    {
        if (_studio3DEditorSelector == null) return;
        _studio3DEditorSelector.Clear();
        for (var i = 0; i < _studio3DEditorObjects.Count; i++)
            _studio3DEditorSelector.AddItem(_studio3DEditorObjects[i].Name);

        if (_studio3DEditorObjects.Count == 0)
        {
            _studio3DSelectedObject = null;
            RefreshStudio3DHierarchy();
            return;
        }

        var selectedIndex = select != null ? _studio3DEditorObjects.IndexOf(select) : 0;
        if (selectedIndex < 0) selectedIndex = 0;
        _studio3DEditorSelector.Select(selectedIndex);
        RefreshStudio3DHierarchy();
        SelectStudio3DEditorObject(selectedIndex);
    }

    private void RefreshStudio3DHierarchy()
    {
        if (_studio3DHierarchy == null) return;
        _studio3DHierarchy.Clear();
        _studio3DHierarchyIndices.Clear();
        var filter = _studio3DHierarchyFilter?.Text?.Trim() ?? "";
        for (var i = 0; i < _studio3DEditorObjects.Count; i++)
        {
            var node = _studio3DEditorObjects[i];
            if (!string.IsNullOrEmpty(filter) &&
                !node.Name.ToString().Contains(filter, StringComparison.OrdinalIgnoreCase))
                continue;
            _studio3DHierarchy.AddItem("◇  " + node.Name);
            _studio3DHierarchyIndices.Add(i);
            if (node == _studio3DSelectedObject)
                _studio3DHierarchy.Select(_studio3DHierarchyIndices.Count - 1);
        }
    }

    private void SelectStudio3DEditorObject(int index)
    {
        if (index < 0 || index >= _studio3DEditorObjects.Count) return;
        var node = _studio3DEditorObjects[index];
        _studio3DSelectedObject = node;
        _studio3DUpdatingInspector = true;
        if (_studio3DEditorName != null) _studio3DEditorName.Text = node.Name;
        SetSpin(_studio3DPositionX, node.Position.X);
        SetSpin(_studio3DPositionY, node.Position.Y);
        SetSpin(_studio3DPositionZ, node.Position.Z);
        SetSpin(_studio3DRotationX, node.RotationDegrees.X);
        SetSpin(_studio3DRotationY, node.RotationDegrees.Y);
        SetSpin(_studio3DRotationZ, node.RotationDegrees.Z);
        SetSpin(_studio3DScaleX, node.Scale.X);
        SetSpin(_studio3DScaleY, node.Scale.Y);
        SetSpin(_studio3DScaleZ, node.Scale.Z);
        if (_studio3DMaterialColor != null && node.MaterialOverride is StandardMaterial3D material)
            _studio3DMaterialColor.Color = material.AlbedoColor;
        _studio3DUpdatingInspector = false;
        RefreshStudio3DHierarchy();
    }

    private static void SetSpin(SpinBox? spin, float value)
    {
        if (spin != null) spin.Value = value;
    }

    private void ApplySelectedStudio3DTransform()
    {
        var node = _studio3DSelectedObject;
        if (_studio3DUpdatingInspector || node == null) return;

        if (_studio3DEditorName != null && !string.IsNullOrWhiteSpace(_studio3DEditorName.Text))
            node.Name = _studio3DEditorName.Text.Trim();

        node.Position = new Vector3(
            (float)(_studio3DPositionX?.Value ?? node.Position.X),
            (float)(_studio3DPositionY?.Value ?? node.Position.Y),
            (float)(_studio3DPositionZ?.Value ?? node.Position.Z));
        node.RotationDegrees = new Vector3(
            (float)(_studio3DRotationX?.Value ?? node.RotationDegrees.X),
            (float)(_studio3DRotationY?.Value ?? node.RotationDegrees.Y),
            (float)(_studio3DRotationZ?.Value ?? node.RotationDegrees.Z));
        node.Scale = new Vector3(
            (float)(_studio3DScaleX?.Value ?? node.Scale.X),
            (float)(_studio3DScaleY?.Value ?? node.Scale.Y),
            (float)(_studio3DScaleZ?.Value ?? node.Scale.Z));
        RefreshStudio3DEditorSelector(node);
        Toast("Transformación aplicada");
    }

    private void DuplicateSelectedStudio3DObject()
    {
        var original = _studio3DSelectedObject;
        if (original == null || _studio3DEditorRoot == null) return;
        var materialColor = original.MaterialOverride is StandardMaterial3D material
            ? material.AlbedoColor
            : new Color(0.68f, 0.48f, 0.88f);
        var duplicate = CreateStudio3DPrimitiveNode(
            _studio3DEditorRoot,
            GetStudio3DPrimitiveType(original),
            original.Name + "_Copy",
            original.Position + new Vector3(1, 0, 0),
            original.RotationDegrees,
            original.Scale,
            materialColor);
        _studio3DEditorObjects.Add(duplicate);
        RefreshStudio3DEditorSelector(duplicate);
        Toast("Objeto duplicado");
    }

    private void RemoveSelectedStudio3DObject()
    {
        var node = _studio3DSelectedObject;
        if (node == null) return;
        _studio3DEditorObjects.Remove(node);
        node.QueueFree();
        _studio3DSelectedObject = null;
        RefreshStudio3DEditorSelector();
    }

    private void FocusSelectedStudio3DObject()
    {
        if (_studio3DEditorCamera == null || _studio3DSelectedObject == null) return;
        var target = _studio3DSelectedObject.GlobalPosition;
        var offset = _studio3DEditorCamera.GlobalPosition - target;
        if (offset.Length() < 0.5f) offset = new Vector3(7, 6, 9);
        _studio3DEditorCamera.GlobalPosition = target + offset.Normalized() * Math.Clamp(offset.Length(), 4f, 30f);
        _studio3DEditorCamera.LookAt(target, Vector3.Up);
    }

    private void ResetSelectedStudio3DTransform()
    {
        if (_studio3DSelectedObject == null) return;
        _studio3DSelectedObject.Position = Vector3.Zero;
        _studio3DSelectedObject.RotationDegrees = Vector3.Zero;
        _studio3DSelectedObject.Scale = Vector3.One;
        SelectStudio3DEditorObject(_studio3DEditorObjects.IndexOf(_studio3DSelectedObject));
        Toast("Transformación restablecida.");
    }

    private void ResetStudio3DEditorCamera()
    {
        if (_studio3DEditorCamera == null) return;
        _studio3DEditorCamera.Position = new Vector3(7, 6, 9);
        _studio3DEditorCamera.LookAt(new Vector3(0, 0.5f, 0), Vector3.Up);
    }

    private static void ZoomStudio3DCamera(Camera3D? camera, float factor)
    {
        if (camera == null) return;
        camera.Position *= factor;
        camera.LookAt(new Vector3(0, 0.5f, 0), Vector3.Up);
    }

    private async Task SaveStudio3DEditorSceneAsync()
    {
        try
        {
            var path = await PickSaveFileAsync("Guardar escena 3D", "escena_3d.atpf");
            if (string.IsNullOrWhiteSpace(path)) return;

            var document = new Atpf3DDocument { name = Path.GetFileNameWithoutExtension(path) };
            foreach (var node in _studio3DEditorObjects)
            {
                document.instances.Add(new Atpf3DInstance
                {
                    name = node.Name,
                    type = GetStudio3DPrimitiveType(node),
                    position = new[] { node.Position.X, node.Position.Y, node.Position.Z },
                    rotation = new[] { node.RotationDegrees.X, node.RotationDegrees.Y, node.RotationDegrees.Z },
                    scale = new[] { node.Scale.X, node.Scale.Y, node.Scale.Z },
                    color = node.MaterialOverride is StandardMaterial3D material
                        ? new[] { material.AlbedoColor.R, material.AlbedoColor.G, material.AlbedoColor.B, material.AlbedoColor.A }
                        : new[] { 0.68f, 0.48f, 0.88f, 1f }
                });
            }

            var payload = new Dictionary<string, object?>
            {
                ["name"] = document.name,
                ["engine_version"] = document.engine_version,
                ["instances"] = document.instances,
                ["assets"] = document.assets
            };
            var bytes = AtpfCodec.Encode(payload, _studio3DEditorBinaryTail, AtpfCodec.MaxPlaceBytes);
            var normalized = AtpfCodec.NormalizeForPublishing(bytes, document.name);
            if (!normalized.ok) throw new InvalidDataException(normalized.error);
            File.WriteAllBytes(path, normalized.bytes);
            Toast($"Escena 3D guardada: {Path.GetFileName(path)}");
        }
        catch (Exception ex)
        {
            Toast("No se pudo guardar la escena 3D: " + ex.Message, true);
        }
    }

    private async Task LoadStudio3DEditorSceneAsync()
    {
        try
        {
            var path = await PickFileAsync("Abrir escena ATPF 3D");
            if (string.IsNullOrWhiteSpace(path)) return;
            var loaded = ReadAtpf3DDocument(path);
            var instances = loaded.Instances;
            if (_studio3DEditorRoot == null) return;

            foreach (var oldNode in _studio3DEditorObjects) oldNode.QueueFree();
            _studio3DEditorObjects.Clear();
            _studio3DSelectedObject = null;

            foreach (var instance in instances)
            {
                var node = CreateStudio3DPrimitiveNode(
                    _studio3DEditorRoot, instance.type, instance.name,
                    ToVector3(instance.position, Vector3.Zero),
                    ToVector3(instance.rotation, Vector3.Zero),
                    ToVector3(instance.scale, Vector3.One),
                    ToColor(instance.color));
                _studio3DEditorObjects.Add(node);
            }

            _studio3DEditorBinaryTail = loaded.BinaryTail;
            RefreshStudio3DEditorSelector(_studio3DEditorObjects.Count > 0 ? _studio3DEditorObjects[0] : null);
            Toast($"Escena cargada: {_studio3DEditorObjects.Count} objetos");
        }
        catch (Exception ex)
        {
            Toast("No se pudo abrir la escena ATPF: " + ex.Message, true);
        }
    }

    private async Task LoadStudio3DClientSceneAsync()
    {
        try
        {
            var path = await PickFileAsync("Abrir mundo ATPF 3D");
            if (string.IsNullOrWhiteSpace(path)) return;
            var loaded = ReadAtpf3DDocument(path);
            var instances = loaded.Instances;
            if (_studio3DClientContent == null) return;

            foreach (var child in _studio3DClientContent.GetChildren())
            {
                _studio3DClientContent.RemoveChild(child);
                child.QueueFree();
            }

            foreach (var instance in instances)
            {
                CreateStudio3DPrimitiveNode(
                    _studio3DClientContent, instance.type, instance.name,
                    ToVector3(instance.position, Vector3.Zero),
                    ToVector3(instance.rotation, Vector3.Zero),
                    ToVector3(instance.scale, Vector3.One),
                    ToColor(instance.color));
            }

            Toast($"Cliente 3D: mundo cargado con {instances.Count} objetos");
        }
        catch (Exception ex)
        {
            Toast("No se pudo cargar el mundo 3D: " + ex.Message, true);
        }
    }

    private static (List<Atpf3DInstance> Instances, byte[] BinaryTail) ReadAtpf3DDocument(string path)
    {
        var raw = File.ReadAllBytes(path);
        var (ok, document, binaryTail, error) = AtpfCodec.Decode(raw);
        if (!ok)
            throw new InvalidDataException("El archivo ATPF no es válido: " + error);

        var array = FindArray(document, "instances", "objects", "nodes");
        if (array.ValueKind != JsonValueKind.Array)
            throw new InvalidDataException("El ATPF no contiene un array 'instances' válido.");

        var result = new List<Atpf3DInstance>();
        foreach (var item in array.EnumerateArray())
        {
            var position = ReadStudio3DVector(item, "position", Vector3.Zero);
            var rotation = ReadStudio3DVector(item, "rotation", Vector3.Zero);
            var scale = ReadStudio3DVector(item, "scale", Vector3.One);
            if (AtpfCodec.TryReadTransform(item, out var matrixPosition, out var matrixRotation, out var matrixScale))
            {
                if (!item.TryGetProperty("position", out _)) position = matrixPosition;
                if (!item.TryGetProperty("rotation", out _)) rotation = matrixRotation;
                if (!item.TryGetProperty("scale", out _)) scale = matrixScale;
            }
            result.Add(new Atpf3DInstance
            {
                name = Str(item, "name", $"Objeto_{result.Count + 1}"),
                type = NormalizeStudio3DType(Str(item, "type", Str(item, "class", "box"))),
                position = ToArray(position),
                rotation = ToArray(rotation),
                scale = ToArray(scale),
                color = ToArray(ReadStudio3DColor(item, "color", new Color(0.68f, 0.48f, 0.88f)))
            });
        }
        return (result, binaryTail);
    }

    private static Vector3 ReadStudio3DVector(JsonElement item, string propertyName, Vector3 fallback)
    {
        if (item.ValueKind != JsonValueKind.Object || !item.TryGetProperty(propertyName, out var value))
            return fallback;

        if (value.ValueKind == JsonValueKind.Array && value.GetArrayLength() >= 3)
        {
            return new Vector3(
                ReadStudio3DFloat(value[0], fallback.X),
                ReadStudio3DFloat(value[1], fallback.Y),
                ReadStudio3DFloat(value[2], fallback.Z));
        }

        if (value.ValueKind == JsonValueKind.Object)
        {
            return new Vector3(
                ReadStudio3DFloat(GetJsonProperty(value, "x"), fallback.X),
                ReadStudio3DFloat(GetJsonProperty(value, "y"), fallback.Y),
                ReadStudio3DFloat(GetJsonProperty(value, "z"), fallback.Z));
        }

        return fallback;
    }

    private static JsonElement GetJsonProperty(JsonElement element, string name)
    {
        if (element.ValueKind != JsonValueKind.Object) return default;
        foreach (var property in element.EnumerateObject())
            if (string.Equals(property.Name, name, StringComparison.OrdinalIgnoreCase)) return property.Value;
        return default;
    }

    private static Color ReadStudio3DColor(JsonElement item, string propertyName, Color fallback)
    {
        if (item.ValueKind != JsonValueKind.Object || !item.TryGetProperty(propertyName, out var value) ||
            value.ValueKind != JsonValueKind.Array || value.GetArrayLength() < 3)
            return fallback;
        return new Color(
            ReadStudio3DFloat(value[0], fallback.R),
            ReadStudio3DFloat(value[1], fallback.G),
            ReadStudio3DFloat(value[2], fallback.B),
            value.GetArrayLength() > 3 ? ReadStudio3DFloat(value[3], fallback.A) : fallback.A);
    }

    private static Color ToColor(float[]? value)
    {
        if (value == null || value.Length < 3) return new Color(0.68f, 0.48f, 0.88f);
        return new Color(value[0], value[1], value[2], value.Length > 3 ? value[3] : 1f);
    }

    private static float ReadStudio3DFloat(JsonElement value, float fallback)
    {
        if (value.ValueKind == JsonValueKind.Number && value.TryGetSingle(out var number)) return number;
        if (value.ValueKind == JsonValueKind.String && float.TryParse(value.GetString(), out var parsed)) return parsed;
        return fallback;
    }

    private static Vector3 ToVector3(float[]? value, Vector3 fallback)
    {
        if (value == null || value.Length < 3) return fallback;
        return new Vector3(value[0], value[1], value[2]);
    }

    private static float[] ToArray(Vector3 value) => new[] { value.X, value.Y, value.Z };

    private static float[] ToArray(Color value) => new[] { value.R, value.G, value.B, value.A };

    private void ResetStudio3DClientCamera()
    {
        if (_studio3DClientCamera == null) return;
        _studio3DClientCamera.Position = new Vector3(0, 2.5f, 8);
        _studio3DClientCamera.LookAt(new Vector3(0, 0.5f, 0), Vector3.Up);
    }

    private static void UpdateStudio3DClientMovement(Camera3D camera)
    {
        var direction = Vector3.Zero;
        var forward = -camera.GlobalBasis.Z;
        forward.Y = 0;
        if (forward.LengthSquared() > 0) forward = forward.Normalized();
        var right = camera.GlobalBasis.X;
        right.Y = 0;
        if (right.LengthSquared() > 0) right = right.Normalized();

        if (Input.IsPhysicalKeyPressed(Key.W)) direction += forward;
        if (Input.IsPhysicalKeyPressed(Key.S)) direction -= forward;
        if (Input.IsPhysicalKeyPressed(Key.D)) direction += right;
        if (Input.IsPhysicalKeyPressed(Key.A)) direction -= right;
        if (Input.IsPhysicalKeyPressed(Key.Space)) direction += Vector3.Up;
        if (Input.IsPhysicalKeyPressed(Key.Left)) camera.RotateY(0.01f);
        if (Input.IsPhysicalKeyPressed(Key.Right)) camera.RotateY(-0.01f);

        if (direction.LengthSquared() > 0)
            camera.GlobalPosition += direction.Normalized() * 0.08f;
    }
}

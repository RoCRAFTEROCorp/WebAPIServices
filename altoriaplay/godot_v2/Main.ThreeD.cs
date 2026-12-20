#nullable enable
using Godot;
using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Threading.Tasks;
using AltoriaPlay.Formats;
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
    private Tree? _studio3DHierarchy;
    private LineEdit? _studio3DHierarchyFilter;
    private readonly List<Node3D> _studio3DHierarchyNodes = new();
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
    private Node3D? _studio3DSelectedNode;
    private byte[] _studio3DEditorBinaryTail = Array.Empty<byte>();
    private readonly List<Node3D> _studio3DEditorImportedRoots = new();
    private SpinBox? _studio3DMetallic;
    private SpinBox? _studio3DRoughness;
    private CheckButton? _studio3DTransparent;
    private bool _studio3DUpdatingInspector;
    private bool _studio3DEditorOrbitDragging;
    private Vector3 _studio3DEditorOrbitTarget = Vector3.Zero;
    private float _studio3DEditorOrbitDistance = 12f;
    private float _studio3DEditorOrbitYaw = 0.66f;
    private float _studio3DEditorOrbitPitch = 0.42f;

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
        _studio3DSelectedNode = null;
        _studio3DEditorBinaryTail = Array.Empty<byte>();
        _studio3DEditorRoot = null;
        _studio3DEditorCamera = null;
        _studio3DEditorImportedRoots.Clear();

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
        Add3DToolbarButton(toolbar, "Importar modelo", async () => await ImportStudio3DAssetAsync());
        Add3DToolbarButton(toolbar, "＋ Grupo", AddStudio3DGroup);
        Add3DToolbarButton(toolbar, "＋ Luz", AddStudio3DLight);
        Add3DToolbarButton(toolbar, "＋ Cámara", AddStudio3DCamera);
        Add3DToolbarButton(toolbar, "Duplicar", DuplicateSelectedStudio3DObject);
        Add3DToolbarButton(toolbar, "Eliminar", RemoveSelectedStudio3DObject);
        Add3DToolbarButton(toolbar, "Abrir", async () => await LoadStudio3DEditorSceneAsync());
        Add3DToolbarButton(toolbar, "Guardar como…", async () => await SaveStudio3DEditorSceneAsync());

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
        _studio3DHierarchy = new Tree
        {
            SizeFlagsVertical = SizeFlags.ExpandFill,
            HideRoot = true,
            Columns = 1,
            SelectMode = Tree.SelectModeEnum.Single
        };
        _studio3DHierarchy.ItemSelected += () =>
        {
            var item = _studio3DHierarchy.GetSelected();
            if (item == null) return;
            var index = item.GetMetadata(0).AsInt32();
            SelectStudio3DHierarchyNode(index);
        };
        hierarchyLayout.AddChild(_studio3DHierarchy);

        var viewportContainer = CreateStudio3DViewport(
            "Studio3DEditor", out _, out var worldRoot, out var camera, new Vector3(7, 6, 9));
        _studio3DEditorRoot = worldRoot;
        _studio3DEditorCamera = camera;
        _studio3DEditorOrbitTarget = new Vector3(0, 0.5f, 0);
        var initialOffset = camera.Position - _studio3DEditorOrbitTarget;
        _studio3DEditorOrbitDistance = Math.Max(2f, initialOffset.Length());
        _studio3DEditorOrbitYaw = Mathf.Atan2(initialOffset.X, initialOffset.Z);
        _studio3DEditorOrbitPitch = Mathf.Asin(Mathf.Clamp(initialOffset.Y / _studio3DEditorOrbitDistance, -0.95f, 0.95f));
        viewportContainer.GuiInput += HandleStudio3DEditorViewportInput;
        layout.AddChild(viewportContainer);

        var inspectorPanel = new PanelContainer { CustomMinimumSize = new Vector2(280, 0) };
        layout.AddChild(inspectorPanel);
        var inspector = new VBoxContainer();
        inspector.AddThemeConstantOverride("separation", 6);
        inspectorPanel.AddChild(inspector);

        inspector.AddChild(new Label { Text = "Inspector de escena / instancia" });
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
            GetOrCreateSelectedStudio3DMaterial().AlbedoColor = color;
        };
        inspector.AddChild(_studio3DMaterialColor);
        inspector.AddChild(new Label { Text = "Metallic" });
        _studio3DMetallic = AddStudio3DSpinRow(inspector, "M", 0, 0, 1);
        inspector.AddChild(new Label { Text = "Roughness" });
        _studio3DRoughness = AddStudio3DSpinRow(inspector, "R", 0.78, 0.04, 1);
        _studio3DTransparent = new CheckButton { Text = "Transparencia alfa" };
        inspector.AddChild(_studio3DTransparent);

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
            if (_studio3DSelectedNode == null) return;
            var step = float.Parse(snapStep.GetItemText(snapStep.Selected), System.Globalization.CultureInfo.InvariantCulture);
            var pos = _studio3DSelectedNode.Position;
            _studio3DSelectedNode.Position = new Vector3(
                (float)(Math.Round(pos.X / step) * step),
                (float)(Math.Round(pos.Y / step) * step),
                (float)(Math.Round(pos.Z / step) * step));
            SelectStudio3DHierarchyNode(_studio3DHierarchyNodes.IndexOf(_studio3DSelectedNode));
            Toast($"Posición ajustada a una cuadrícula de {step}.");
        };
        snapRow.AddChild(snapButton);
        inspector.AddChild(snapRow);

        inspector.AddChild(new HSeparator());
        inspector.AddChild(new Label
        {
            Text = "Editor de escena: jerarquía, transformación, materiales PBR, primitivas, grupos, luces, cámaras e importación / exportación. En el viewport: botón derecho + arrastre para orbitar y rueda para acercar / alejar.",
            AutowrapMode = TextServer.AutowrapMode.WordSmart
        });

        var cameraBar = new HBoxContainer();
        cameraBar.AddThemeConstantOverride("separation", 6);
        _pageContainer.AddChild(cameraBar);
        Add3DToolbarButton(cameraBar, "Centrar cámara", ResetStudio3DEditorCamera);
        Add3DToolbarButton(cameraBar, "Zoom +", () => ZoomStudio3DEditorCamera(0.9f));
        Add3DToolbarButton(cameraBar, "Zoom −", () => ZoomStudio3DEditorCamera(1.1f));

        AddStudio3DPrimitive("box");
        return Task.CompletedTask;
    }

    private Task BuildStudio3DClientPage()
    {
        ClearPage();
        AddStudioNavigation();
        AddSectionHeader("▶ Cliente 3D — previsualización de archivos y escenas");
        if (_pageContainer == null) return Task.CompletedTask;

        var toolbar = new HBoxContainer();
        toolbar.AddThemeConstantOverride("separation", 6);
        _pageContainer.AddChild(toolbar);

        var loadButton = new Button { Text = "Abrir GLB / ATPM / ATXM / ATPF" };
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
            Stretch = true,
            MouseFilter = Control.MouseFilterEnum.Stop
        };

        viewport = new SubViewport
        {
            Name = name + "Viewport",
            RenderTargetUpdateMode = SubViewport.UpdateMode.Always,
            OwnWorld3D = true
        };
        container.AddChild(viewport);

        worldRoot = new Node3D { Name = name + "World" };
        viewport.AddChild(worldRoot);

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
        worldRoot.AddChild(ground);

        var light = new DirectionalLight3D
        {
            Name = "KeyLight",
            RotationDegrees = new Vector3(-55, -35, 0),
            LightEnergy = 1.15f,
            ShadowEnabled = true
        };
        worldRoot.AddChild(light);

        camera = new Camera3D
        {
            Name = name + "Camera",
            Current = true,
            Fov = 65
        };
        worldRoot.AddChild(camera);
        // Initialize the camera orientation from the explicit local position.
        // LookAt() reads the global transform, which may not be fully propagated
        // while this SubViewport is still being assembled outside the scene tree.
        var lookTarget = new Vector3(0, 0.5f, 0);
        if (!cameraPosition.IsFinite() || cameraPosition.DistanceSquaredTo(lookTarget) < 0.0001f)
            cameraPosition = new Vector3(7, 6, 9);
        camera.Position = cameraPosition;
        camera.LookAtFromPosition(cameraPosition, lookTarget, Vector3.Up);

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
            GetStudio3DInsertParent(),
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
        RefreshStudio3DEditorSelector(node);
    }

    private Node3D GetStudio3DInsertParent()
    {
        if (_studio3DSelectedNode is MeshInstance3D)
            return _studio3DSelectedNode.GetParent() as Node3D ?? _studio3DEditorRoot!;
        return _studio3DSelectedNode ?? _studio3DEditorRoot!;
    }

    private void AddStudio3DGroup()
    {
        if (_studio3DEditorRoot == null) return;
        var group = new Node3D { Name = "Model_" + (_studio3DEditorRoot.GetChildCount() + 1) };
        GetStudio3DInsertParent().AddChild(group);
        RefreshStudio3DEditorSelector();
        var index = _studio3DHierarchyNodes.IndexOf(group);
        if (index >= 0) SelectStudio3DHierarchyNode(index);
        Toast("Grupo de escena creado. Puedes arrastrar conceptualmente nuevas instancias creándolas mientras el grupo está seleccionado.");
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
        if (node.Mesh is CylinderMesh cylinder)
            return cylinder.TopRadius <= 0.0001f ? "cone" : "cylinder";
        if (node.Mesh is CapsuleMesh) return "capsule";
        if (node.Mesh is TorusMesh) return "torus";
        if (node.Mesh is BoxMesh box && box.Size.Y < 0.1f) return "plane";
        return "box";
    }

    private void RefreshStudio3DEditorSelector(MeshInstance3D? select = null)
    {
        _studio3DEditorObjects.Clear();
        if (_studio3DEditorRoot != null) CollectStudio3DMeshes(_studio3DEditorRoot, _studio3DEditorObjects);
        RefreshStudio3DHierarchy();
        var target = select ?? _studio3DSelectedNode as MeshInstance3D;
        if (target == null && _studio3DSelectedNode == null && _studio3DEditorObjects.Count > 0)
            target = _studio3DEditorObjects[0];
        if (target != null)
        {
            var index = _studio3DHierarchyNodes.IndexOf(target);
            if (index >= 0) SelectStudio3DHierarchyNode(index);
        }
        else if (_studio3DEditorObjects.Count == 0)
        {
            _studio3DSelectedNode = null;
            _studio3DSelectedObject = null;
        }
    }

    private void RefreshStudio3DHierarchy()
    {
        if (_studio3DHierarchy == null) return;
        _studio3DHierarchy.Clear();
        _studio3DHierarchyNodes.Clear();
        var rootItem = _studio3DHierarchy.CreateItem();
        var filter = _studio3DHierarchyFilter?.Text?.Trim() ?? "";
        if (_studio3DEditorRoot != null)
        {
            foreach (Node child in _studio3DEditorRoot.GetChildren())
                AddStudio3DHierarchyItem(child, rootItem, filter);
        }

        if (_studio3DSelectedNode != null)
        {
            var selectedIndex = _studio3DHierarchyNodes.IndexOf(_studio3DSelectedNode);
            if (selectedIndex >= 0)
            {
                foreach (var item in EnumerateTreeItems(rootItem))
                {
                    if (item.GetMetadata(0).AsInt32() == selectedIndex)
                    {
                        item.Select(0);
                        break;
                    }
                }
            }
        }
    }

    private void AddStudio3DHierarchyItem(Node node, TreeItem parent, string filter)
    {
        if (node is not Node3D node3D) return;
        var name = node3D.Name.ToString();
        if (name is "Ground" or "KeyLight" or "Studio3DEditorCamera" or "Studio3DClientCamera") return;
        if (!string.IsNullOrEmpty(filter))
        {
            if (name.Contains(filter, StringComparison.OrdinalIgnoreCase))
            {
                var item = _studio3DHierarchy!.CreateItem(parent);
                var index = _studio3DHierarchyNodes.Count;
                _studio3DHierarchyNodes.Add(node3D);
                item.SetText(0, $"{GetStudio3DNodeGlyph(node3D)} {name}");
                item.SetMetadata(0, index);
                item.SetTooltipText(0, node3D.GetClass());
            }
            foreach (Node child in node3D.GetChildren()) AddStudio3DHierarchyItem(child, parent, filter);
            return;
        }

        var treeItem = _studio3DHierarchy!.CreateItem(parent);
        var nodeIndex = _studio3DHierarchyNodes.Count;
        _studio3DHierarchyNodes.Add(node3D);
        treeItem.SetText(0, $"{GetStudio3DNodeGlyph(node3D)} {name}");
        treeItem.SetMetadata(0, nodeIndex);
        treeItem.SetTooltipText(0, node3D.GetClass());
        foreach (Node child in node3D.GetChildren()) AddStudio3DHierarchyItem(child, treeItem, filter);
    }

    private static System.Collections.Generic.IEnumerable<TreeItem> EnumerateTreeItems(TreeItem parent)
    {
        for (var child = parent.GetFirstChild(); child != null; child = child.GetNext())
        {
            yield return child;
            foreach (var descendant in EnumerateTreeItems(child)) yield return descendant;
        }
    }

    private static string GetStudio3DNodeGlyph(Node3D node) => node switch
    {
        MeshInstance3D => "◇",
        OmniLight3D or DirectionalLight3D or SpotLight3D => "☼",
        Camera3D => "▣",
        _ => "▸"
    };

    private void SelectStudio3DEditorObject(int index)
    {
        if (index < 0 || index >= _studio3DEditorObjects.Count) return;
        var nodeIndex = _studio3DHierarchyNodes.IndexOf(_studio3DEditorObjects[index]);
        if (nodeIndex >= 0) SelectStudio3DHierarchyNode(nodeIndex);
    }

    private void SelectStudio3DHierarchyNode(int index)
    {
        if (index < 0 || index >= _studio3DHierarchyNodes.Count) return;
        var node = _studio3DHierarchyNodes[index];
        _studio3DSelectedNode = node;
        _studio3DSelectedObject = node as MeshInstance3D;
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
        var material = GetSelectedStudio3DMaterial();
        if (_studio3DMaterialColor != null)
        {
            _studio3DMaterialColor.Disabled = material == null;
            if (material != null) _studio3DMaterialColor.Color = material.AlbedoColor;
        }
        if (_studio3DMetallic != null) _studio3DMetallic.Editable = material != null;
        if (_studio3DRoughness != null) _studio3DRoughness.Editable = material != null;
        if (_studio3DTransparent != null) _studio3DTransparent.Disabled = material == null;
        SetSpin(_studio3DMetallic, material?.Metallic ?? 0f);
        SetSpin(_studio3DRoughness, material?.Roughness ?? 0.78f);
        if (_studio3DTransparent != null) _studio3DTransparent.ButtonPressed = material?.Transparency == BaseMaterial3D.TransparencyEnum.Alpha;
        _studio3DUpdatingInspector = false;
        RefreshStudio3DHierarchy();
    }

    private static void SetSpin(SpinBox? spin, float value)
    {
        if (spin != null) spin.Value = value;
    }

    private void ApplySelectedStudio3DTransform()
    {
        var node = _studio3DSelectedNode;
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

        if (_studio3DSelectedObject != null)
        {
            var material = GetOrCreateSelectedStudio3DMaterial();
            material.Metallic = (float)(_studio3DMetallic?.Value ?? material.Metallic);
            material.Roughness = (float)(_studio3DRoughness?.Value ?? material.Roughness);
            if (_studio3DTransparent?.ButtonPressed == true)
                material.Transparency = BaseMaterial3D.TransparencyEnum.Alpha;
            else if (material.Transparency == BaseMaterial3D.TransparencyEnum.Alpha)
                material.Transparency = BaseMaterial3D.TransparencyEnum.Disabled;
        }
        RefreshStudio3DEditorSelector(_studio3DSelectedObject);
        Toast("Propiedades de la instancia aplicadas.");
    }

    private void DuplicateSelectedStudio3DObject()
    {
        var original = _studio3DSelectedNode;
        if (original == null) return;
        var duplicate = original.Duplicate() as Node3D;
        if (duplicate == null) { Toast("No se pudo duplicar la instancia seleccionada.", true); return; }
        duplicate.Name = original.Name + "_Copy";
        original.GetParent()?.AddChild(duplicate);
        duplicate.Position += new Vector3(1, 0, 0);
        RefreshStudio3DEditorSelector();
        var index = _studio3DHierarchyNodes.IndexOf(duplicate);
        if (index >= 0) SelectStudio3DHierarchyNode(index);
        Toast("Instancia duplicada con su jerarquía y recursos.");
    }

    private void RemoveSelectedStudio3DObject()
    {
        var node = _studio3DSelectedNode;
        if (node == null || node == _studio3DEditorRoot) return;
        node.GetParent()?.RemoveChild(node);
        node.QueueFree();
        _studio3DSelectedNode = null;
        _studio3DSelectedObject = null;
        RefreshStudio3DEditorSelector();
        Toast("Instancia eliminada de la escena.");
    }

    private void FocusSelectedStudio3DObject()
    {
        if (_studio3DEditorCamera == null || _studio3DSelectedNode == null) return;
        _studio3DEditorOrbitTarget = _studio3DSelectedNode is MeshInstance3D mesh && mesh.Mesh != null
            ? mesh.GlobalPosition + mesh.Mesh.GetAabb().GetCenter()
            : _studio3DSelectedNode.GlobalPosition;
        _studio3DEditorOrbitDistance = Math.Clamp(_studio3DEditorOrbitDistance, 3f, 40f);
        UpdateStudio3DEditorOrbitCamera();
    }

    private void HandleStudio3DEditorViewportInput(InputEvent input)
    {
        if (_studio3DEditorCamera == null) return;
        if (input is InputEventMouseButton mouseButton)
        {
            if (mouseButton.ButtonIndex == MouseButton.Right)
            {
                _studio3DEditorOrbitDragging = mouseButton.Pressed;
                if (_studio3DEditorOrbitDragging) GetViewport().SetInputAsHandled();
                return;
            }
            if (mouseButton.Pressed && mouseButton.ButtonIndex is MouseButton.WheelUp or MouseButton.WheelDown)
            {
                _studio3DEditorOrbitDistance = Mathf.Clamp(
                    _studio3DEditorOrbitDistance * (mouseButton.ButtonIndex == MouseButton.WheelUp ? 0.88f : 1.14f), 1.5f, 250f);
                UpdateStudio3DEditorOrbitCamera();
                GetViewport().SetInputAsHandled();
                return;
            }
        }
        else if (input is InputEventMouseMotion motion && _studio3DEditorOrbitDragging)
        {
            _studio3DEditorOrbitYaw -= motion.Relative.X * 0.008f;
            _studio3DEditorOrbitPitch = Mathf.Clamp(_studio3DEditorOrbitPitch - motion.Relative.Y * 0.008f, -1.45f, 1.45f);
            UpdateStudio3DEditorOrbitCamera();
            GetViewport().SetInputAsHandled();
        }
    }

    private void UpdateStudio3DEditorOrbitCamera()
    {
        if (_studio3DEditorCamera == null) return;
        var horizontal = Mathf.Cos(_studio3DEditorOrbitPitch) * _studio3DEditorOrbitDistance;
        var offset = new Vector3(
            Mathf.Sin(_studio3DEditorOrbitYaw) * horizontal,
            Mathf.Sin(_studio3DEditorOrbitPitch) * _studio3DEditorOrbitDistance,
            Mathf.Cos(_studio3DEditorOrbitYaw) * horizontal);
        _studio3DEditorCamera.GlobalPosition = _studio3DEditorOrbitTarget + offset;
        _studio3DEditorCamera.LookAt(_studio3DEditorOrbitTarget, Vector3.Up);
    }

    private void ResetSelectedStudio3DTransform()
    {
        if (_studio3DSelectedNode == null) return;
        _studio3DSelectedNode.Position = Vector3.Zero;
        _studio3DSelectedNode.RotationDegrees = Vector3.Zero;
        _studio3DSelectedNode.Scale = Vector3.One;
        RefreshStudio3DEditorSelector(_studio3DSelectedObject);
        Toast("Transformación restablecida.");
    }

    private void ResetStudio3DEditorCamera()
    {
        if (_studio3DEditorCamera == null) return;
        _studio3DEditorOrbitTarget = new Vector3(0, 0.5f, 0);
        _studio3DEditorOrbitDistance = 12f;
        _studio3DEditorOrbitYaw = 0.66f;
        _studio3DEditorOrbitPitch = 0.42f;
        UpdateStudio3DEditorOrbitCamera();
    }

    private void ZoomStudio3DEditorCamera(float factor)
    {
        _studio3DEditorOrbitDistance = Mathf.Clamp(_studio3DEditorOrbitDistance * factor, 1.5f, 250f);
        UpdateStudio3DEditorOrbitCamera();
    }

    private async Task SaveStudio3DEditorSceneAsync()
    {
        try
        {
            if (_studio3DEditorRoot == null) throw new InvalidOperationException("El editor 3D no está inicializado.");
            var path = await PickSaveFileAsync("Exportar escena o modelo", "escena.atpf");
            if (string.IsNullOrWhiteSpace(path)) return;
            var documentName = Path.GetFileNameWithoutExtension(path);
            var extension = Path.GetExtension(path).ToLowerInvariant();
            byte[] bytes;
            switch (extension)
            {
                case ".atpf":
                    bytes = AltoriaPlaceImporter.Export(_studio3DEditorRoot, documentName);
                    var normalized = AtpfCodec.NormalizeForPublishing(bytes, documentName);
                    if (!normalized.ok) throw new InvalidDataException(normalized.error);
                    bytes = normalized.bytes;
                    break;
                case ".atpm": bytes = AltoriaModelExporter.Export(_studio3DEditorRoot, documentName, "ATPM"); break;
                case ".atml": bytes = AltoriaModelExporter.Export(_studio3DEditorRoot, documentName, "ATML"); break;
                case ".atxm": bytes = AltoriaModelExporter.Export(_studio3DEditorRoot, documentName, "ATXM"); break;
                case ".glb":
                case ".gltf":
                    AltoriaGLBImporter.ExportFile(_studio3DEditorRoot, path);
                    Toast($"Escena exportada: {Path.GetFileName(path)}");
                    return;
                default: throw new InvalidDataException("Formato de salida no compatible. Usa ATPF, ATPM, ATML, ATXM, GLB o glTF.");
            }
            await File.WriteAllBytesAsync(path, bytes);
            Toast($"Escena exportada: {Path.GetFileName(path)} · {bytes.Length / 1024} KiB");
        }
        catch (Exception ex) { Toast("No se pudo guardar la escena: " + ex.Message, true); }
    }

    private async Task ImportStudio3DAssetAsync()
    {
        try
        {
            if (_studio3DEditorRoot == null) throw new InvalidOperationException("El editor 3D no está inicializado.");
            var path = await PickAssetFileAsync("Importar modelo o escena Altoria");
            if (string.IsNullOrWhiteSpace(path)) return;
            var imported = AltoriaAssetImportService.ImportFile(path);
            imported.Name = Path.GetFileNameWithoutExtension(path);
            _studio3DEditorRoot.AddChild(imported);
            _studio3DEditorImportedRoots.Add(imported);
            CollectStudio3DMeshes(imported, _studio3DEditorObjects);
            RefreshStudio3DEditorSelector(_studio3DEditorObjects.Count > 0 ? _studio3DEditorObjects[^1] : null);
            Toast($"Importado {Path.GetFileName(path)} · {_studio3DEditorObjects.Count} mallas en escena.");
        }
        catch (Exception ex) { Toast("No se pudo importar el recurso: " + ex.Message, true); }
    }

    private static void CollectStudio3DMeshes(Node node, List<MeshInstance3D> output)
    {
        var name = node.Name.ToString();
        if (name is "Ground" or "KeyLight" or "Studio3DEditorCamera" or "Studio3DClientCamera") return;
        if (node is MeshInstance3D mesh && mesh.Mesh != null) output.Add(mesh);
        foreach (Node child in node.GetChildren()) CollectStudio3DMeshes(child, output);
    }

    private void ClearStudio3DEditorContents()
    {
        if (_studio3DEditorRoot == null) return;
        foreach (Node child in _studio3DEditorRoot.GetChildren())
        {
            var name = child.Name.ToString();
            if (name is "Ground" or "KeyLight" or "Studio3DEditorCamera") continue;
            _studio3DEditorRoot.RemoveChild(child);
            child.QueueFree();
        }
        _studio3DEditorObjects.Clear();
        _studio3DEditorImportedRoots.Clear();
        _studio3DSelectedObject = null;
        _studio3DSelectedNode = null;
    }

    private async Task LoadStudio3DEditorSceneAsync()
    {
        try
        {
            if (_studio3DEditorRoot == null) return;
            var path = await PickAssetFileAsync("Abrir escena o modelo");
            if (string.IsNullOrWhiteSpace(path)) return;
            var imported = AltoriaAssetImportService.ImportFile(path);
            ClearStudio3DEditorContents();
            imported.Name = Path.GetFileNameWithoutExtension(path);
            _studio3DEditorRoot.AddChild(imported);
            _studio3DEditorImportedRoots.Add(imported);
            CollectStudio3DMeshes(imported, _studio3DEditorObjects);
            RefreshStudio3DEditorSelector(_studio3DEditorObjects.Count > 0 ? _studio3DEditorObjects[0] : null);
            Toast($"Escena cargada: {_studio3DEditorObjects.Count} mallas · {Path.GetFileName(path)}");
        }
        catch (Exception ex) { Toast("No se pudo abrir la escena: " + ex.Message, true); }
    }

    private async Task LoadStudio3DClientSceneAsync()
    {
        try
        {
            var path = await PickAssetFileAsync("Abrir archivo para previsualizar");
            if (string.IsNullOrWhiteSpace(path)) return;
            if (_studio3DClientContent == null) return;
            foreach (var child in _studio3DClientContent.GetChildren())
            {
                _studio3DClientContent.RemoveChild(child);
                child.QueueFree();
            }
            var imported = AltoriaAssetImportService.ImportFile(path);
            _studio3DClientContent.AddChild(imported);
            Toast($"Preview cargada: {Path.GetFileName(path)}");
        }
        catch (Exception ex) { Toast("No se pudo cargar la previsualización: " + ex.Message, true); }
    }

    private void AddStudio3DLight()
    {
        if (_studio3DEditorRoot == null) return;
        var selectedPosition = _studio3DSelectedNode?.Position ?? Vector3.Zero;
        var light = new OmniLight3D
        {
            Name = "PointLight_" + (_studio3DEditorRoot.GetChildCount() + 1),
            Position = selectedPosition + new Vector3(0, 3, 0),
            OmniRange = 12f,
            LightEnergy = 1.5f,
            ShadowEnabled = true
        };
        GetStudio3DInsertParent().AddChild(light);
        RefreshStudio3DEditorSelector();
        var index = _studio3DHierarchyNodes.IndexOf(light);
        if (index >= 0) SelectStudio3DHierarchyNode(index);
        Toast("Luz puntual añadida a la escena.");
    }

    private void AddStudio3DCamera()
    {
        if (_studio3DEditorRoot == null) return;
        var camera = new Camera3D
        {
            Name = "Camera_" + (_studio3DEditorRoot.GetChildCount() + 1),
            Position = (_studio3DSelectedNode?.Position ?? Vector3.Zero) + new Vector3(0, 2, 6),
            Fov = 70
        };
        camera.LookAt(_studio3DSelectedNode?.GlobalPosition ?? Vector3.Zero, Vector3.Up);
        GetStudio3DInsertParent().AddChild(camera);
        RefreshStudio3DEditorSelector();
        var index = _studio3DHierarchyNodes.IndexOf(camera);
        if (index >= 0) SelectStudio3DHierarchyNode(index);
        Toast("Cámara añadida a la escena.");
    }

    private StandardMaterial3D? GetSelectedStudio3DMaterial()
    {
        var node = _studio3DSelectedObject;
        if (node == null) return null;
        if (node.MaterialOverride is StandardMaterial3D overrideMaterial) return overrideMaterial;
        if (node.Mesh != null && node.Mesh.GetSurfaceCount() > 0)
        {
            var active = node.GetActiveMaterial(0) as StandardMaterial3D;
            return active;
        }
        return null;
    }

    private StandardMaterial3D GetOrCreateSelectedStudio3DMaterial()
    {
        var node = _studio3DSelectedObject ?? throw new InvalidOperationException("No hay una malla seleccionada.");
        if (node.MaterialOverride is StandardMaterial3D overrideMaterial) return overrideMaterial;
        var active = GetSelectedStudio3DMaterial();
        var copy = active != null ? (StandardMaterial3D)active.Duplicate() : new StandardMaterial3D();
        node.MaterialOverride = copy;
        return copy;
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

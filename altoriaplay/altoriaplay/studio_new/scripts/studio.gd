extends Control

var tree: Tree
var inspector: VBoxContainer
var script_editor: TextEdit
var viewport: SubViewport
var project: Dictionary = {}
var selected_id := ""
var save_path := "user://untitled.altoria.json"

func _ready() -> void:
    AltoriaPlatform.start_presence("studio")
    _build_shell()
    _new_project()

func _exit_tree() -> void:
    if is_inside_tree() and AltoriaPlatform.is_authenticated():
        AltoriaPlatform.end_presence("studio")

func _build_shell() -> void:
    var root := VBoxContainer.new()
    root.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
    add_child(root)
    var toolbar := HBoxContainer.new()
    root.add_child(toolbar)
    _add_button(toolbar, "New", _new_project)
    _add_button(toolbar, "Open", _open_project)
    _add_button(toolbar, "Save", _save_project)
    _add_button(toolbar, "Publish", _publish_project)
    _add_button(toolbar, "Play Test", _play_test)
    _add_button(toolbar, "Back to Player", func(): queue_free(); get_tree().root.get_node("AltoriaPlay").show())
    var body := HBoxContainer.new()
    body.size_flags_vertical = Control.SIZE_EXPAND_FILL
    root.add_child(body)
    tree = Tree.new()
    tree.custom_minimum_size.x = 230
    tree.item_selected.connect(_on_tree_selected)
    body.add_child(tree)
    var center := VBoxContainer.new()
    center.size_flags_horizontal = Control.SIZE_EXPAND_FILL
    body.add_child(center)
    var viewport_frame := SubViewportContainer.new()
    viewport_frame.size_flags_vertical = Control.SIZE_EXPAND_FILL
    viewport_frame.size_flags_horizontal = Control.SIZE_EXPAND_FILL
    viewport_frame.stretch = true
    center.add_child(viewport_frame)
    viewport = SubViewport.new()
    viewport.size = Vector2i(900, 520)
    viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
    viewport_frame.add_child(viewport)
    var world := Node3D.new()
    world.name = "World"
    viewport.add_child(world)
    var camera := Camera3D.new()
    camera.position = Vector3(8, 7, 10)
    camera.look_at(Vector3.ZERO)
    world.add_child(camera)
    var light := DirectionalLight3D.new()
    light.rotation_degrees = Vector3(-45, -35, 0)
    world.add_child(light)
    var floor := MeshInstance3D.new()
    var floor_mesh := BoxMesh.new()
    floor_mesh.size = Vector3(20, 0.2, 20)
    floor.mesh = floor_mesh
    floor.position.y = -0.1
    world.add_child(floor)
    var script_label := Label.new()
    script_label.text = "Luau Script Source (preserved in project)"
    center.add_child(script_label)
    script_editor = TextEdit.new()
    script_editor.custom_minimum_size.y = 170
    script_editor.placeholder_text = "-- Write Luau scripts for your Altoria experience"
    center.add_child(script_editor)
    inspector = VBoxContainer.new()
    inspector.custom_minimum_size.x = 260
    body.add_child(inspector)

func _new_project() -> void:
    project = {"format": "altoria-godot-project", "version": 1, "name": "Untitled Place", "description": "", "instances": [
        {"id": "root", "parent_id": "", "class_name": "DataModel", "name": "game", "properties": {}},
        {"id": "workspace", "parent_id": "root", "class_name": "Workspace", "name": "Workspace", "properties": {}},
        {"id": "spawn", "parent_id": "workspace", "class_name": "SpawnLocation", "name": "SpawnLocation", "properties": {"position": "0,0.5,0"}},
        {"id": "part1", "parent_id": "workspace", "class_name": "Part", "name": "Part", "properties": {"position": "0,2,0", "size": "2,2,2"}}
    ], "scripts": []}
    _refresh_tree()

func _refresh_tree() -> void:
    tree.clear()
    var root_item := tree.create_item()
    root_item.set_text(0, "game")
    root_item.set_metadata(0, "root")
    _add_children(root_item, "root")
    tree.get_root().select(0)

func _add_children(parent_item: TreeItem, parent_id: String) -> void:
    for instance in project.instances:
        if str(instance.parent_id) == parent_id:
            var item := tree.create_item(parent_item)
            item.set_text(0, str(instance.name))
            item.set_metadata(0, str(instance.id))
            _add_children(item, str(instance.id))

func _on_tree_selected() -> void:
    var item := tree.get_selected()
    if item == null: return
    selected_id = str(item.get_metadata(0))
    _show_inspector()

func _show_inspector() -> void:
    for child in inspector.get_children(): child.queue_free()
    for instance in project.instances:
        if str(instance.id) == selected_id:
            var heading := Label.new()
            heading.text = "%s  (%s)" % [instance.name, instance["class_name"]]
            inspector.add_child(heading)
            var name_edit := LineEdit.new()
            name_edit.text = str(instance.name)
            inspector.add_child(name_edit)
            name_edit.text_submitted.connect(func(value): instance.name = value; _refresh_tree())
            var props: Dictionary = instance.get("properties", {})
            for key in props.keys():
                var edit := LineEdit.new()
                edit.text = str(props[key])
                inspector.add_child(Label.new())
                inspector.add_child(edit)
                edit.text_submitted.connect(func(value): props[key] = value)
            var remove := Button.new()
            remove.text = "Delete instance"
            remove.pressed.connect(func(): project.instances.erase(instance); _refresh_tree())
            inspector.add_child(remove)
            break
    var add_part := Button.new()
    add_part.text = "+ Add Part"
    add_part.pressed.connect(_add_part)
    inspector.add_child(add_part)
    var add_script := Button.new()
    add_script.text = "+ Save Luau Script"
    add_script.pressed.connect(_save_script)
    inspector.add_child(add_script)

func _add_part() -> void:
    var id := "part_%d" % Time.get_ticks_msec()
    project.instances.append({"id": id, "parent_id": "workspace", "class_name": "Part", "name": "Part", "properties": {"position": "0,3,0", "size": "2,2,2"}})
    _refresh_tree()

func _save_script() -> void:
    project.scripts.append({"name": "Script_%d" % project.scripts.size(), "source": script_editor.text, "language": "Luau"})
    script_editor.clear()

func _save_project() -> void:
    var file := FileAccess.open(save_path, FileAccess.WRITE)
    if file:
        file.store_string(JSON.stringify(project, "\t"))
        file.close()

func _open_project() -> void:
    if not FileAccess.file_exists(save_path): return
    var file := FileAccess.open(save_path, FileAccess.READ)
    var parsed: Variant = JSON.parse_string(file.get_as_text())
    if parsed is Dictionary:
        project = parsed
        _refresh_tree()

func _publish_project() -> void:
    # Upload/publish is intentionally delegated to the authenticated HTTP API.
    var status := Label.new()
    status.text = "Publishing requires a platform game ID and ATPF export. Use the backend publish API."
    inspector.add_child(status)

func _play_test() -> void:
    var world := Node3D.new()
    world.name = "LocalPlayTest"
    var mesh_instance := MeshInstance3D.new()
    mesh_instance.mesh = BoxMesh.new()
    world.add_child(mesh_instance)
    viewport.add_child(world)

func _add_button(parent: Node, caption: String, callback: Callable) -> void:
    var b := Button.new()
    b.text = caption
    b.pressed.connect(callback)
    parent.add_child(b)

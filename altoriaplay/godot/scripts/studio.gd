extends Control

const FormatCodec = preload("res://autoload/format_codec.gd")

var project_data: Dictionary = {}
var selected_id: String = ""
var tree: Tree
var inspector: VBoxContainer
var viewport: SubViewport
var world: Node3D
var status: Label
var undo_redo: UndoRedo

func _ready() -> void:
    undo_redo = UndoRedo.new()
    _build_editor()
    _new_project()
    if AltoriaPlatform.is_authenticated():
        var presence = await AltoriaPlatform.start_presence("studio")
        if not presence.get("ok", false):
            status.text = "Studio ready; presence unavailable"

func _build_editor() -> void:
    var root = VBoxContainer.new()
    root.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
    add_child(root)
    var toolbar = HBoxContainer.new()
    root.add_child(toolbar)
    _toolbar_button(toolbar, "New", _new_project)
    _toolbar_button(toolbar, "Add Part", _add_part)
    _toolbar_button(toolbar, "Delete", _delete_selected)
    _toolbar_button(toolbar, "Undo", _undo)
    _toolbar_button(toolbar, "Redo", _redo)
    _toolbar_button(toolbar, "Open", _open_project)
    _toolbar_button(toolbar, "Save ATPF", _save_project)
    _toolbar_button(toolbar, "Import Asset", _import_asset)
    _toolbar_button(toolbar, "Back to Player", _back)
    var split = HSplitContainer.new()
    split.size_flags_vertical = Control.SIZE_EXPAND_FILL
    root.add_child(split)
    tree = Tree.new()
    tree.custom_minimum_size.x = 220
    tree.hide_root = true
    tree.item_selected.connect(_on_tree_selected)
    split.add_child(tree)
    var center = VBoxContainer.new()
    center.size_flags_horizontal = Control.SIZE_EXPAND_FILL
    split.add_child(center)
    var preview = SubViewportContainer.new()
    preview.size_flags_vertical = Control.SIZE_EXPAND_FILL
    preview.size_flags_horizontal = Control.SIZE_EXPAND_FILL
    center.add_child(preview)
    viewport = SubViewport.new()
    viewport.size = Vector2i(900, 600)
    viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
    preview.add_child(viewport)
    world = Node3D.new()
    viewport.add_child(world)
    var camera = Camera3D.new()
    camera.position = Vector3(8, 7, 10)
    camera.look_at(Vector3.ZERO)
    world.add_child(camera)
    var light = DirectionalLight3D.new()
    light.rotation_degrees = Vector3(-50, -30, 0)
    world.add_child(light)
    var ground = MeshInstance3D.new()
    var ground_mesh = PlaneMesh.new()
    ground_mesh.size = Vector2(30, 30)
    ground.mesh = ground_mesh
    world.add_child(ground)
    inspector = VBoxContainer.new()
    inspector.custom_minimum_size.x = 240
    split.add_child(inspector)
    status = Label.new()
    root.add_child(status)

func _toolbar_button(parent: Node, caption: String, callback: Callable) -> void:
    var button = Button.new()
    button.text = caption
    button.pressed.connect(callback)
    parent.add_child(button)

func _new_project() -> void:
    project_data = {"name": "Untitled Experience", "format": "ATPF", "version": 1, "instances": []}
    selected_id = ""
    _add_instance("Workspace", "Folder", Vector3.ZERO)
    _add_instance("Part", "Part", Vector3(0, 1, 0))
    _refresh_tree()
    _rebuild_scene()
    status.text = "New project"

func _add_instance(instance_name: String, class_type: String, position: Vector3) -> void:
    var new_id = "node_%d" % Time.get_ticks_usec()
    var transform = [1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,position.x,position.y,position.z,1.0]
    project_data["instances"].append({"id": new_id, "parent_id": "", "name": instance_name, "class": class_type, "transform": transform, "properties": {}})

func _add_part() -> void:
    _add_instance("Part", "Part", Vector3(0, 1, 0))
    _refresh_tree()
    _rebuild_scene()
    status.text = "Part added"

func _refresh_tree() -> void:
    tree.clear()
    var root_item = tree.create_item()
    root_item.set_text(0, str(project_data.get("name", "Experience")))
    for instance in project_data.get("instances", []):
        var item = tree.create_item(root_item)
        item.set_text(0, str(instance.get("name", "Instance")))
        item.set_metadata(0, str(instance.get("id", "")))

func _on_tree_selected() -> void:
    var item = tree.get_selected()
    if item == null:
        return
    selected_id = str(item.get_metadata(0))
    _show_inspector()

func _find_selected() -> Dictionary:
    for instance in project_data.get("instances", []):
        if str(instance.get("id", "")) == selected_id:
            return instance
    return {}

func _show_inspector() -> void:
    for child in inspector.get_children():
        child.queue_free()
    var instance = _find_selected()
    if instance.is_empty():
        return
    var name_edit = LineEdit.new()
    name_edit.text = str(instance.get("name", "Instance"))
    inspector.add_child(name_edit)
    var rename = Button.new()
    rename.text = "Apply name"
    rename.pressed.connect(func(): _rename_selected(name_edit.text))
    inspector.add_child(rename)
    var values: Array = instance.get("transform", [])
    for axis_index in range(3):
        var spin = SpinBox.new()
        spin.min_value = -10000.0
        spin.max_value = 10000.0
        spin.step = 0.1
        if values.size() == 16:
            spin.value = float(values[12 + axis_index])
        inspector.add_child(spin)
        var axis = axis_index
        spin.value_changed.connect(func(value: float): _set_position_axis(axis, value))

func _rename_selected(value: String) -> void:
    var instance = _find_selected()
    if instance.is_empty():
        return
    var old = str(instance.get("name", ""))
    undo_redo.create_action("Rename instance")
    undo_redo.add_do_method(self, "_apply_name", selected_id, value)
    undo_redo.add_undo_method(self, "_apply_name", selected_id, old)
    undo_redo.commit_action()
    _refresh_tree()

func _apply_name(node_id: String, value: String) -> void:
    for instance in project_data.get("instances", []):
        if str(instance.get("id", "")) == node_id:
            instance["name"] = value
    _refresh_tree()

func _set_position_axis(axis: int, value: float) -> void:
    var instance = _find_selected()
    if instance.is_empty():
        return
    var values: Array = instance.get("transform", []).duplicate()
    if values.size() != 16:
        return
    var old = float(values[12 + axis])
    if is_equal_approx(old, value):
        return
    undo_redo.create_action("Move instance")
    undo_redo.add_do_method(self, "_apply_axis", selected_id, axis, value)
    undo_redo.add_undo_method(self, "_apply_axis", selected_id, axis, old)
    undo_redo.commit_action()

func _apply_axis(node_id: String, axis: int, value: float) -> void:
    for instance in project_data.get("instances", []):
        if str(instance.get("id", "")) == node_id:
            var values: Array = instance.get("transform", []).duplicate()
            if values.size() == 16:
                values[12 + axis] = value
                instance["transform"] = values
    _rebuild_scene()

func _delete_selected() -> void:
    if selected_id.is_empty():
        return
    var removed: Dictionary = {}
    var items: Array = project_data.get("instances", [])
    for index in range(items.size() - 1, -1, -1):
        if str(items[index].get("id", "")) == selected_id:
            removed = items[index].duplicate(true)
            items.remove_at(index)
    project_data["instances"] = items
    selected_id = ""
    _refresh_tree()
    _rebuild_scene()

func _rebuild_scene() -> void:
    for child in world.get_children():
        if child is MeshInstance3D and child.name.begins_with("AP_"):
            child.queue_free()
    for instance in project_data.get("instances", []):
        if str(instance.get("class", "")) != "Part":
            continue
        var mesh_instance = MeshInstance3D.new()
        mesh_instance.name = "AP_" + str(instance.get("id", "part"))
        mesh_instance.mesh = BoxMesh.new()
        var values: Array = instance.get("transform", [])
        if values.size() == 16:
            mesh_instance.position = Vector3(float(values[12]), float(values[13]), float(values[14]))
        world.add_child(mesh_instance)

func _undo() -> void:
    if undo_redo.has_undo():
        undo_redo.undo()

func _redo() -> void:
    if undo_redo.has_redo():
        undo_redo.redo()

func _save_project() -> void:
    var encoded: PackedByteArray = FormatCodec.encode_atpf(project_data)
    if encoded.is_empty():
        status.text = "ATPF validation failed; project was not saved"
        return
    var file := FileAccess.open("user://untitled.atpf", FileAccess.WRITE)
    if file == null:
        status.text = "Could not save project: %s" % error_string(FileAccess.get_open_error())
        return
    file.store_buffer(encoded)
    file.close()
    status.text = "Saved ATPF project to user://untitled.atpf"

func _open_project() -> void:
    var dialog := FileDialog.new()
    dialog.file_mode = FileDialog.FILE_MODE_OPEN_FILE
    dialog.access = FileDialog.ACCESS_FILESYSTEM
    dialog.add_filter("*.atpf ; Altoria Place")
    dialog.file_selected.connect(_load_project_file)
    add_child(dialog)
    dialog.popup_centered_ratio(0.7)

func _load_project_file(path: String) -> void:
    var file := FileAccess.open(path, FileAccess.READ)
    if file == null:
        status.text = "Could not open project file"
        return
    var raw := file.get_buffer(file.get_length())
    file.close()
    var decoded: Dictionary = FormatCodec.detect_and_decode(raw)
    if not decoded.get("ok", false):
        status.text = str(decoded.get("error", "Invalid project file"))
        return
    var loaded: Variant = decoded.get("document", {})
    if not loaded is Dictionary:
        status.text = "Project document is invalid"
        return
    project_data = loaded
    selected_id = ""
    _refresh_tree()
    _rebuild_scene()
    status.text = "Opened %s" % path

func _import_asset() -> void:
    var dialog := FileDialog.new()
    dialog.file_mode = FileDialog.FILE_MODE_OPEN_FILE
    dialog.access = FileDialog.ACCESS_FILESYSTEM
    dialog.file_selected.connect(_import_asset_file)
    add_child(dialog)
    dialog.popup_centered_ratio(0.7)

func _import_asset_file(path: String) -> void:
    var file := FileAccess.open(path, FileAccess.READ)
    if file == null:
        status.text = "Could not read asset"
        return
    var bytes := file.get_buffer(file.get_length())
    file.close()
    if bytes.size() > 50 * 1024 * 1024:
        status.text = "Asset exceeds 50 MiB import limit"
        return
    var assets: Array = project_data.get("assets", [])
    assets.append({"name": path.get_file(), "size": bytes.size(), "data_b64": Marshalls.raw_to_base64(bytes), "sha256": bytes.sha256_text()})
    project_data["assets"] = assets
    status.text = "Imported asset: %s" % path.get_file()

func _back() -> void:
    if AltoriaPlatform.is_authenticated():
        await AltoriaPlatform.end_presence("studio")
    get_tree().change_scene_to_file("res://scenes/launcher.tscn")

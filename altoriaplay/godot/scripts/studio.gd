extends Control

const Codec = preload("res://autoload/format_codec.gd")
var tree: Tree
var inspector: VBoxContainer
var script_editor: TextEdit
var viewport: SubViewport
var world_root: Node3D
var asset_list: ItemList
var status_label: Label
var project: Dictionary = {}
var selected_id := ""
var save_path := "user://untitled.atpf"
var game_id := 0
var undo_redo := UndoRedo.new()
var runtime_nodes: Dictionary = {}
var assets: Array[Dictionary] = []
var gizmo_root: Node3D
var _dragging_gizmo := false
var _drag_axis := ""
var _drag_start_value := 0.0
var _drag_current_value := 0.0
var _closing := false

func _ready() -> void:
	_build_shell()
	_new_project()
	if AltoriaPlatform.is_authenticated():
		var presence_result: Dictionary = await AltoriaPlatform.start_presence("studio")
		if not presence_result.ok:
			_set_status("Studio opened, but presence could not be started: " + str(presence_result.error))

func _exit_tree() -> void:
	if not _closing and AltoriaPlatform.is_authenticated():
		AltoriaPlatform.end_presence("studio")

func _build_shell() -> void:
	var root := VBoxContainer.new()
	root.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(root)
	var toolbar := HBoxContainer.new()
	root.add_child(toolbar)
	_add_button(toolbar, "New", _new_project)
	_add_button(toolbar, "Open", _open_project)
	_add_button(toolbar, "Save ATPF", _save_project)
	_add_button(toolbar, "Save Draft", _save_draft)
	_add_button(toolbar, "Versions", _show_versions)
	_add_button(toolbar, "Undo", func(): undo_redo.undo())
	_add_button(toolbar, "Redo", func(): undo_redo.redo())
	_add_button(toolbar, "Add Part", _add_part)
	_add_button(toolbar, "Move Gizmo", _refresh_gizmo)
	_add_button(toolbar, "Import Asset", _import_asset)
	_add_button(toolbar, "Upload Asset", _upload_selected_asset)
	_add_button(toolbar, "Assets", _refresh_assets)
	_add_button(toolbar, "Publish", _publish_project)
	_add_button(toolbar, "Play Test", _play_test)
	_add_button(toolbar, "Back", _back_to_launcher)
	status_label = Label.new()
	root.add_child(status_label)
	var body := HBoxContainer.new()
	body.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_child(body)
	tree = Tree.new()
	tree.custom_minimum_size.x = 220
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
	viewport.size = Vector2i(1000, 650)
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	viewport.physics_object_picking = true
	viewport_frame.add_child(viewport)
	world_root = Node3D.new()
	world_root.name = "World"
	viewport.add_child(world_root)
	var camera := Camera3D.new()
	camera.current = true
	camera.position = Vector3(9, 8, 12)
	camera.look_at(Vector3.ZERO)
	world_root.add_child(camera)
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-48, -35, 0)
	world_root.add_child(light)
	var floor := MeshInstance3D.new()
	floor.name = "Floor"
	var floor_mesh := BoxMesh.new()
	floor_mesh.size = Vector3(40, 0.2, 40)
	floor.mesh = floor_mesh
	floor.position.y = -0.1
	world_root.add_child(floor)
	gizmo_root = Node3D.new()
	gizmo_root.name = "TransformGizmo"
	world_root.add_child(gizmo_root)
	var right := VBoxContainer.new()
	right.custom_minimum_size.x = 280
	body.add_child(right)
	inspector = VBoxContainer.new()
	right.add_child(inspector)
	var asset_heading := Label.new()
	asset_heading.text = "Asset Browser"
	right.add_child(asset_heading)
	asset_list = ItemList.new()
	asset_list.custom_minimum_size.y = 170
	right.add_child(asset_list)
	var script_heading := Label.new()
	script_heading.text = "Luau Script Editor"
	center.add_child(script_heading)
	script_editor = TextEdit.new()
	script_editor.custom_minimum_size.y = 160
	script_editor.placeholder_text = "-- Write Luau code. Execution requires the Luau GDExtension build."
	center.add_child(script_editor)
	var script_actions := HBoxContainer.new()
	center.add_child(script_actions)
	_add_button(script_actions, "Save Script", _save_script)
	_add_button(script_actions, "Run Luau", _run_luau_script)

func _set_status(message: String) -> void:
	if is_instance_valid(status_label):
		status_label.text = message

func _new_project() -> void:
	project = {"name": "Untitled Place", "description": "", "engine_version": "Godot 4.8 / AltoriaPlay", "platform_game_id": game_id, "world": {}, "instances": [], "assets": [], "scripts": []}
	_add_instance("Workspace", "Folder", Transform3D.IDENTITY, "")
	_add_instance("SpawnLocation", "SpawnLocation", Transform3D(Basis.IDENTITY, Vector3(0, 0.5, 0)), "workspace")
	_add_instance("Part", "Part", Transform3D(Basis.IDENTITY, Vector3(0, 2, 0)), "workspace")
	_refresh_tree()
	_rebuild_world()

func _add_instance(instance_name: String, class_type: String, transform: Transform3D, parent_id: String) -> String:
	var id := "workspace" if instance_name == "Workspace" else "inst_%d_%d" % [Time.get_ticks_msec(), project.get("instances", []).size()]
	var values: Array[float] = []
	# Column-major 4x4 transform: 3 basis columns, then translation column.
	for column in 3:
		for row in 3:
			values.append(transform.basis[row][column])
		values.append(0.0)
	values.append(transform.origin.x)
	values.append(transform.origin.y)
	values.append(transform.origin.z)
	values.append(1.0)
	project.instances.append({"id": id, "parent_id": parent_id, "class": class_type, "name": instance_name, "transform": values, "properties": {}})
	return id

func _refresh_tree() -> void:
	tree.clear()
	var root_item := tree.create_item()
	root_item.set_text(0, str(project.get("name", "game")))
	root_item.set_metadata(0, "")
	_add_tree_children(root_item, "")
	root_item.collapsed = false

func _add_tree_children(parent_item: TreeItem, parent_id: String) -> void:
	for instance in project.get("instances", []):
		if str(instance.get("parent_id", "")) == parent_id:
			var item := tree.create_item(parent_item)
			item.set_text(0, str(instance.get("name", "Instance")))
			item.set_metadata(0, str(instance.get("id", "")))
			_add_tree_children(item, str(instance.get("id", "")))

func _on_tree_selected() -> void:
	var item := tree.get_selected()
	if item == null:
		return
	selected_id = str(item.get_metadata(0))
	_show_inspector()
	_select_runtime_node()
	_refresh_gizmo()

func _find_instance(instance_id: String) -> Dictionary:
	for instance in project.get("instances", []):
		if str(instance.get("id", "")) == instance_id:
			return instance
	return {}

func _show_inspector() -> void:
	for child in inspector.get_children():
		child.queue_free()
	var instance := _find_instance(selected_id)
	if instance.is_empty():
		return
	var heading := Label.new()
	heading.text = "%s (%s)" % [instance.get("name", "Instance"), instance.get("class", "Instance")]
	inspector.add_child(heading)
	var name_edit := LineEdit.new()
	name_edit.text = str(instance.get("name", ""))
	inspector.add_child(name_edit)
	name_edit.text_submitted.connect(func(value: String): _set_instance_name(selected_id, value))
	var position := _instance_position(instance)
	for axis in ["X", "Y", "Z"]:
		var edit := SpinBox.new()
		edit.min_value = -100000.0
		edit.max_value = 100000.0
		edit.step = 0.1
		edit.value = position[axis.to_lower()]
		inspector.add_child(Label.new())
		inspector.get_child(inspector.get_child_count() - 1).text = "Position " + axis
		inspector.add_child(edit)
		edit.value_changed.connect(func(value: float): _set_instance_axis(selected_id, axis.to_lower(), value))
	var delete_button := Button.new()
	delete_button.text = "Delete Instance"
	delete_button.pressed.connect(func(): _delete_instance(selected_id))
	inspector.add_child(delete_button)

func _instance_position(instance: Dictionary) -> Dictionary:
	var t: Array = instance.get("transform", [])
	if t.size() == 16:
		return {"x": float(t[12]), "y": float(t[13]), "z": float(t[14])}
	return {"x": 0.0, "y": 0.0, "z": 0.0}

func _set_instance_name(instance_id: String, value: String) -> void:
	var instance := _find_instance(instance_id)
	if instance.is_empty(): return
	var old := str(instance.name)
	undo_redo.create_action("Rename instance")
	undo_redo.add_do_method(self, "_apply_instance_name", instance_id, value)
	undo_redo.add_undo_method(self, "_apply_instance_name", instance_id, old)
	undo_redo.commit_action()
	_refresh_tree()

func _apply_instance_name(instance_id: String, value: String) -> void:
	var instance := _find_instance(instance_id)
	if not instance.is_empty():
		instance.name = value
		_refresh_tree()

func _transform_axis_index(axis: String) -> int:
	match axis:
		"x":
			return 12
		"y":
			return 13
		"z":
			return 14
		_:
			return -1

func _set_instance_axis(instance_id: String, axis: String, value: float) -> void:
	var instance := _find_instance(instance_id)
	if instance.is_empty(): return
	var index: int = _transform_axis_index(axis)
	if index < 0:
		return
	var transform: Array = instance.get("transform", []).duplicate()
	if transform.size() != 16: return
	var old_value := float(transform[index])
	if is_equal_approx(old_value, value): return
	undo_redo.create_action("Move instance")
	undo_redo.add_do_method(self, "_apply_instance_axis", instance_id, axis, value)
	undo_redo.add_undo_method(self, "_apply_instance_axis", instance_id, axis, old_value)
	undo_redo.commit_action()

func _apply_instance_axis(instance_id: String, axis: String, value: float) -> void:
	var instance := _find_instance(instance_id)
	if instance.is_empty(): return
	var transform: Array = instance.get("transform", []).duplicate()
	if transform.size() != 16: return
	var index: int = _transform_axis_index(axis)
	if index < 0:
		return
	transform[index] = value
	instance.transform = transform
	_rebuild_world()

func _delete_instance(instance_id: String) -> void:
	var instance := _find_instance(instance_id)
	if instance.is_empty(): return
	var copy: Dictionary = instance.duplicate(true)
	undo_redo.create_action("Delete instance")
	undo_redo.add_do_method(self, "_erase_instance_and_refresh", instance_id)
	undo_redo.add_undo_method(self, "_restore_instance_and_refresh", copy)
	undo_redo.commit_action()
	selected_id = ""
	_refresh_tree()
	_rebuild_world()

func _erase_instance(instance_id: String) -> void:
	var list: Array = project.instances
	for i in range(list.size() - 1, -1, -1):
		if str(list[i].get("id", "")) == instance_id or str(list[i].get("parent_id", "")) == instance_id:
			list.remove_at(i)

func _restore_instance(instance: Dictionary) -> void:
	project.instances.append(instance.duplicate(true))

func _erase_instance_and_refresh(instance_id: String) -> void:
	_erase_instance(instance_id)
	_refresh_tree()
	_rebuild_world()

func _restore_instance_and_refresh(instance: Dictionary) -> void:
	_restore_instance(instance)
	_refresh_tree()
	_rebuild_world()

func _add_part() -> void:
	var id := _add_instance("Part", "Part", Transform3D(Basis.IDENTITY, Vector3(0, 3, 0)), "workspace")
	var created := _find_instance(id).duplicate(true)
	_erase_instance(id)
	undo_redo.create_action("Add Part")
	undo_redo.add_do_method(self, "_restore_instance_and_refresh", created)
	undo_redo.add_undo_method(self, "_erase_instance_and_refresh", id)
	undo_redo.commit_action()
	selected_id = id
	_refresh_tree()
	_rebuild_world()

func _rebuild_world() -> void:
	for child in world_root.get_children():
		if child is MeshInstance3D and child.name != "Floor": child.queue_free()
	runtime_nodes.clear()
	for instance in project.get("instances", []):
		if str(instance.get("class", "")) not in ["Part", "SpawnLocation", "MeshPart"]: continue
		var mesh_node := MeshInstance3D.new()
		mesh_node.name = str(instance.get("name", "Part"))
		var box := BoxMesh.new()
		box.size = Vector3.ONE * 2.0
		mesh_node.mesh = box
		var pos := _instance_position(instance)
		mesh_node.position = Vector3(pos.x, pos.y, pos.z)
		mesh_node.set_meta("altoria_instance_id", str(instance.get("id", "")))
		world_root.add_child(mesh_node)
		runtime_nodes[str(instance.get("id", ""))] = mesh_node
	_refresh_gizmo()

func _select_runtime_node() -> void:
	for id in runtime_nodes:
		var node: MeshInstance3D = runtime_nodes[id]
		if id == selected_id:
			node.material_override = _selection_material()
		else:
			node.material_override = null

func _selection_material() -> StandardMaterial3D:
	var material := StandardMaterial3D.new()
	material.albedo_color = Color(0.25, 0.65, 1.0)
	material.emission_enabled = true
	material.emission = Color(0.05, 0.2, 0.5)
	return material

func _refresh_gizmo() -> void:
	if not is_instance_valid(gizmo_root):
		return
	for child in gizmo_root.get_children():
		child.queue_free()
	var selected: Node3D = runtime_nodes.get(selected_id)
	if not is_instance_valid(selected):
		return
	gizmo_root.position = selected.position
	_add_gizmo_axis("x", Vector3.RIGHT, Color(1.0, 0.2, 0.2), Vector3(0, 0, -PI / 2))
	_add_gizmo_axis("y", Vector3.UP, Color(0.2, 1.0, 0.25), Vector3.ZERO)
	_add_gizmo_axis("z", Vector3.BACK, Color(0.2, 0.45, 1.0), Vector3(PI / 2, 0, 0))

func _add_gizmo_axis(axis_name: String, axis: Vector3, color: Color, rotation: Vector3) -> void:
	var area := Area3D.new()
	area.position = axis * 0.9
	area.rotation = rotation
	area.input_ray_pickable = true
	area.collision_layer = 1
	area.collision_mask = 0
	var shape_node := CollisionShape3D.new()
	var sphere := SphereShape3D.new()
	sphere.radius = 0.18
	shape_node.shape = sphere
	area.add_child(shape_node)
	var shaft := MeshInstance3D.new()
	var cylinder := CylinderMesh.new()
	cylinder.top_radius = 0.045
	cylinder.bottom_radius = 0.045
	cylinder.height = 1.0
	shaft.mesh = cylinder
	shaft.position.y = -0.5
	var material := StandardMaterial3D.new()
	material.albedo_color = color
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	shaft.material_override = material
	area.add_child(shaft)
	gizmo_root.add_child(area)
	area.input_event.connect(_on_gizmo_input.bind(axis_name))

func _on_gizmo_input(_camera: Camera3D, event: InputEvent, _position: Vector3, _normal: Vector3, _shape_index: int, axis_name: String) -> void:
	if event is InputEventMouseButton and event.button_index == MOUSE_BUTTON_LEFT and event.pressed:
		var instance := _find_instance(selected_id)
		if instance.is_empty():
			return
		_dragging_gizmo = true
		_drag_axis = axis_name
		_drag_start_value = float(_instance_position(instance)[axis_name])
		_drag_current_value = _drag_start_value
		Input.mouse_mode = Input.MOUSE_MODE_CAPTURED

func _input(event: InputEvent) -> void:
	if not _dragging_gizmo:
		return
	if event is InputEventMouseMotion:
		var delta_value := event.relative.x * 0.01 if _drag_axis != "y" else -event.relative.y * 0.01
		_drag_current_value += delta_value
		_set_axis_live(selected_id, _drag_axis, _drag_current_value)
	elif event is InputEventMouseButton and event.button_index == MOUSE_BUTTON_LEFT and not event.pressed:
		_dragging_gizmo = false
		Input.mouse_mode = Input.MOUSE_MODE_VISIBLE
		if not is_equal_approx(_drag_start_value, _drag_current_value):
			undo_redo.create_action("Move instance with gizmo")
			undo_redo.add_do_method(self, "_apply_instance_axis", selected_id, _drag_axis, _drag_current_value)
			undo_redo.add_undo_method(self, "_apply_instance_axis", selected_id, _drag_axis, _drag_start_value)
			undo_redo.commit_action()

func _set_axis_live(instance_id: String, axis: String, value: float) -> void:
	var instance := _find_instance(instance_id)
	if instance.is_empty():
		return
	var transform: Array = instance.get("transform", []).duplicate()
	if transform.size() != 16:
		return
	var index: int = _transform_axis_index(axis)
	if index < 0:
		return
	transform[index] = value
	instance.transform = transform
	var node: Node3D = runtime_nodes.get(instance_id)
	if is_instance_valid(node):
		var node_position := node.position
		if axis == "x":
			node_position.x = value
		elif axis == "y":
			node_position.y = value
		else:
			node_position.z = value
		node.position = node_position
		gizmo_root.position = node.position

func _save_script() -> void:
	if script_editor.text.strip_edges().is_empty():
		_set_status("Script is empty")
		return
	var script_record := {"name": "Script_%d" % project.get("scripts", []).size(), "source": script_editor.text, "language": "Luau"}
	var bytecode := AltoriaLuau.compile(script_editor.text)
	if not bytecode.is_empty():
		script_record["bytecode_b64"] = Marshalls.raw_to_base64(bytecode)
	project.scripts.append(script_record)
	_set_status("Saved Luau script in project")

func _run_luau_script() -> void:
	var result: Dictionary = await AltoriaLuau.execute(script_editor.text)
	_set_status("Luau script executed" if result.get("ok", false) else "Luau execution unavailable/failed: " + str(result.get("error", "unknown error")))

func _save_project() -> void:
	var bytes := Codec.encode_atpf(project)
	if bytes.is_empty():
		_set_status("Could not encode ATPF document")
		return
	var file := FileAccess.open(save_path, FileAccess.WRITE)
	if file == null:
		_set_status("Could not write %s" % save_path)
		return
	file.store_buffer(bytes)
	file.close()
	_set_status("Saved %s (%d bytes)" % [save_path, bytes.size()])

func _open_project() -> void:
	var dialog := FileDialog.new()
	dialog.file_mode = FileDialog.FILE_MODE_OPEN_FILE
	dialog.access = FileDialog.ACCESS_FILESYSTEM
	dialog.filters = PackedStringArray(["*.atpf ; Altoria Place", "*.atpm ; Altoria Model", "*.atml ; Altoria Model Legacy", "*.atxm ; Altoria XML Model"])
	add_child(dialog)
	dialog.file_selected.connect(func(path: String):
		var file := FileAccess.open(path, FileAccess.READ)
		if file == null:
			_set_status("Cannot open file")
			return
		var decoded := Codec.detect_and_decode(file.get_buffer(file.get_length()))
		file.close()
		if not decoded.ok:
			_set_status(decoded.error)
			return
		project = decoded.document
		game_id = int(project.get("platform_game_id", 0))
		save_path = path
		_refresh_tree()
		_rebuild_world()
		_set_status("Opened %s" % path)
	)
	dialog.popup_centered_ratio(0.75)

func _import_asset() -> void:
	var dialog := FileDialog.new()
	dialog.file_mode = FileDialog.FILE_MODE_OPEN_FILE
	dialog.access = FileDialog.ACCESS_FILESYSTEM
	dialog.filters = PackedStringArray(["*.glb, *.gltf ; 3D assets", "*.png, *.jpg, *.jpeg, *.webp ; Textures", "*.wav, *.ogg, *.mp3 ; Audio", "*.atpm, *.atml, *.atxm ; Altoria models", "* ; All files"])
	add_child(dialog)
	dialog.file_selected.connect(func(path: String):
		var file := FileAccess.open(path, FileAccess.READ)
		if file == null:
			_set_status("Could not read asset")
			return
		var bytes := file.get_buffer(file.get_length())
		file.close()
		var asset := {"id": "local_%d" % Time.get_ticks_msec(), "kind": path.get_extension().to_lower(), "name": path.get_file(), "data_b64": Marshalls.raw_to_base64(bytes)}
		project.assets.append(asset)
		var local_asset_index := assets.size()
		assets.append({"name": asset.name, "path": path, "bytes": bytes})
		var item_index := asset_list.item_count
		asset_list.add_item("%s (%d bytes)" % [asset.name, bytes.size()])
		asset_list.set_item_metadata(item_index, {"kind": "local", "asset_index": local_asset_index})
		_set_status("Imported binary asset: %s" % path.get_file())
	)
	dialog.popup_centered_ratio(0.75)

func _upload_selected_asset() -> void:
	var selected := asset_list.get_selected_items()
	if selected.is_empty():
		_set_status("Select an imported local asset first")
		return
	var metadata: Variant = asset_list.get_item_metadata(selected[0])
	if not (metadata is Dictionary) or str(metadata.get("kind", "")) != "local":
		_set_status("Select a locally imported asset; remote entries are already stored on the backend")
		return
	var local_index := int(metadata.get("asset_index", -1))
	if local_index < 0 or local_index >= assets.size():
		_set_status("Local asset selection is no longer valid")
		return
	var asset: Dictionary = assets[local_index]
	var ext := str(asset.get("path", "")).get_extension().to_lower()
	var type_map := {"glb": "meshpart", "gltf": "meshpart", "png": "decal", "jpg": "decal", "jpeg": "decal", "webp": "decal", "wav": "audio", "ogg": "audio", "mp3": "audio", "atpm": "model", "atml": "atml", "atxm": "atxm"}
	var asset_type := str(type_map.get(ext, ext))
	var result: Dictionary = await AltoriaPlatform.upload_asset_bytes(str(asset.get("name", "Asset")), "Uploaded from AltoriaPlay Godot Studio", asset_type, asset.get("bytes", PackedByteArray()), ext, "private")
	_set_status("Asset uploaded successfully" if result.ok else "Asset upload failed: " + str(result.get("error", "unknown error")))

func _refresh_assets() -> void:
	asset_list.clear()
	assets.clear()
	var result: Dictionary = await AltoriaPlatform.get_development_assets()
	if not result.ok:
		_set_status("Asset browser: " + str(result.error))
		return
	var data: Variant = result.data.get("data", result.data)
	var rows: Array = data if data is Array else data.get("assets", []) if data is Dictionary else []
	for asset in rows:
		var item_index := asset_list.item_count
		asset_list.add_item("#%s  %s" % [asset.get("id", "?"), asset.get("name", "Asset")])
		asset_list.set_item_metadata(item_index, {"kind": "remote", "asset_id": int(asset.get("id", 0))})
	_set_status("Loaded %d development assets" % rows.size())

func _ensure_platform_game() -> bool:
	if game_id > 0:
		return true
	var created: Dictionary = await AltoriaPlatform.create_game(str(project.get("name", "Untitled Place")), str(project.get("description", "")))
	if not created.ok:
		_set_status("Could not create game: " + str(created.get("error", "unknown error")))
		return false
	var payload: Variant = created.get("data", {})
	var data: Dictionary = payload.get("data", payload) if payload is Dictionary else {}
	game_id = int(data.get("id", data.get("game_id", 0)))
	project.platform_game_id = game_id
	return game_id > 0

func _save_draft() -> void:
	if not AltoriaPlatform.is_authenticated():
		_set_status("Sign in before saving a cloud draft")
		return
	var ensured: bool = await _ensure_platform_game()
	if not ensured:
		return
	var bytes := Codec.encode_atpf(project)
	if bytes.is_empty():
		_set_status("ATPF export failed")
		return
	var result: Dictionary = await AltoriaPlatform.save_game_draft(game_id, bytes)
	_set_status("Cloud draft saved" if result.ok else "Draft save failed: " + str(result.get("error", "unknown error")))

func _show_versions() -> void:
	if game_id <= 0:
		_set_status("Publish or save a cloud draft first to create a game version")
		return
	var result: Dictionary = await AltoriaPlatform.get_game_versions(game_id)
	if not result.ok:
		_set_status("Version history failed: " + str(result.get("error", "unknown error")))
		return
	var payload: Variant = result.get("data", {})
	var data: Variant = payload.get("data", payload) if payload is Dictionary else payload
	_set_status("Game #%d versions: %s" % [game_id, JSON.stringify(data)])

func _publish_project() -> void:
	if not AltoriaPlatform.is_authenticated():
		_set_status("Sign in before publishing")
		return
	var ensured: bool = await _ensure_platform_game()
	if not ensured:
		return
	var bytes := Codec.encode_atpf(project)
	if bytes.is_empty():
		_set_status("ATPF export failed")
		return
	var result: Dictionary = await AltoriaPlatform.publish_game(game_id, bytes)
	_set_status("Published game #%d" % game_id if result.ok else "Publish failed: " + str(result.error))

func _play_test() -> void:
	_set_status("Play-test preview is local. Multiplayer authority is provided by the dedicated server runtime.")

func _back_to_launcher() -> void:
	_closing = true
	await AltoriaPlatform.end_presence("studio")
	var launcher := get_tree().root.get_node_or_null("AltoriaPlay")
	queue_free()
	if launcher:
		launcher.show()

func _add_button(parent: Node, caption: String, callback: Callable) -> void:
	var button := Button.new()
	button.text = caption
	button.pressed.connect(callback)
	parent.add_child(button)

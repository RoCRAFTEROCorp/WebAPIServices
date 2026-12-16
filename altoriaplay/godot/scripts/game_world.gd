extends Node3D

@export var player_scene: PackedScene = preload("res://scenes/player_character.tscn")
var spawn_points: Array[Vector3] = [Vector3(0, 2, 0), Vector3(4, 2, 0), Vector3(-4, 2, 0)]
var remote_players: Dictionary = {}
var local_player: CharacterBody3D
var _snapshot_clock := 0.0

func _ready() -> void:
	_build_environment()
	local_player = player_scene.instantiate() as CharacterBody3D
	local_player.name = "LocalPlayer"
	local_player.position = spawn_points[0]
	add_child(local_player)
	if not AltoriaGameNet.snapshot_received.is_connected(_on_snapshot):
		AltoriaGameNet.snapshot_received.connect(_on_snapshot)
	if not AltoriaGameNet.player_joined.is_connected(_on_peer_joined):
		AltoriaGameNet.player_joined.connect(_on_peer_joined)
	if not AltoriaGameNet.player_left.is_connected(_on_peer_left):
		AltoriaGameNet.player_left.connect(_on_peer_left)
	var hud := CanvasLayer.new()
	add_child(hud)
	var panel := PanelContainer.new()
	panel.anchor_left = 1.0
	panel.anchor_right = 1.0
	panel.offset_left = -210
	panel.offset_top = 18
	panel.offset_right = -18
	panel.offset_bottom = 62
	hud.add_child(panel)
	var leave_button := Button.new()
	leave_button.text = "Leave experience"
	leave_button.pressed.connect(_leave_experience)
	panel.add_child(leave_button)

func _build_environment() -> void:
	var environment := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_SKY
	env.sky = Sky.new()
	env.sky.sky_material = ProceduralSkyMaterial.new()
	env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	env.ambient_light_color = Color(0.55, 0.62, 0.72)
	environment.environment = env
	add_child(environment)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-48, -30, 0)
	add_child(sun)
	var floor := StaticBody3D.new()
	var floor_mesh := MeshInstance3D.new()
	floor_mesh.name = "Floor"
	var box := BoxMesh.new()
	box.size = Vector3(100, 1, 100)
	floor_mesh.mesh = box
	floor.add_child(floor_mesh)
	var collision := CollisionShape3D.new()
	var shape := BoxShape3D.new()
	shape.size = box.size
	collision.shape = shape
	floor.add_child(collision)
	floor.position.y = -0.5
	add_child(floor)

func _physics_process(delta: float) -> void:
	if multiplayer.multiplayer_peer == null or multiplayer.is_server() or local_player == null:
		return
	_snapshot_clock += delta
	if _snapshot_clock >= 0.05:
		_snapshot_clock = 0.0
		var input := Input.get_vector("move_left", "move_right", "move_forward", "move_back")
		AltoriaGameNet.submit_player_input.rpc_id(1, {"x": input.x, "y": input.y, "jump": Input.is_action_just_pressed("jump"), "yaw": local_player.rotation.y})

func _on_snapshot(snapshot: Dictionary) -> void:
	var players: Dictionary = snapshot.get("players", {})
	var local_key := str(multiplayer.get_unique_id())
	if players.has(local_key) and is_instance_valid(local_player):
		var own_state: Dictionary = players[local_key]
		var authoritative_position := Vector3(float(own_state.get("x", 0)), float(own_state.get("y", 2)), float(own_state.get("z", 0)))
		local_player.global_position = local_player.global_position.lerp(authoritative_position, 0.25)
	for peer_key in players:
		var peer_id := int(peer_key)
		if peer_id == multiplayer.get_unique_id():
			continue
		var state: Dictionary = players[peer_key]
		var actor: Node3D = remote_players.get(peer_id)
		if not is_instance_valid(actor):
			actor = Node3D.new()
			actor.name = "Remote_%d" % peer_id
			var visual := MeshInstance3D.new()
			var capsule := CapsuleMesh.new()
			capsule.radius = 0.45
			capsule.height = 1.8
			visual.mesh = capsule
			visual.position.y = 0.9
			actor.add_child(visual)
			add_child(actor)
			remote_players[peer_id] = actor
		actor.position = Vector3(float(state.get("x", 0)), float(state.get("y", 2)), float(state.get("z", 0)))
		actor.rotation.y = float(state.get("yaw", 0))

func _on_peer_joined(peer_id: int) -> void:
	print("Peer connected: ", peer_id)

func _on_peer_left(peer_id: int) -> void:
	if remote_players.has(peer_id):
		remote_players[peer_id].queue_free()
		remote_players.erase(peer_id)

func _leave_experience() -> void:
	AltoriaGameNet.disconnect_game()
	await AltoriaPlatform.leave_game()
	queue_free()
	var launcher := get_tree().root.get_node_or_null("AltoriaPlay")
	if launcher:
		launcher.show()
		launcher._show_player()

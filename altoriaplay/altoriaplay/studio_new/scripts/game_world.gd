extends Node3D

@export var player_scene: PackedScene = preload("res://scenes/player_character.tscn")
var spawn_points: Array[Vector3] = [Vector3(0, 2, 0), Vector3(4, 2, 0), Vector3(-4, 2, 0)]

func _ready() -> void:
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
    var hud := CanvasLayer.new()
    add_child(hud)
    var panel := PanelContainer.new()
    panel.anchor_left = 1.0
    panel.anchor_right = 1.0
    panel.offset_left = -190
    panel.offset_top = 18
    panel.offset_right = -18
    panel.offset_bottom = 62
    hud.add_child(panel)
    var leave_button := Button.new()
    leave_button.text = "Leave experience"
    leave_button.pressed.connect(_leave_experience)
    panel.add_child(leave_button)
    spawn_local_player()

func _leave_experience() -> void:
    AltoriaGameNet.disconnect_game()
    await AltoriaPlatform.leave_game()
    queue_free()
    var launcher := get_tree().root.get_node_or_null("AltoriaPlay")
    if launcher:
        launcher.show()
        launcher._show_player()

func spawn_local_player() -> Node3D:
    var actor := player_scene.instantiate()
    actor.position = spawn_points[0]
    add_child(actor)
    return actor

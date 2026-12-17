extends Node

# Server-authoritative ENet game process. Clients submit input only; positions
# are simulated here and replicated as snapshots at 20 Hz.
const SERVER_KEY_ENV := "ALTORIAPLAY_GAME_SERVER_KEY"
const API_ROOT := "/altoriaplay-service"
var api_base := "http://127.0.0.1:8080"
var server_key := ""
var game_id := 0
var game_version := 0
var port := 7777
var max_players := 32
var advertise_host := "127.0.0.1"
var server_id := ""
var heartbeat: Timer
var simulation_timer: Timer
var active_tickets: Dictionary = {}
var authenticated_users: Dictionary = {}
var player_states: Dictionary = {}
var pending_inputs: Dictionary = {}

func _ready() -> void:
	_parse_args()
	server_key = OS.get_environment(SERVER_KEY_ENV)
	if server_key.length() < 32 or game_id <= 0:
		push_error("Set ALTORIAPLAY_GAME_SERVER_KEY (32+ chars) and --game-id")
		get_tree().quit(2)
		return
	var err := AltoriaGameNet.host_server(port, max_players)
	if err != OK:
		push_error("ENet server could not start: %s" % err)
		get_tree().quit(3)
		return
	AltoriaGameNet.player_joined.connect(_on_peer_connected)
	AltoriaGameNet.player_left.connect(_on_peer_disconnected)
	AltoriaGameNet.game_message.connect(_on_game_message)
	_register_server()

func _parse_args() -> void:
	for arg in OS.get_cmdline_user_args():
		if arg.begins_with("--game-id="): game_id = int(arg.trim_prefix("--game-id="))
		elif arg.begins_with("--game-version="): game_version = int(arg.trim_prefix("--game-version="))
		elif arg.begins_with("--port="): port = int(arg.trim_prefix("--port="))
		elif arg.begins_with("--max-players="): max_players = int(arg.trim_prefix("--max-players="))
		elif arg.begins_with("--host="): advertise_host = arg.trim_prefix("--host=")
		elif arg.begins_with("--api="): api_base = arg.trim_prefix("--api=").trim_suffix("/")

func _request(method: int, path: String, body: Dictionary) -> Dictionary:
	var request_node := HTTPRequest.new()
	request_node.timeout = 20.0
	add_child(request_node)
	var headers := PackedStringArray(["Content-Type: application/json", "Accept: application/json", "X-AltoriaPlay-Server-Key: " + server_key])
	var err := request_node.request(api_base + path, headers, method, JSON.stringify(body))
	if err != OK:
		request_node.queue_free()
		return {"ok": false, "error": str(err)}
	var response: Array = await request_node.request_completed
	request_node.queue_free()
	var code := int(response[1])
	var parsed: Variant = JSON.parse_string(response[3].get_string_from_utf8()) if response[3].size() > 0 else {}
	return {"ok": code >= 200 and code < 300, "data": parsed, "code": code}

func _register_server() -> void:
	var result: Dictionary = await _request(HTTPClient.METHOD_POST, API_ROOT + "/internal/game-servers/register", {
		"game_id": game_id, "game_version": game_version, "host": advertise_host,
		"port": port, "transport": "enet", "max_players": max_players, "build_version": "godot-4.8"
	})
	if not result.ok:
		push_error("Game server registration failed: %s" % result)
		get_tree().quit(4)
		return
	var data: Dictionary = result.data.get("data", result.data)
	server_id = str(data.get("server_id", ""))
	heartbeat = Timer.new()
	heartbeat.wait_time = 10.0
	heartbeat.timeout.connect(_send_heartbeat)
	add_child(heartbeat)
	heartbeat.start()
	simulation_timer = Timer.new()
	simulation_timer.wait_time = 0.05
	simulation_timer.timeout.connect(_simulate_tick)
	add_child(simulation_timer)
	simulation_timer.start()

func _send_heartbeat() -> void:
	await _request(HTTPClient.METHOD_PUT, API_ROOT + "/internal/game-servers/%s/heartbeat" % server_id, {"player_count": authenticated_users.size()})

func _on_peer_connected(id: int) -> void:
	active_tickets[id] = false
	get_tree().create_timer(8.0).timeout.connect(func():
		if active_tickets.has(id) and not active_tickets[id]:
			AltoriaGameNet.peer.disconnect_peer(id)
	)

func _on_peer_disconnected(id: int) -> void:
	active_tickets.erase(id)
	authenticated_users.erase(id)
	player_states.erase(id)
	pending_inputs.erase(id)
	_broadcast_snapshot()

func _on_game_message(message: Dictionary) -> void:
	var kind := str(message.get("type", ""))
	if kind == "player_input":
		var sender := int(message.get("peer_id", 0))
		if authenticated_users.has(sender):
			var input_state: Variant = message.get("input", {})
			if input_state is Dictionary:
				pending_inputs[sender] = input_state
		return
	if kind != "ticket_received":
		return
	var sender := int(message.get("peer_id", 0))
	var ticket := str(message.get("ticket", ""))
	if ticket.length() != 64 or not active_tickets.has(sender):
		AltoriaGameNet.peer.disconnect_peer(sender)
		return
	var result: Dictionary = await _request(HTTPClient.METHOD_POST, API_ROOT + "/internal/game-servers/%s/tickets/redeem" % server_id, {"ticket": ticket})
	var data: Dictionary = result.data.get("data", {}) if result.data is Dictionary else {}
	var user_id := int(data.get("user_id", 0))
	var accepted := result.ok and user_id > 0
	active_tickets[sender] = accepted
	if accepted:
		authenticated_users[sender] = user_id
		player_states[sender] = {"x": float((sender % 5) * 2), "y": 2.0, "z": 0.0, "vx": 0.0, "vy": 0.0, "vz": 0.0, "yaw": 0.0}
	AltoriaGameNet.accept_peer(sender, accepted, "Ticket rejected" if not accepted else "Welcome")
	if not accepted:
		AltoriaGameNet.peer.disconnect_peer(sender)
	else:
		_broadcast_snapshot()

func _simulate_tick() -> void:
	const SPEED := 7.0
	const GRAVITY := 18.0
	for peer_id in player_states.keys():
		var state: Dictionary = player_states[peer_id]
		var input: Dictionary = pending_inputs.get(peer_id, {})
		var x_input := clampf(float(input.get("x", 0)), -1.0, 1.0)
		var y_input := clampf(float(input.get("y", 0)), -1.0, 1.0)
		var yaw := float(input.get("yaw", state.yaw))
		if is_nan(yaw) or is_inf(yaw):
			yaw = float(state.yaw)
		state.yaw = yaw
		var forward := Vector3(-sin(yaw), 0, -cos(yaw))
		var right := Vector3(cos(yaw), 0, -sin(yaw))
		var direction := (right * x_input + forward * -y_input).normalized()
		state.vx = direction.x * SPEED
		state.vz = direction.z * SPEED
		state.vy = maxf(-30.0, float(state.vy) - GRAVITY * 0.05)
		if bool(input.get("jump", false)) and float(state.y) <= 2.01:
			state.vy = 7.0
		state.x = float(state.x) + float(state.vx) * 0.05
		state.z = float(state.z) + float(state.vz) * 0.05
		state.y = maxf(1.0, float(state.y) + float(state.vy) * 0.05)
		if float(state.y) <= 1.0: state.vy = 0.0
		player_states[peer_id] = state
	_broadcast_snapshot()

func _broadcast_snapshot() -> void:
	var players := {}
	for peer_id in player_states:
		var state: Dictionary = player_states[peer_id]
		players[str(peer_id)] = {"x": state.x, "y": state.y, "z": state.z, "yaw": state.yaw}
	AltoriaGameNet.broadcast_snapshot({"players": players, "server_time_ms": Time.get_ticks_msec()})

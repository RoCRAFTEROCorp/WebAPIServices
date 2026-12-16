extends Node

const SERVER_KEY_ENV := "ALTORIAPLAY_GAME_SERVER_KEY"
const API_ROOT := "/altoriaplay-service"
const MOVE_SPEED := 7.0
const GRAVITY := 18.0
const MAX_INPUT := 1.0

var api_base := "http://127.0.0.1:8080"
var server_key := ""
var game_id := 0
var game_version := 1
var port := 7777
var max_players := 32
var advertise_host := "127.0.0.1"
var server_id := ""
var heartbeat_timer: Timer
var snapshot_timer: Timer
var players: Dictionary = {}
var pending_tickets: Dictionary = {}

func _ready() -> void:
	_read_args(OS.get_cmdline_user_args())
	server_key = OS.get_environment(SERVER_KEY_ENV)
	if server_key.length() < 32 or game_id <= 0:
		push_error("Set ALTORIAPLAY_GAME_SERVER_KEY (32+ chars) and --game-id")
		get_tree().quit(2)
		return
	var error: Error = AltoriaGameNet.host_server(port, max_players)
	if error != OK:
		push_error("Could not bind ENet port: %d" % error)
		get_tree().quit(3)
		return
	AltoriaGameNet.message_received.connect(_on_network_message)
	AltoriaGameNet.peer_left.connect(_on_peer_left)
	await _register_server()

func _read_args(arguments: PackedStringArray) -> void:
	for argument in arguments:
		if argument.begins_with("--game-id="):
			game_id = int(argument.trim_prefix("--game-id="))
		elif argument.begins_with("--game-version="):
			game_version = int(argument.trim_prefix("--game-version="))
		elif argument.begins_with("--port="):
			port = int(argument.trim_prefix("--port="))
		elif argument.begins_with("--max-players="):
			max_players = int(argument.trim_prefix("--max-players="))
		elif argument.begins_with("--host="):
			advertise_host = argument.trim_prefix("--host=")
		elif argument.begins_with("--api="):
			api_base = argument.trim_prefix("--api=").trim_suffix("/")

func _http(method: int, path: String, payload: Dictionary) -> Dictionary:
	var request_node := HTTPRequest.new()
	request_node.timeout = 15.0
	add_child(request_node)
	var headers := PackedStringArray(["Content-Type: application/json", "Accept: application/json", "X-AltoriaPlay-Server-Key: " + server_key])
	var error: Error = request_node.request(api_base + path, headers, method, JSON.stringify(payload))
	if error != OK:
		request_node.queue_free()
		return {"ok": false, "error": "HTTP start error %d" % error}
	var response: Array = await request_node.request_completed
	request_node.queue_free()
	var code := int(response[1])
	var parsed: Variant = {}
	if not response[3].is_empty():
		var parser := JSON.new()
		if parser.parse(response[3].get_string_from_utf8()) == OK:
			parsed = parser.data
	return {"ok": code >= 200 and code < 300, "code": code, "data": parsed}

func _unwrap(value: Variant) -> Dictionary:
	var result: Variant = value
	for _i in range(2):
		if result is Dictionary and result.has("data"):
			result = result["data"]
		else:
			break
	return result if result is Dictionary else {}

func _register_server() -> void:
	var payload := {"game_id": game_id, "game_version": game_version, "host": advertise_host, "port": port, "transport": "enet", "max_players": max_players, "build_version": "godot-4.8"}
	var result: Dictionary = await _http(HTTPClient.METHOD_POST, API_ROOT + "/internal/game-servers/register", payload)
	if not bool(result.get("ok", false)):
		push_error("Server registration failed: %s" % result)
		get_tree().quit(4)
		return
	server_id = str(_unwrap(result).get("server_id", ""))
	if server_id.is_empty():
		push_error("Registration response did not contain server_id")
		get_tree().quit(5)
		return
	heartbeat_timer = Timer.new()
	heartbeat_timer.wait_time = 10.0
	heartbeat_timer.timeout.connect(_heartbeat)
	add_child(heartbeat_timer)
	heartbeat_timer.start()
	snapshot_timer = Timer.new()
	snapshot_timer.wait_time = 0.05
	snapshot_timer.timeout.connect(_broadcast_snapshot)
	add_child(snapshot_timer)
	snapshot_timer.start()

func _on_network_message(message: Dictionary) -> void:
	var kind := str(message.get("type", ""))
	var peer_id := int(message.get("peer_id", 0))
	if kind == "ticket":
		_redeem_ticket(peer_id, str(message.get("ticket", "")))
	elif kind == "input":
		_apply_input(peer_id, message.get("input", {}))

func _redeem_ticket(peer_id: int, ticket_value: String) -> void:
	if peer_id <= 0 or ticket_value.is_empty() or players.size() >= max_players:
		AltoriaGameNet.ticket_result.rpc_id(peer_id, false, "Invalid ticket or server full")
		return
	if pending_tickets.has(peer_id):
		return
	pending_tickets[peer_id] = true
	var path := API_ROOT + "/internal/game-servers/%s/tickets/redeem" % server_id
	var result: Dictionary = await _http(HTTPClient.METHOD_POST, path, {"ticket": ticket_value})
	pending_tickets.erase(peer_id)
	if not bool(result.get("ok", false)):
		AltoriaGameNet.ticket_result.rpc_id(peer_id, false, "Ticket rejected")
		return
	var data := _unwrap(result)
	var user_value: Variant = data.get("user", {})
	var nested_user: Dictionary = user_value if user_value is Dictionary else {}
	var user_id := str(data.get("user_id", nested_user.get("id", "")))
	if user_id.is_empty():
		AltoriaGameNet.ticket_result.rpc_id(peer_id, false, "Ticket response missing user identity")
		return
	players[peer_id] = {"user_id": user_id, "position": Vector3(0, 2, 0), "velocity": Vector3.ZERO, "yaw": 0.0, "input": Vector2.ZERO, "jump": false}
	AltoriaGameNet.ticket_result.rpc_id(peer_id, true, "Accepted")

func _apply_input(peer_id: int, input_value: Variant) -> void:
	if not players.has(peer_id) or not (input_value is Dictionary):
		return
	var input: Dictionary = input_value
	var x := clampf(float(input.get("x", 0.0)), -MAX_INPUT, MAX_INPUT)
	var y := clampf(float(input.get("y", 0.0)), -MAX_INPUT, MAX_INPUT)
	var state: Dictionary = players[peer_id]
	state["input"] = Vector2(x, y)
	state["jump"] = bool(input.get("jump", false))
	state["yaw"] = clampf(float(input.get("yaw", 0.0)), -100000.0, 100000.0)
	players[peer_id] = state

func _physics_process(delta: float) -> void:
	for peer_id in players.keys():
		var state: Dictionary = players[peer_id]
		var position: Vector3 = state["position"]
		var velocity: Vector3 = state["velocity"]
		var input: Vector2 = state["input"]
		var yaw := float(state["yaw"])
		var direction := Vector3(input.x, 0.0, input.y).rotated(Vector3.UP, yaw).normalized()
		velocity.x = direction.x * MOVE_SPEED
		velocity.z = direction.z * MOVE_SPEED
		velocity.y -= GRAVITY * delta
		if bool(state["jump"]) and position.y <= 2.01:
			velocity.y = 5.0
		state["jump"] = false
		position += velocity * delta
		if position.y < 2.0:
			position.y = 2.0
			velocity.y = 0.0
		state["position"] = position
		state["velocity"] = velocity
		players[peer_id] = state

func _broadcast_snapshot() -> void:
	var snapshot := {"players": {}}
	var packed_players: Dictionary = {}
	for peer_id in players.keys():
		var state: Dictionary = players[peer_id]
		var position: Vector3 = state["position"]
		packed_players[str(peer_id)] = {"x": position.x, "y": position.y, "z": position.z, "yaw": state["yaw"]}
	snapshot["players"] = packed_players
	AltoriaGameNet.send_snapshot(snapshot)

func _on_peer_left(peer_id: int) -> void:
	players.erase(peer_id)
	pending_tickets.erase(peer_id)

func _heartbeat() -> void:
	if server_id.is_empty():
		return
	await _http(HTTPClient.METHOD_PUT, API_ROOT + "/internal/game-servers/%s/heartbeat" % server_id, {"player_count": players.size()})

func _exit_tree() -> void:
	if not server_id.is_empty() and not server_key.is_empty():
		_http(HTTPClient.METHOD_DELETE, API_ROOT + "/internal/game-servers/%s" % server_id, {})

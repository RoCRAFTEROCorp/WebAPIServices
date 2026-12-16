extends Node

signal auth_changed(logged_in: bool)
signal presence_changed(status: int)
signal request_finished(path: String, result: Dictionary)

const API_ROOT := "/altoriaplay-service"
const CONFIG_PATH := "user://altoriaplay.cfg"
const HEARTBEAT_SECONDS := 15.0

var api_base: String = "http://127.0.0.1:8080"
var token: String = ""
var user: Dictionary = {}
var presence_status: int = 0
var _sessions: Dictionary = {}
var _heartbeat: Timer
var _heartbeat_busy := false

func _ready() -> void:
	_load_settings()
	_heartbeat = Timer.new()
	_heartbeat.wait_time = HEARTBEAT_SECONDS
	_heartbeat.timeout.connect(_send_heartbeats)
	add_child(_heartbeat)

func _notification(what: int) -> void:
	if what == NOTIFICATION_WM_CLOSE_REQUEST:
		_end_sessions_fire_and_forget()

func _load_settings() -> void:
	var cfg := ConfigFile.new()
	if cfg.load(CONFIG_PATH) == OK:
		api_base = str(cfg.get_value("platform", "api_base", api_base)).trim_suffix("/")
		token = str(cfg.get_value("auth", "token", ""))

func save_settings() -> Error:
	var cfg := ConfigFile.new()
	cfg.set_value("platform", "api_base", api_base)
	cfg.set_value("auth", "token", token)
	return cfg.save(CONFIG_PATH)

func is_authenticated() -> bool:
	return not token.is_empty()

func _headers(authenticated: bool, json_body: bool) -> PackedStringArray:
	var headers := PackedStringArray(["Accept: application/json", "User-Agent: AltoriaPlay-Godot/4.8"])
	if authenticated and not token.is_empty():
		headers.append("Authorization: Bearer " + token)
	if json_body:
		headers.append("Content-Type: application/json")
	return headers

func request(method: int, path: String, body: Variant = null, authenticated: bool = true) -> Dictionary:
	if api_base.is_empty() or not api_base.begins_with("http"):
		return {"ok": false, "error": "Backend URL must start with http:// or https://"}
	var node := HTTPRequest.new()
	node.timeout = 25.0
	add_child(node)
	var payload := "" if body == null else JSON.stringify(body)
	var err := node.request(api_base + path, _headers(authenticated, body != null), method, payload)
	if err != OK:
		node.queue_free()
		return {"ok": false, "error": "HTTP request could not start (%d)" % err}
	var response: Array = await node.request_completed
	node.queue_free()
	var code := int(response[1])
	var raw: PackedByteArray = response[3]
	var parsed: Variant = {}
	if not raw.is_empty():
		var parser := JSON.new()
		if parser.parse(raw.get_string_from_utf8()) == OK:
			parsed = parser.data
	var ok := code >= 200 and code < 300
	var error_text := ""
	if not ok:
		if parsed is Dictionary:
			error_text = str(parsed.get("error", parsed.get("message", "HTTP %d" % code)))
		else:
			error_text = "HTTP %d" % code
	var result := {"ok": ok, "status_code": code, "data": parsed, "error": error_text}
	request_finished.emit(path, result)
	return result

func _unwrap(result: Dictionary) -> Dictionary:
	var value: Variant = result.get("data", {})
	for _i in range(2):
		if value is Dictionary and value.has("data"):
			value = value["data"]
		else:
			break
	return value if value is Dictionary else {}

func login(username: String, password: String) -> Dictionary:
	var result := await request(HTTPClient.METHOD_POST, API_ROOT + "/auth/login", {"username": username, "password": password}, false)
	if bool(result.get("ok", false)):
		var data := _unwrap(result)
		token = str(data.get("token", data.get("access_token", "")))
		var returned_user: Variant = data.get("user", {})
		user = returned_user if returned_user is Dictionary else {}
		if token.is_empty():
			return {"ok": false, "error": "Login response did not contain an access token"}
		presence_status = 1
		save_settings()
		presence_changed.emit(1)
		auth_changed.emit(true)
	return result

func restore_login() -> bool:
	if token.is_empty():
		return false
	var result := await request(HTTPClient.METHOD_GET, API_ROOT + "/auth/me")
	if not bool(result.get("ok", false)):
		token = ""
		user.clear()
		save_settings()
		auth_changed.emit(false)
		return false
	var data := _unwrap(result)
	var returned_user: Variant = data.get("user", data)
	user = returned_user if returned_user is Dictionary else {}
	presence_status = 1
	presence_changed.emit(1)
	auth_changed.emit(true)
	return true

func logout() -> void:
	await end_presence()
	if is_authenticated():
		await request(HTTPClient.METHOD_POST, API_ROOT + "/auth/logout", {})
	token = ""
	user.clear()
	presence_status = 0
	save_settings()
	presence_changed.emit(0)
	auth_changed.emit(false)

func start_presence(kind: String, game_id: int = 0) -> Dictionary:
	if not is_authenticated():
		return {"ok": false, "error": "Not authenticated"}
	var path := API_ROOT + "/presence/sessions/studio/start"
	if kind == "game":
		path = API_ROOT + "/presence/sessions/games/%d/start" % game_id
	var result := await request(HTTPClient.METHOD_POST, path, {})
	if bool(result.get("ok", false)):
		var data := _unwrap(result)
		_sessions[kind] = str(data.get("session_id", ""))
		presence_status = int(data.get("presence", 2 if kind == "studio" else 3))
		if not _heartbeat.is_stopped():
			_heartbeat.stop()
		_heartbeat.start()
		presence_changed.emit(presence_status)
	return result

func end_presence(kind: String = "") -> void:
	var keys: Array = _sessions.keys()
	for key in keys:
		if not kind.is_empty() and str(key) != kind:
			continue
		var session_id := str(_sessions.get(key, ""))
		if not session_id.is_empty() and is_authenticated():
			var result := await request(HTTPClient.METHOD_DELETE, API_ROOT + "/presence/sessions/" + session_id)
			if bool(result.get("ok", false)):
				presence_status = int(_unwrap(result).get("presence", presence_status))
		_sessions.erase(key)
	if _sessions.is_empty():
		_heartbeat.stop()
		if is_authenticated():
			presence_status = 1
	presence_changed.emit(presence_status)

func _send_heartbeats() -> void:
	if _heartbeat_busy or not is_authenticated():
		return
	_heartbeat_busy = true
	for key in _sessions.keys():
		var sid := str(_sessions[key])
		if not sid.is_empty():
			await request(HTTPClient.METHOD_POST, API_ROOT + "/presence/sessions/%s/heartbeat" % sid, {})
	_heartbeat_busy = false

func _end_sessions_fire_and_forget() -> void:
	for key in _sessions.keys():
		var sid := str(_sessions[key])
		if not sid.is_empty() and is_authenticated():
			request(HTTPClient.METHOD_DELETE, API_ROOT + "/presence/sessions/" + sid)

func get_games() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/games")
func list_friends() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/friends")
func get_profile(user_id: String = "") -> Dictionary:
	var suffix := "/me" if user_id.is_empty() else "/" + user_id
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/users" + suffix)
func get_inventory() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/inventory")
func get_catalog(query: String = "") -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/catalog" + ("?q=" + query.uri_encode() if not query.is_empty() else ""))
func fetch_groups() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/groups")
func get_forums() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/forums")
func get_chats() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/chats")
func join_game(game_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/games/%d/join" % game_id, {})
func leave_game() -> Dictionary:
	await end_presence("game")
	return {"ok": true}

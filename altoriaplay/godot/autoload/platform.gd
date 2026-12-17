extends Node

signal auth_changed(logged_in: bool)
signal presence_changed(status: int)
signal notification_received(message: String)

const API_ROOT := "/altoriaplay-service"
const HEARTBEAT_FALLBACK := 15.0
var api_base := "http://127.0.0.1:8080"
var token := ""
var user: Dictionary = {}
var presence_sessions: Dictionary = {}
var presence_status := 0
var heartbeat_interval := HEARTBEAT_FALLBACK
var _heartbeat_timer: Timer
var _http_busy := false

func _ready() -> void:
	_load_settings()
	_heartbeat_timer = Timer.new()
	_heartbeat_timer.wait_time = HEARTBEAT_FALLBACK
	_heartbeat_timer.timeout.connect(_heartbeat_presence)
	add_child(_heartbeat_timer)
	get_tree().auto_accept_quit = false
	get_tree().root.close_requested.connect(_on_close_requested)

func _load_settings() -> void:
	var cfg := ConfigFile.new()
	if cfg.load("user://altoriaplay.cfg") == OK:
		api_base = str(cfg.get_value("platform", "api_base", api_base)).trim_suffix("/")
		token = str(cfg.get_value("auth", "token", ""))

func save_settings() -> void:
	var cfg := ConfigFile.new()
	cfg.set_value("platform", "api_base", api_base)
	cfg.set_value("auth", "token", token)
	cfg.save("user://altoriaplay.cfg")

func is_authenticated() -> bool:
	return not token.is_empty()

func request(method: int, path: String, body: Variant = null, authenticated := true) -> Dictionary:
	var req := HTTPRequest.new()
	req.timeout = 30.0
	add_child(req)
	var headers := PackedStringArray(["Accept: application/json", "User-Agent: AltoriaPlay-Godot/4.8"])
	if authenticated and not token.is_empty():
		headers.append("Authorization: Bearer " + token)
	var payload := PackedByteArray()
	if body != null:
		headers.append("Content-Type: application/json")
		payload = JSON.stringify(body).to_utf8_buffer()
	var err := req.request(api_base + path, headers, method, payload)
	if err != OK:
		req.queue_free()
		return {"ok": false, "error": "HTTP request could not start (%s)" % err}
	var result: Array = await req.request_completed
	req.queue_free()
	var code: int = result[1]
	var data: Variant = {}
	if result[3].size() > 0:
		var parsed := JSON.parse_string(result[3].get_string_from_utf8())
		if parsed != null:
			data = parsed
	var ok := code >= 200 and code < 300
	var message := ""
	if not ok:
		message = str(data.get("error", data.get("message", "HTTP %d" % code))) if data is Dictionary else "HTTP %d" % code
	return {"ok": ok, "status_code": code, "data": data, "error": message}

func login(username: String, password: String) -> Dictionary:
	var result: Dictionary = await request(HTTPClient.METHOD_POST, API_ROOT + "/auth/login", {"username": username, "password": password}, false)
	if result.ok:
		var data: Dictionary = result.data.get("data", result.data)
		token = str(data.get("token", data.get("access_token", "")))
		user = data.get("user", {})
		presence_status = int(data.get("presence", 1))
		save_settings()
		presence_changed.emit(presence_status)
		auth_changed.emit(true)
	return result

func restore_login() -> bool:
	if token.is_empty():
		return false
	var result: Dictionary = await request(HTTPClient.METHOD_GET, API_ROOT + "/auth/me")
	if result.ok:
		var data: Dictionary = result.data.get("data", result.data)
		user = data.get("user", data)
		presence_status = int(user.get("presence", 1))
		presence_changed.emit(presence_status)
		auth_changed.emit(true)
		return true
	token = ""
	save_settings()
	auth_changed.emit(false)
	return false

func logout() -> void:
	await end_presence()
	await request(HTTPClient.METHOD_POST, API_ROOT + "/auth/logout", {})
	token = ""
	user = {}
	save_settings()
	presence_status = 0
	presence_changed.emit(0)
	auth_changed.emit(false)

func start_presence(kind: String, game_id := 0) -> Dictionary:
	if not is_authenticated():
		return {"ok": false, "error": "Not authenticated"}
	var path := API_ROOT + "/presence/sessions/studio/start"
	if kind == "game":
		path = API_ROOT + "/presence/sessions/games/%d/start" % game_id
	var result: Dictionary = await request(HTTPClient.METHOD_POST, path, {})
	if result.ok:
		var data: Dictionary = result.data.get("data", result.data)
		presence_sessions[kind] = str(data.get("session_id", ""))
		heartbeat_interval = float(data.get("heartbeat_interval_seconds", HEARTBEAT_FALLBACK))
		presence_status = int(data.get("presence", 1))
		_heartbeat_timer.start(maxf(5.0, heartbeat_interval))
		presence_changed.emit(presence_status)
	return result

func _heartbeat_presence() -> void:
	if presence_sessions.is_empty() or _http_busy:
		return
	_http_busy = true
	for kind in presence_sessions.keys():
		var session_id := str(presence_sessions[kind])
		var result: Dictionary = await request(HTTPClient.METHOD_POST, API_ROOT + "/presence/sessions/%s/heartbeat" % session_id, {})
		if not result.ok:
			notification_received.emit("Presence heartbeat failed (%s): %s" % [kind, result.error])
	_http_busy = false

func end_presence(kind := "") -> void:
	if kind.is_empty():
		for key in presence_sessions.keys():
			var session_id := str(presence_sessions[key])
			if is_authenticated():
				var ended: Dictionary = await request(HTTPClient.METHOD_DELETE, API_ROOT + "/presence/sessions/" + session_id)
				if ended.ok:
					var payload: Dictionary = ended.data.get("data", ended.data)
					presence_status = int(payload.get("presence", presence_status))
		presence_sessions.clear()
	elif presence_sessions.has(kind):
		var session_id := str(presence_sessions[kind])
		if is_authenticated():
			var ended: Dictionary = await request(HTTPClient.METHOD_DELETE, API_ROOT + "/presence/sessions/" + session_id)
			if ended.ok:
				var payload: Dictionary = ended.data.get("data", ended.data)
				presence_status = int(payload.get("presence", presence_status))
		presence_sessions.erase(kind)
	if presence_sessions.is_empty():
		_heartbeat_timer.stop()
	presence_changed.emit(presence_status)

func _on_close_requested() -> void:
	# Best-effort graceful close; the backend's 60s lease expiry covers forced termination.
	if not presence_sessions.is_empty():
		await end_presence()
	if is_authenticated():
		await logout()
	get_tree().quit()

func get_games() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/games")

func get_my_games() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/games/mine")

func join_game(game_id: int) -> Dictionary:
	# Ticket issuance is matchmaking, not gameplay. The in-game presence lease
	# starts only after the dedicated server redeems the ticket successfully.
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/games/%d/join" % game_id, {"transports": ["enet"]})

func leave_game() -> void:
	await end_presence("game")

func download_game(game_id: int, destination: String) -> Dictionary:
	var req := HTTPRequest.new()
	req.timeout = 120.0
	add_child(req)
	var headers := PackedStringArray(["Accept: application/atpf, application/octet-stream"])
	if is_authenticated():
		headers.append("Authorization: Bearer " + token)
	var err := req.request(api_base + API_ROOT + "/games/%d/download" % game_id, headers)
	if err != OK:
		req.queue_free()
		return {"ok": false, "error": "Could not start game download"}
	var response: Array = await req.request_completed
	req.queue_free()
	if int(response[1]) < 200 or int(response[1]) >= 300:
		return {"ok": false, "error": "Game download failed (HTTP %d)" % int(response[1])}
	var file := FileAccess.open(destination, FileAccess.WRITE)
	if file == null:
		return {"ok": false, "error": "Could not write game file"}
	file.store_buffer(response[3])
	file.close()
	return {"ok": true, "path": destination, "bytes": response[3].size()}

func list_friends() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/friends")

func list_presence() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/presence")


func get_profile(user_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/users/%d/profile" % user_id)

func get_my_profile() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/users/me/profile")

func get_avatar(user_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/users/%d/avatar" % user_id)

func get_my_avatar() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/users/me/avatar")

func get_inventory(user_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/users/%d/inventory" % user_id)

func get_catalog() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/catalog")

func get_groups() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/groups")

func get_forums() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/forums")

func get_chats() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/chats")

func get_development_assets() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/assets")

func create_game(name: String, description: String) -> Dictionary:
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/games", {"name": name, "description": description})

func get_game_versions(game_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/games/%d/versions" % game_id)

func get_publish_status(game_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/games/%d/publish/status" % game_id)


func get_wallet() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/economy/wallet")

func get_transactions() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/economy/transactions")

func get_catalog_mine() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/catalog/mine")

func get_friend_requests() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/friend-requests")

func send_friend_request(user_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/friend-requests", {"to_user_id": user_id})

func accept_friend_request(request_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/friend-requests/%d/accept" % request_id, {})

func purchase_catalog_item(item_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/catalog/%d/purchase" % item_id, {})

func upload_asset_bytes(name: String, description: String, asset_type: String, raw: PackedByteArray, format_name: String, visibility := "private", asset_id := 0) -> Dictionary:
	if raw.is_empty() or raw.size() > 50 * 1024 * 1024:
		return {"ok": false, "error": "Asset must be between 1 byte and 50 MiB"}
	var digest := raw.sha256_text()
	var session: Dictionary = await request(HTTPClient.METHOD_POST, API_ROOT + "/assets/uploads", {
		"name": name, "description": description, "asset_type": asset_type,
		"format": format_name, "visibility": visibility, "total_bytes": raw.size(),
		"chunk_size": 1024 * 1024, "sha256": digest, "asset_id": asset_id
	})
	if not session.ok:
		return session
	var session_data: Dictionary = session.data.get("data", session.data)
	var upload_id := str(session_data.get("upload_id", ""))
	var chunk_size := int(session_data.get("chunk_size", 1024 * 1024))
	if upload_id.is_empty() or chunk_size <= 0:
		return {"ok": false, "error": "Backend returned an invalid upload session"}
	var chunk_count := int(ceil(float(raw.size()) / float(chunk_size)))
	for index in chunk_count:
		var start := index * chunk_size
		var chunk := raw.slice(start, mini(start + chunk_size, raw.size()))
		var chunk_result: Dictionary = await _request_binary(HTTPClient.METHOD_PUT, API_ROOT + "/assets/uploads/%s/chunks/%d" % [upload_id, index], chunk)
		if not chunk_result.ok:
			await request(HTTPClient.METHOD_DELETE, API_ROOT + "/assets/uploads/" + upload_id, {})
			return chunk_result
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/assets/uploads/%s/complete" % upload_id, {})

func _request_binary(method: int, path: String, bytes: PackedByteArray) -> Dictionary:
	var req := HTTPRequest.new()
	req.timeout = 120.0
	add_child(req)
	var headers := PackedStringArray(["Content-Type: application/octet-stream", "Accept: application/json"])
	if is_authenticated():
		headers.append("Authorization: Bearer " + token)
	var err := req.request_raw(api_base + path, headers, method, bytes)
	if err != OK:
		req.queue_free()
		return {"ok": false, "error": "Could not start binary upload (%s)" % err}
	var response: Array = await req.request_completed
	req.queue_free()
	var code := int(response[1])
	var parsed: Variant = JSON.parse_string(response[3].get_string_from_utf8()) if response[3].size() > 0 else {}
	return {"ok": code >= 200 and code < 300, "status_code": code, "data": parsed, "error": str(parsed.get("error", "HTTP %d" % code)) if parsed is Dictionary else "HTTP %d" % code}

func save_game_draft(game_id: int, atpf: PackedByteArray) -> Dictionary:
	return await _request_binary(HTTPClient.METHOD_PUT, API_ROOT + "/games/%d/draft" % game_id, atpf)

func publish_game(game_id: int, atpf: PackedByteArray) -> Dictionary:
	return await _request_binary(HTTPClient.METHOD_POST, API_ROOT + "/games/%d/publish" % game_id, atpf)

func get_asset_versions(asset_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/assets/%d/versions" % asset_id)

func create_asset_version(asset_id: int, name: String, asset_type: String, raw: PackedByteArray, format_name: String) -> Dictionary:
	return await upload_asset_bytes(name, "New asset version", asset_type, raw, format_name, "private", asset_id)

func download_asset_version(asset_id: int, version_id: int, destination: String) -> Dictionary:
	return await _download_to_file(API_ROOT + "/assets/%d/versions/%d/download" % [asset_id, version_id], destination)

func _download_to_file(path: String, destination: String) -> Dictionary:
	var req := HTTPRequest.new()
	req.timeout = 120.0
	add_child(req)
	var headers := PackedStringArray(["Accept: application/octet-stream"])
	if is_authenticated(): headers.append("Authorization: Bearer " + token)
	var err := req.request(api_base + path, headers)
	if err != OK:
		req.queue_free()
		return {"ok": false, "error": "Could not start download"}
	var response: Array = await req.request_completed
	req.queue_free()
	var code := int(response[1])
	if code < 200 or code >= 300:
		return {"ok": false, "error": "Download failed (HTTP %d)" % code}
	var file := FileAccess.open(destination, FileAccess.WRITE)
	if file == null: return {"ok": false, "error": "Could not write download"}
	file.store_buffer(response[3])
	file.close()
	return {"ok": true, "path": destination, "bytes": response[3].size()}

func update_my_avatar(changes: Dictionary) -> Dictionary:
	return await request(HTTPClient.METHOD_PATCH, API_ROOT + "/users/me/avatar", changes)

func wear_avatar_item(item_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/users/me/avatar/items/%d/wear" % item_id, {})

func remove_avatar_item(item_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_DELETE, API_ROOT + "/users/me/avatar/items/%d" % item_id)

func open_direct_message(user_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/chats/dm", {"user_id": user_id})

func send_chat_message(chat_id: int, message: String) -> Dictionary:
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/chats/%d/messages" % chat_id, {"body": message})

func decline_friend_request(request_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/friend-requests/%d/decline" % request_id, {})

func get_chat_messages(chat_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/chats/%d/messages" % chat_id)

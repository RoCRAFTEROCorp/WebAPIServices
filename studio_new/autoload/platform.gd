extends Node

signal auth_changed(logged_in: bool)
signal presence_changed(status: int)
signal notification_received(message: String)

const API_ROOT: String = "/altoriaplay-service"
const HEARTBEAT_FALLBACK: float = 15.0

var api_base: String = "http://127.0.0.1:8080"
var token: String = ""
var user: Dictionary = {}
var presence_sessions: Dictionary = {}
var presence_status: int = 0
var heartbeat_interval: float = HEARTBEAT_FALLBACK
var _heartbeat_timer: Timer
var _http_busy: bool = false


func _ready() -> void:
	_load_settings()
	_heartbeat_timer = Timer.new()
	_heartbeat_timer.wait_time = HEARTBEAT_FALLBACK
	_heartbeat_timer.timeout.connect(_heartbeat_presence)
	add_child(_heartbeat_timer)
	get_tree().auto_accept_quit = false
	get_tree().root.close_requested.connect(_on_close_requested)


func _load_settings() -> void:
	var cfg: ConfigFile = ConfigFile.new()
	var load_result: Error = cfg.load("user://altoriaplay.cfg")
	if load_result == OK:
		api_base = str(cfg.get_value("platform", "api_base", api_base)).trim_suffix("/")
		token = str(cfg.get_value("auth", "token", ""))


func save_settings() -> void:
	var cfg: ConfigFile = ConfigFile.new()
	cfg.set_value("platform", "api_base", api_base)
	cfg.set_value("auth", "token", token)
	cfg.save("user://altoriaplay.cfg")


func is_authenticated() -> bool:
	return not token.is_empty()


func _unwrap_data(response: Dictionary) -> Variant:
	var payload: Variant = response.get("data", {})
	if payload is Dictionary and payload.has("data"):
		return payload.get("data")
	return payload


func _unwrap_dictionary(response: Dictionary) -> Dictionary:
	var payload: Variant = _unwrap_data(response)
	if payload is Dictionary:
		return payload
	return {}


func request(method: int, path: String, body: Variant = null, authenticated: bool = true) -> Dictionary:
	var http_request: HTTPRequest = HTTPRequest.new()
	http_request.timeout = 30.0
	add_child(http_request)

	var headers: PackedStringArray = PackedStringArray()
	headers.append("Accept: application/json")
	headers.append("User-Agent: AltoriaPlay-Godot/4.8")
	if authenticated and not token.is_empty():
		headers.append("Authorization: Bearer " + token)

	var payload_text: String = ""
	if body != null:
		headers.append("Content-Type: application/json")
		payload_text = JSON.stringify(body)

	var request_error: Error = http_request.request(api_base + path, headers, method, payload_text)
	if request_error != OK:
		http_request.queue_free()
		return {"ok": false, "error": "HTTP request could not start (%s)" % request_error}

	var completed: Array = await http_request.request_completed
	http_request.queue_free()

	var response_code: int = int(completed[1])
	var response_bytes: PackedByteArray = completed[3]
	var response_data: Variant = {}
	if not response_bytes.is_empty():
		var parsed_json: Variant = JSON.parse_string(response_bytes.get_string_from_utf8())
		if parsed_json != null:
			response_data = parsed_json

	var request_ok: bool = response_code >= 200 and response_code < 300
	var error_message: String = ""
	if not request_ok:
		if response_data is Dictionary:
			error_message = str(response_data.get("error", response_data.get("message", "HTTP %d" % response_code)))
		else:
			error_message = "HTTP %d" % response_code

	return {
		"ok": request_ok,
		"status_code": response_code,
		"data": response_data,
		"error": error_message
	}


func login(username: String, password: String) -> Dictionary:
	var result: Dictionary = await request(
		HTTPClient.METHOD_POST,
		API_ROOT + "/auth/login",
		{"username": username, "password": password},
		false
	)
	if bool(result.get("ok", false)):
		var data: Dictionary = _unwrap_dictionary(result)
		token = str(data.get("token", data.get("access_token", "")))
		var returned_user: Variant = data.get("user", {})
		if returned_user is Dictionary:
			user = returned_user
		else:
			user = {}
		presence_status = int(data.get("presence", 1))
		save_settings()
		presence_changed.emit(presence_status)
		auth_changed.emit(true)
	return result


func restore_login() -> bool:
	if token.is_empty():
		return false
	var result: Dictionary = await request(HTTPClient.METHOD_GET, API_ROOT + "/auth/me")
	if bool(result.get("ok", false)):
		var data: Dictionary = _unwrap_dictionary(result)
		var returned_user: Variant = data.get("user", data)
		if returned_user is Dictionary:
			user = returned_user
		else:
			user = data
		presence_status = int(user.get("presence", 1))
		presence_changed.emit(presence_status)
		auth_changed.emit(true)
		return true
	token = ""
	user.clear()
	save_settings()
	auth_changed.emit(false)
	return false


func logout() -> void:
	await end_presence()
	await request(HTTPClient.METHOD_POST, API_ROOT + "/auth/logout", {})
	token = ""
	user.clear()
	save_settings()
	presence_status = 0
	presence_changed.emit(0)
	auth_changed.emit(false)


func start_presence(kind: String, game_id: int = 0) -> Dictionary:
	if not is_authenticated():
		return {"ok": false, "error": "Not authenticated"}

	var path: String = API_ROOT + "/presence/sessions/studio/start"
	if kind == "game":
		path = API_ROOT + "/presence/sessions/games/%d/start" % game_id

	var result: Dictionary = await request(HTTPClient.METHOD_POST, path, {})
	if bool(result.get("ok", false)):
		var data: Dictionary = _unwrap_dictionary(result)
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
	var session_kinds: Array = presence_sessions.keys()
	for kind in session_kinds:
		var session_id: String = str(presence_sessions.get(kind, ""))
		if session_id.is_empty():
			continue
		var heartbeat_path: String = API_ROOT + "/presence/sessions/%s/heartbeat" % session_id
		var result: Dictionary = await request(HTTPClient.METHOD_POST, heartbeat_path, {})
		if not bool(result.get("ok", false)):
			notification_received.emit("Presence heartbeat failed (%s): %s" % [str(kind), str(result.get("error", "Request failed"))])
	_http_busy = false


func end_presence(kind: String = "") -> void:
	if kind.is_empty():
		var session_kinds: Array = presence_sessions.keys()
		for session_kind in session_kinds:
			var session_id_all: String = str(presence_sessions.get(session_kind, ""))
			if not session_id_all.is_empty() and is_authenticated():
				var end_path_all: String = API_ROOT + "/presence/sessions/" + session_id_all
				var ended_all: Dictionary = await request(HTTPClient.METHOD_DELETE, end_path_all)
				if bool(ended_all.get("ok", false)):
					var ended_payload_all: Dictionary = _unwrap_dictionary(ended_all)
					presence_status = int(ended_payload_all.get("presence", presence_status))
			presence_sessions.erase(session_kind)
	else:
		if presence_sessions.has(kind):
			var session_id_one: String = str(presence_sessions.get(kind, ""))
			if not session_id_one.is_empty() and is_authenticated():
				var end_path_one: String = API_ROOT + "/presence/sessions/" + session_id_one
				var ended_one: Dictionary = await request(HTTPClient.METHOD_DELETE, end_path_one)
				if bool(ended_one.get("ok", false)):
					var ended_payload_one: Dictionary = _unwrap_dictionary(ended_one)
					presence_status = int(ended_payload_one.get("presence", presence_status))
			presence_sessions.erase(kind)

	if presence_sessions.is_empty():
		_heartbeat_timer.stop()
	presence_changed.emit(presence_status)


func _on_close_requested() -> void:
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
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/games/%d/join" % game_id, {"transports": ["enet"]})


func leave_game() -> void:
	await end_presence("game")


func download_game(game_id: int, destination: String) -> Dictionary:
	var http_request: HTTPRequest = HTTPRequest.new()
	http_request.timeout = 120.0
	add_child(http_request)

	var headers: PackedStringArray = PackedStringArray()
	headers.append("Accept: application/atpf, application/octet-stream")
	if is_authenticated():
		headers.append("Authorization: Bearer " + token)

	var request_error: Error = http_request.request(api_base + API_ROOT + "/games/%d/download" % game_id, headers)
	if request_error != OK:
		http_request.queue_free()
		return {"ok": false, "error": "Could not start game download"}

	var completed: Array = await http_request.request_completed
	http_request.queue_free()
	var response_code: int = int(completed[1])
	if response_code < 200 or response_code >= 300:
		return {"ok": false, "error": "Game download failed (HTTP %d)" % response_code}

	var response_bytes: PackedByteArray = completed[3]
	var output_file: FileAccess = FileAccess.open(destination, FileAccess.WRITE)
	if output_file == null:
		return {"ok": false, "error": "Could not write game file"}
	output_file.store_buffer(response_bytes)
	output_file.close()
	return {"ok": true, "path": destination, "bytes": response_bytes.size()}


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


func fetch_groups() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/groups")


func get_forums() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/forums")


func get_chats() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/chats")


func get_development_assets() -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/assets")


func create_game(game_name: String, description: String) -> Dictionary:
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/games", {"name": game_name, "description": description})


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


func decline_friend_request(request_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/friend-requests/%d/decline" % request_id, {})


func purchase_catalog_item(item_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_POST, API_ROOT + "/catalog/%d/purchase" % item_id, {})


func _sha256_hex(bytes: PackedByteArray) -> String:
	var hashing: HashingContext = HashingContext.new()
	var start_error: Error = hashing.start(HashingContext.HASH_SHA256)
	if start_error != OK:
		return ""
	hashing.update(bytes)
	var digest_bytes: PackedByteArray = hashing.finish()
	return digest_bytes.hex_encode()


func upload_asset_bytes(asset_name: String, description: String, asset_type: String, raw: PackedByteArray, format_name: String, visibility: String = "private", asset_id: int = 0) -> Dictionary:
	if raw.is_empty() or raw.size() > 50 * 1024 * 1024:
		return {"ok": false, "error": "Asset must be between 1 byte and 50 MiB"}

	var digest: String = _sha256_hex(raw)
	if digest.is_empty():
		return {"ok": false, "error": "Could not calculate asset checksum"}

	var session: Dictionary = await request(HTTPClient.METHOD_POST, API_ROOT + "/assets/uploads", {
		"name": asset_name,
		"description": description,
		"asset_type": asset_type,
		"format": format_name,
		"visibility": visibility,
		"total_bytes": raw.size(),
		"chunk_size": 1024 * 1024,
		"sha256": digest,
		"asset_id": asset_id
	})
	if not bool(session.get("ok", false)):
		return session

	var session_data: Dictionary = _unwrap_dictionary(session)
	var upload_id: String = str(session_data.get("upload_id", ""))
	var chunk_size: int = int(session_data.get("chunk_size", 1024 * 1024))
	if upload_id.is_empty() or chunk_size <= 0:
		return {"ok": false, "error": "Backend returned an invalid upload session"}

	var chunk_count: int = int(ceil(float(raw.size()) / float(chunk_size)))
	for index in range(chunk_count):
		var start_offset: int = index * chunk_size
		var end_offset: int = mini(start_offset + chunk_size, raw.size())
		var chunk: PackedByteArray = raw.slice(start_offset, end_offset)
		var chunk_path: String = API_ROOT + "/assets/uploads/%s/chunks/%d" % [upload_id, index]
		var chunk_result: Dictionary = await _request_binary(HTTPClient.METHOD_PUT, chunk_path, chunk)
		if not bool(chunk_result.get("ok", false)):
			await request(HTTPClient.METHOD_DELETE, API_ROOT + "/assets/uploads/" + upload_id, {})
			return chunk_result

	return await request(HTTPClient.METHOD_POST, API_ROOT + "/assets/uploads/%s/complete" % upload_id, {})


func _request_binary(method: int, path: String, bytes: PackedByteArray) -> Dictionary:
	var http_request: HTTPRequest = HTTPRequest.new()
	http_request.timeout = 120.0
	add_child(http_request)

	var headers: PackedStringArray = PackedStringArray()
	headers.append("Content-Type: application/octet-stream")
	headers.append("Accept: application/json")
	if is_authenticated():
		headers.append("Authorization: Bearer " + token)

	var request_error: Error = http_request.request_raw(api_base + path, headers, method, bytes)
	if request_error != OK:
		http_request.queue_free()
		return {"ok": false, "error": "Could not start binary upload (%s)" % request_error}

	var completed: Array = await http_request.request_completed
	http_request.queue_free()
	var response_code: int = int(completed[1])
	var response_bytes: PackedByteArray = completed[3]
	var parsed: Variant = {}
	if not response_bytes.is_empty():
		var parsed_json: Variant = JSON.parse_string(response_bytes.get_string_from_utf8())
		if parsed_json != null:
			parsed = parsed_json

	var request_ok: bool = response_code >= 200 and response_code < 300
	var error_message: String = ""
	if not request_ok:
		if parsed is Dictionary:
			error_message = str(parsed.get("error", "HTTP %d" % response_code))
		else:
			error_message = "HTTP %d" % response_code

	return {
		"ok": request_ok,
		"status_code": response_code,
		"data": parsed,
		"error": error_message
	}


func save_game_draft(game_id: int, atpf: PackedByteArray) -> Dictionary:
	return await _request_binary(HTTPClient.METHOD_PUT, API_ROOT + "/games/%d/draft" % game_id, atpf)


func publish_game(game_id: int, atpf: PackedByteArray) -> Dictionary:
	return await _request_binary(HTTPClient.METHOD_POST, API_ROOT + "/games/%d/publish" % game_id, atpf)


func get_asset_versions(asset_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/assets/%d/versions" % asset_id)


func create_asset_version(asset_id: int, asset_name: String, asset_type: String, raw: PackedByteArray, format_name: String) -> Dictionary:
	return await upload_asset_bytes(asset_name, "New asset version", asset_type, raw, format_name, "private", asset_id)


func download_asset_version(asset_id: int, version_id: int, destination: String) -> Dictionary:
	var path: String = API_ROOT + "/assets/%d/versions/%d/download" % [asset_id, version_id]
	return await _download_to_file(path, destination)


func _download_to_file(path: String, destination: String) -> Dictionary:
	var http_request: HTTPRequest = HTTPRequest.new()
	http_request.timeout = 120.0
	add_child(http_request)

	var headers: PackedStringArray = PackedStringArray()
	headers.append("Accept: application/octet-stream")
	if is_authenticated():
		headers.append("Authorization: Bearer " + token)

	var request_error: Error = http_request.request(api_base + path, headers)
	if request_error != OK:
		http_request.queue_free()
		return {"ok": false, "error": "Could not start download"}

	var completed: Array = await http_request.request_completed
	http_request.queue_free()
	var response_code: int = int(completed[1])
	if response_code < 200 or response_code >= 300:
		return {"ok": false, "error": "Download failed (HTTP %d)" % response_code}

	var response_bytes: PackedByteArray = completed[3]
	var output_file: FileAccess = FileAccess.open(destination, FileAccess.WRITE)
	if output_file == null:
		return {"ok": false, "error": "Could not write download"}
	output_file.store_buffer(response_bytes)
	output_file.close()
	return {"ok": true, "path": destination, "bytes": response_bytes.size()}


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


func get_chat_messages(chat_id: int) -> Dictionary:
	return await request(HTTPClient.METHOD_GET, API_ROOT + "/chats/%d/messages" % chat_id)

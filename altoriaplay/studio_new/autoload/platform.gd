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

func request(method: int, path: String, body: Variant = null, authenticated: bool = true) -> Dictionary:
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

func start_presence(kind: String, game_id: int = 0) -> Dictionary:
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

func end_presence(kind: String = "") -> void:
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
    var result: Dictionary = await request(HTTPClient.METHOD_POST, API_ROOT + "/games/%d/join" % game_id, {"transports": ["enet"]})
    if result.ok:
        var data: Dictionary = result.data.get("data", result.data)
        var presence: Dictionary = await start_presence("game", game_id)
        if not presence.ok:
            notification_received.emit("Game joined but presence could not be started.")
    return result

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


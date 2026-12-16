extends Node

signal auth_changed(logged_in: bool)
signal presence_changed(status: int)

const API_ROOT = "/altoriaplay-service"
var api_base: String = "http://127.0.0.1:8080"
var token: String = ""
var user: Dictionary = {}
var presence_status: int = 0
var _sessions: Dictionary = {}
var _heartbeat: Timer
var _request_lock: bool = false

func _ready() -> void:
    var cfg = ConfigFile.new()
    if cfg.load("user://altoriaplay.cfg") == OK:
        api_base = str(cfg.get_value("platform", "api_base", api_base)).trim_suffix("/")
        token = str(cfg.get_value("auth", "token", ""))
    _heartbeat = Timer.new()
    _heartbeat.wait_time = 15.0
    _heartbeat.timeout.connect(_send_heartbeats)
    add_child(_heartbeat)

func save_settings() -> void:
    var cfg = ConfigFile.new()
    cfg.set_value("platform", "api_base", api_base)
    cfg.set_value("auth", "token", token)
    cfg.save("user://altoriaplay.cfg")

func is_authenticated() -> bool:
    return not token.is_empty()

func request(method: int, path: String, body: Variant = null, authenticated: bool = true) -> Dictionary:
    var req = HTTPRequest.new()
    req.timeout = 25.0
    add_child(req)
    var headers = PackedStringArray(["Accept: application/json", "User-Agent: AltoriaPlay-Godot/4.8"])
    if authenticated and not token.is_empty():
        headers.append("Authorization: Bearer " + token)
    var payload = ""
    if body != null:
        headers.append("Content-Type: application/json")
        payload = JSON.stringify(body)
    var err = req.request(api_base + path, headers, method, payload)
    if err != OK:
        req.queue_free()
        return {"ok": false, "error": "Could not start HTTP request: %s" % err}
    var response = await req.request_completed
    req.queue_free()
    var code = int(response[1])
    var parsed: Variant = {}
    var raw: PackedByteArray = response[3]
    if not raw.is_empty():
        var parser = JSON.new()
        if parser.parse(raw.get_string_from_utf8()) == OK:
            parsed = parser.data
    var ok = code >= 200 and code < 300
    var message = ""
    if not ok:
        if parsed is Dictionary:
            message = str(parsed.get("error", parsed.get("message", "HTTP %d" % code)))
        else:
            message = "HTTP %d" % code
    return {"ok": ok, "status_code": code, "data": parsed, "error": message}

func _data(result: Dictionary) -> Dictionary:
    var value: Variant = result.get("data", {})
    if value is Dictionary and value.has("data"):
        value = value.get("data")
    if value is Dictionary:
        return value
    return {}

func login(username: String, password: String) -> Dictionary:
    var result = await request(HTTPClient.METHOD_POST, API_ROOT + "/auth/login", {"username": username, "password": password}, false)
    if result.get("ok", false):
        var data = _data(result)
        token = str(data.get("token", data.get("access_token", "")))
        var returned_user: Variant = data.get("user", {})
        user = returned_user if returned_user is Dictionary else {}
        presence_status = 1
        save_settings()
        presence_changed.emit(presence_status)
        auth_changed.emit(true)
    return result

func restore_login() -> bool:
    if token.is_empty():
        return false
    var result = await request(HTTPClient.METHOD_GET, API_ROOT + "/auth/me")
    if not result.get("ok", false):
        token = ""
        user.clear()
        save_settings()
        auth_changed.emit(false)
        return false
    var data = _data(result)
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
        return {"ok": false, "error": "Not logged in"}
    var path = API_ROOT + "/presence/sessions/studio/start"
    if kind == "game":
        path = API_ROOT + "/presence/sessions/games/%d/start" % game_id
    var result = await request(HTTPClient.METHOD_POST, path, {})
    if result.get("ok", false):
        var data = _data(result)
        _sessions[kind] = str(data.get("session_id", ""))
        presence_status = int(data.get("presence", 2 if kind == "studio" else 3))
        _heartbeat.start(15.0)
        presence_changed.emit(presence_status)
    return result

func end_presence(kind: String = "") -> void:
    var keys = _sessions.keys()
    for key in keys:
        if not kind.is_empty() and str(key) != kind:
            continue
        var session_id = str(_sessions.get(key, ""))
        if not session_id.is_empty() and is_authenticated():
            var result = await request(HTTPClient.METHOD_DELETE, API_ROOT + "/presence/sessions/" + session_id)
            if result.get("ok", false):
                presence_status = int(_data(result).get("presence", presence_status))
        _sessions.erase(key)
    if _sessions.is_empty():
        _heartbeat.stop()
    presence_changed.emit(presence_status)

func _send_heartbeats() -> void:
    if _request_lock:
        return
    _request_lock = true
    for key in _sessions.keys():
        var sid = str(_sessions[key])
        if not sid.is_empty():
            await request(HTTPClient.METHOD_POST, API_ROOT + "/presence/sessions/%s/heartbeat" % sid, {})
    _request_lock = false

func list_friends() -> Dictionary:
    return await request(HTTPClient.METHOD_GET, API_ROOT + "/friends")

func get_games() -> Dictionary:
    return await request(HTTPClient.METHOD_GET, API_ROOT + "/games")

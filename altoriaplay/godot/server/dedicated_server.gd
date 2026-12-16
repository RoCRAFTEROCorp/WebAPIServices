extends Node

const SERVER_KEY_ENV = "ALTORIAPLAY_GAME_SERVER_KEY"
const API_ROOT = "/altoriaplay-service"
var api_base = "http://127.0.0.1:8080"
var server_key = ""
var game_id = 0
var game_version = 1
var port = 7777
var max_players = 32
var advertise_host = "127.0.0.1"
var server_id = ""
var heartbeat_timer: Timer
var args: Array = []

func _ready() -> void:
    args = OS.get_cmdline_user_args()
    _read_args()
    server_key = OS.get_environment(SERVER_KEY_ENV)
    if server_key.length() < 32 or game_id <= 0:
        push_error("Dedicated server requires ALTORIAPLAY_GAME_SERVER_KEY and --game-id")
        get_tree().quit(2)
        return
    var error = AltoriaGameNet.host_server(port, max_players)
    if error != OK:
        push_error("Could not start ENet server: %s" % error)
        get_tree().quit(3)
        return
    await _register_server()

func _read_args() -> void:
    for argument in args:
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
    var request_node = HTTPRequest.new()
    add_child(request_node)
    var headers = PackedStringArray(["Content-Type: application/json", "X-AltoriaPlay-Server-Key: " + server_key])
    var error = request_node.request(api_base + path, headers, method, JSON.stringify(payload))
    if error != OK:
        request_node.queue_free()
        return {"ok": false, "error": str(error)}
    var response = await request_node.request_completed
    request_node.queue_free()
    var code = int(response[1])
    var parsed: Variant = {}
    if response[3].size() > 0:
        var parser = JSON.new()
        if parser.parse(response[3].get_string_from_utf8()) == OK:
            parsed = parser.data
    return {"ok": code >= 200 and code < 300, "data": parsed, "code": code}

func _register_server() -> void:
    var result = await _http(HTTPClient.METHOD_POST, API_ROOT + "/internal/game-servers/register", {"game_id": game_id, "game_version": game_version, "host": advertise_host, "port": port, "transport": "enet", "max_players": max_players, "build_version": "godot-4.8"})
    if not result.get("ok", false):
        push_error("Server registration failed: %s" % result)
        get_tree().quit(4)
        return
    var data: Variant = result.get("data", {})
    if data is Dictionary and data.has("data"):
        data = data.get("data")
    if data is Dictionary:
        server_id = str(data.get("server_id", ""))
    heartbeat_timer = Timer.new()
    heartbeat_timer.wait_time = 10.0
    heartbeat_timer.timeout.connect(_heartbeat)
    add_child(heartbeat_timer)
    heartbeat_timer.start()

func _heartbeat() -> void:
    if server_id.is_empty():
        return
    await _http(HTTPClient.METHOD_PUT, API_ROOT + "/internal/game-servers/%s/heartbeat" % server_id, {"player_count": multiplayer.get_peers().size()})

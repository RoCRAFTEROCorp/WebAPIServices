extends Node

signal connected
signal connection_failed(reason: String)
signal player_joined(peer_id: int)
signal player_left(peer_id: int)
signal game_message(payload: Dictionary)

var peer := ENetMultiplayerPeer.new()
var server_address := ""
var server_port := 0
var join_ticket := ""
var is_host := false

func connect_to_match(match_data: Dictionary) -> Error:
    var server: Dictionary = match_data.get("server", {})
    server_address = str(server.get("host", ""))
    server_port = int(server.get("port", 0))
    join_ticket = str(match_data.get("ticket", ""))
    if str(server.get("transport", "enet")) != "enet":
        return ERR_UNAVAILABLE
    if server_address.is_empty() or server_port <= 0 or join_ticket.is_empty():
        return ERR_INVALID_PARAMETER
    peer = ENetMultiplayerPeer.new()
    var err := peer.create_client(server_address, server_port)
    if err != OK:
        return err
    multiplayer.multiplayer_peer = peer
    multiplayer.connected_to_server.connect(_on_connected, CONNECT_ONE_SHOT)
    multiplayer.connection_failed.connect(_on_failed, CONNECT_ONE_SHOT)
    return OK

func host_server(port: int, max_clients: int) -> Error:
    peer = ENetMultiplayerPeer.new()
    var err := peer.create_server(port, max_clients)
    if err != OK:
        return err
    multiplayer.multiplayer_peer = peer
    is_host = true
    if not multiplayer.peer_connected.is_connected(_on_peer_connected):
        multiplayer.peer_connected.connect(_on_peer_connected)
    if not multiplayer.peer_disconnected.is_connected(_on_peer_disconnected):
        multiplayer.peer_disconnected.connect(_on_peer_disconnected)
    return OK

func _on_connected() -> void:
    connected.emit()
    redeem_join_ticket.rpc_id(1, join_ticket)

@rpc("any_peer", "call_remote", "reliable")
func redeem_join_ticket(ticket: String) -> void:
    if is_host:
        game_message.emit({"type": "ticket_received", "peer_id": multiplayer.get_remote_sender_id(), "ticket": ticket})

@rpc("authority", "call_remote", "reliable")
func ticket_response(accepted: bool, message: String) -> void:
    if not accepted:
        connection_failed.emit(message)
    else:
        game_message.emit({"type": "authenticated", "message": message})

func accept_peer(peer_id: int, accepted: bool, message: String = "") -> void:
    ticket_response.rpc_id(peer_id, accepted, message)

func _on_failed() -> void:
    connection_failed.emit("Connection to dedicated server failed")

func _on_peer_connected(id: int) -> void:
    player_joined.emit(id)

func _on_peer_disconnected(id: int) -> void:
    player_left.emit(id)

func disconnect_game() -> void:
    if multiplayer.multiplayer_peer != null:
        multiplayer.multiplayer_peer.close()
    multiplayer.multiplayer_peer = null
    is_host = false

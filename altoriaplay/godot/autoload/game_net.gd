extends Node

signal connected
signal connection_failed(reason: String)
signal disconnected
signal player_joined(peer_id: int)
signal player_left(peer_id: int)
signal game_message(payload: Dictionary)
signal snapshot_received(snapshot: Dictionary)

var peer := ENetMultiplayerPeer.new()
var server_address := ""
var server_port := 0
var join_ticket := ""
var is_host := false
var _connected_once := false

func _ready() -> void:
	if not multiplayer.connected_to_server.is_connected(_on_connected):
		multiplayer.connected_to_server.connect(_on_connected)
	if not multiplayer.connection_failed.is_connected(_on_failed):
		multiplayer.connection_failed.connect(_on_failed)
	if not multiplayer.server_disconnected.is_connected(_on_server_disconnected):
		multiplayer.server_disconnected.connect(_on_server_disconnected)
	if not multiplayer.peer_connected.is_connected(_on_peer_connected):
		multiplayer.peer_connected.connect(_on_peer_connected)
	if not multiplayer.peer_disconnected.is_connected(_on_peer_disconnected):
		multiplayer.peer_disconnected.connect(_on_peer_disconnected)

func connect_to_match(match_data: Dictionary) -> Error:
	var server: Dictionary = match_data.get("server", {})
	server_address = str(server.get("host", ""))
	server_port = int(server.get("port", 0))
	join_ticket = str(match_data.get("ticket", ""))
	if str(server.get("transport", "enet")) != "enet" or server_address.is_empty() or server_port <= 0 or join_ticket.is_empty():
		return ERR_INVALID_PARAMETER
	disconnect_game()
	peer = ENetMultiplayerPeer.new()
	var err := peer.create_client(server_address, server_port)
	if err != OK:
		return err
	multiplayer.multiplayer_peer = peer
	_connected_once = false
	return OK

func host_server(port: int, max_clients: int) -> Error:
	disconnect_game()
	peer = ENetMultiplayerPeer.new()
	var err := peer.create_server(port, max_clients)
	if err != OK:
		return err
	multiplayer.multiplayer_peer = peer
	is_host = true
	return OK

func _on_connected() -> void:
	_connected_once = true
	connected.emit()
	redeem_join_ticket.rpc_id(1, join_ticket)

func _on_failed() -> void:
	connection_failed.emit("Connection to dedicated server failed")
	multiplayer.multiplayer_peer = null
	is_host = false

func _on_server_disconnected() -> void:
	disconnected.emit()
	multiplayer.multiplayer_peer = null
	is_host = false

func _on_peer_connected(id: int) -> void:
	if is_host:
		player_joined.emit(id)

func _on_peer_disconnected(id: int) -> void:
	if is_host:
		player_left.emit(id)

@rpc("any_peer", "call_remote", "reliable")
func redeem_join_ticket(ticket: String) -> void:
	if is_host:
		game_message.emit({"type": "ticket_received", "peer_id": multiplayer.get_remote_sender_id(), "ticket": ticket})

@rpc("authority", "call_remote", "reliable")
func ticket_response(accepted: bool, message: String, assigned_peer_id: int = 0) -> void:
	if not accepted:
		connection_failed.emit(message)
	else:
		game_message.emit({"type": "authenticated", "message": message, "peer_id": assigned_peer_id})

@rpc("authority", "call_remote", "unreliable_ordered")
func receive_world_snapshot(snapshot: Dictionary) -> void:
	snapshot_received.emit(snapshot)

@rpc("any_peer", "call_remote", "unreliable_ordered")
func submit_player_input(input_state: Dictionary) -> void:
	if is_host:
		game_message.emit({"type": "player_input", "peer_id": multiplayer.get_remote_sender_id(), "input": input_state})

func send_snapshot_to(peer_id: int, snapshot: Dictionary) -> void:
	receive_world_snapshot.rpc_id(peer_id, snapshot)

func broadcast_snapshot(snapshot: Dictionary) -> void:
	if is_host:
		receive_world_snapshot.rpc(snapshot)

func accept_peer(peer_id: int, accepted: bool, message: String = "") -> void:
	ticket_response.rpc_id(peer_id, accepted, message, peer_id)

func disconnect_game() -> void:
	if multiplayer.multiplayer_peer != null:
		multiplayer.multiplayer_peer.close()
	multiplayer.multiplayer_peer = null
	is_host = false
	_connected_once = false

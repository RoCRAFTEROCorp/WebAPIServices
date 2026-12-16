extends Node

signal connected_to_game
signal connection_failed(reason: String)
signal disconnected_from_game
signal peer_joined(peer_id: int)
signal peer_left(peer_id: int)
signal message_received(message: Dictionary)
signal snapshot_received(snapshot: Dictionary)
signal player_joined(peer_id: int)
signal player_left(peer_id: int)

var peer: ENetMultiplayerPeer
var is_server := false
var ticket := ""
var _last_error := ""

func _ready() -> void:
	multiplayer.connected_to_server.connect(_on_connected)
	multiplayer.connection_failed.connect(_on_connection_failed)
	multiplayer.server_disconnected.connect(_on_server_disconnected)
	multiplayer.peer_connected.connect(_on_peer_connected)
	multiplayer.peer_disconnected.connect(_on_peer_disconnected)

func connect_to_match(match_data: Dictionary) -> Error:
	var server_value: Variant = match_data.get("server", {})
	if not (server_value is Dictionary):
		return ERR_INVALID_DATA
	var server: Dictionary = server_value
	var host := str(server.get("host", ""))
	var port := int(server.get("port", 0))
	ticket = str(match_data.get("ticket", match_data.get("join_ticket", "")))
	if host.is_empty() or port < 1 or port > 65535 or ticket.is_empty():
		return ERR_INVALID_PARAMETER
	disconnect_game()
	peer = ENetMultiplayerPeer.new()
	var err := peer.create_client(host, port)
	if err == OK:
		multiplayer.multiplayer_peer = peer
		is_server = false
	return err

func host_server(port_number: int, maximum_clients: int) -> Error:
	disconnect_game()
	peer = ENetMultiplayerPeer.new()
	var err := peer.create_server(port_number, maximum_clients)
	if err == OK:
		multiplayer.multiplayer_peer = peer
		is_server = true
	return err

func _on_connected() -> void:
	connected_to_game.emit()
	submit_ticket.rpc_id(1, ticket)
func _on_connection_failed() -> void:
	connection_failed.emit("ENet connection failed")
	disconnect_game()
func _on_server_disconnected() -> void:
	disconnected_from_game.emit()
	disconnect_game()
func _on_peer_connected(id: int) -> void:
	if is_server:
		peer_joined.emit(id)
		player_joined.emit(id)
func _on_peer_disconnected(id: int) -> void:
	if is_server:
		peer_left.emit(id)
		player_left.emit(id)

@rpc("any_peer", "call_remote", "reliable")
func submit_ticket(value: String) -> void:
	if is_server:
		message_received.emit({"type": "ticket", "peer_id": multiplayer.get_remote_sender_id(), "ticket": value})

@rpc("authority", "call_remote", "reliable")
func ticket_result(accepted: bool, message: String) -> void:
	if not accepted:
		connection_failed.emit(message)

@rpc("any_peer", "call_remote", "unreliable_ordered")
func submit_input(input_state: Dictionary) -> void:
	if is_server:
		message_received.emit({"type": "input", "peer_id": multiplayer.get_remote_sender_id(), "input": input_state})

@rpc("authority", "call_remote", "unreliable_ordered")
func receive_snapshot(snapshot: Dictionary) -> void:
	snapshot_received.emit(snapshot)
	message_received.emit({"type": "snapshot", "data": snapshot})

func send_snapshot(snapshot: Dictionary) -> void:
	if is_server:
		receive_snapshot.rpc(snapshot)

func disconnect_game() -> void:
	if multiplayer.multiplayer_peer != null:
		multiplayer.multiplayer_peer.close()
	multiplayer.multiplayer_peer = null
	peer = null
	is_server = false

extends Control

var root: VBoxContainer
var status_label: Label
var content: Control

var _launch_studio_after_login: bool = false
var _api_base_edit: LineEdit
var _friend_user_id_input: LineEdit
var _friend_feedback: Label
var _chat_user_id_input: LineEdit
var _chat_feedback: Label
var _message_composer: LineEdit
var _message_feedback: Label
var _avatar_editor: TextEdit
var _login_username_input: LineEdit
var _login_password_input: LineEdit
var _active_chat_id: int = 0


func _ready() -> void:
	if OS.has_feature("altoriaplay_server") or OS.get_cmdline_user_args().has("--server"):
		get_tree().change_scene_to_file("res://scenes/dedicated_server.tscn")
		return

	_build_ui()
	if not AltoriaGameNet.game_message.is_connected(_on_game_message):
		AltoriaGameNet.game_message.connect(_on_game_message)

	if AltoriaPlatform.is_authenticated():
		await AltoriaPlatform.restore_login()

	if OS.has_feature("altoriaplay_studio") or OS.get_cmdline_user_args().has("--studio"):
		if AltoriaPlatform.is_authenticated():
			_open_studio()
		else:
			_launch_studio_after_login = true
			_show_login()
	else:
		_show_home()


func _build_ui() -> void:
	var background: ColorRect = ColorRect.new()
	background.color = Color("#111827")
	background.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(background)

	root = VBoxContainer.new()
	root.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	root.add_theme_constant_override("margin_left", 28)
	root.add_theme_constant_override("margin_right", 28)
	root.add_theme_constant_override("margin_top", 22)
	root.add_theme_constant_override("margin_bottom", 22)
	add_child(root)

	var header: HBoxContainer = HBoxContainer.new()
	root.add_child(header)

	var title: Label = Label.new()
	title.text = "ALTORIAPLAY  /  GODOT 4.8"
	title.add_theme_font_size_override("font_size", 24)
	header.add_child(title)

	var spacer: Control = Control.new()
	spacer.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	header.add_child(spacer)

	status_label = Label.new()
	status_label.text = "Offline"
	header.add_child(status_label)

	var separator: HSeparator = HSeparator.new()
	root.add_child(separator)

	content = VBoxContainer.new()
	content.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_child(content)


func _clear_content() -> void:
	if content == null:
		return
	for child in content.get_children():
		child.queue_free()


func _show_home() -> void:
	_clear_content()
	status_label.text = "Online" if AltoriaPlatform.is_authenticated() else "Offline"

	var heading: Label = Label.new()
	heading.text = "Welcome to AltoriaPlay"
	heading.add_theme_font_size_override("font_size", 34)
	content.add_child(heading)

	var description: Label = Label.new()
	description.text = "Create worlds, publish experiences, and play with friends."
	content.add_child(description)

	var actions: HBoxContainer = HBoxContainer.new()
	content.add_child(actions)
	if not OS.has_feature("altoriaplay_studio"):
		_button(actions, "Player", Callable(self, "_show_player"))
	if not OS.has_feature("altoriaplay_player"):
		_button(actions, "Studio", Callable(self, "_open_studio"))

	if not AltoriaPlatform.is_authenticated():
		_button(actions, "Log in", Callable(self, "_show_login"))
	else:
		_button(actions, "Log out", Callable(self, "_logout"))
		var platform_tools: HBoxContainer = HBoxContainer.new()
		content.add_child(platform_tools)
		_button(platform_tools, "Friends", Callable(self, "_show_friends"))
		_button(platform_tools, "Friend Requests", Callable(self, "_show_friend_requests"))
		_button(platform_tools, "Catalog", Callable(self, "_show_catalog"))
		_button(platform_tools, "Inventory", Callable(self, "_show_inventory"))
		_button(platform_tools, "Wallet", Callable(self, "_show_wallet"))
		_button(platform_tools, "Avatar", Callable(self, "_show_avatar"))

		var community_tools: HBoxContainer = HBoxContainer.new()
		content.add_child(community_tools)
		_button(community_tools, "Groups", Callable(self, "_show_groups"))
		_button(community_tools, "Forums", Callable(self, "_show_forums"))
		_button(community_tools, "Chats", Callable(self, "_show_chats"))

	var settings: HBoxContainer = HBoxContainer.new()
	content.add_child(settings)
	_api_base_edit = LineEdit.new()
	_api_base_edit.placeholder_text = "Backend URL"
	_api_base_edit.text = AltoriaPlatform.api_base
	_api_base_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	settings.add_child(_api_base_edit)
	_button(settings, "Save API URL", Callable(self, "_save_api_url"))


func _save_api_url() -> void:
	if _api_base_edit == null:
		return
	AltoriaPlatform.api_base = _api_base_edit.text.trim_suffix("/")
	AltoriaPlatform.save_settings()
	_set_status("Backend URL saved")


func _set_status(message: String) -> void:
	if status_label != null:
		status_label.text = message


func _unwrap_data(response: Dictionary) -> Variant:
	var payload: Variant = response.get("data", {})
	if payload is Dictionary and payload.has("data"):
		return payload.get("data")
	return payload


func _extract_array(payload: Variant, keys: Array) -> Array:
	if payload is Array:
		return payload
	if payload is Dictionary:
		for key in keys:
			var candidate: Variant = payload.get(str(key), [])
			if candidate is Array:
				return candidate
	return []


func _show_api_list(title_text: String, request_callable: Callable) -> void:
	_clear_content()
	var heading: Label = Label.new()
	heading.text = title_text
	heading.add_theme_font_size_override("font_size", 28)
	content.add_child(heading)

	var feedback: Label = Label.new()
	content.add_child(feedback)

	var call_value: Variant = await request_callable.call()
	var result: Dictionary = {}
	if call_value is Dictionary:
		result = call_value
	else:
		feedback.text = "The backend returned an unexpected response."
		_button(content, "Back", Callable(self, "_show_home"))
		return

	if not bool(result.get("ok", false)):
		feedback.text = str(result.get("error", "Request failed"))
	else:
		var data: Variant = _unwrap_data(result)
		var rows: Array = _extract_array(data, ["friends", "requests", "items", "assets", "groups", "forums", "chats", "messages", "inventory"])
		for row_value in rows:
			var line: Label = Label.new()
			line.text = JSON.stringify(row_value)
			line.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
			content.add_child(line)
		if rows.is_empty():
			feedback.text = JSON.stringify(data)

	_button(content, "Back", Callable(self, "_show_home"))


func _show_friends() -> void:
	_clear_content()
	var title: Label = Label.new()
	title.text = "Friends & Requests"
	content.add_child(title)

	_friend_user_id_input = LineEdit.new()
	_friend_user_id_input.placeholder_text = "User ID to add"
	content.add_child(_friend_user_id_input)

	_friend_feedback = Label.new()
	content.add_child(_friend_feedback)
	_button(content, "Send Friend Request", Callable(self, "_on_send_friend_request"))

	var friends_result: Dictionary = await AltoriaPlatform.list_friends()
	if not bool(friends_result.get("ok", false)):
		_friend_feedback.text = str(friends_result.get("error", "Could not load friends"))
	else:
		var friend_rows: Array = _extract_array(_unwrap_data(friends_result), ["friends"])
		for friend_value in friend_rows:
			if not (friend_value is Dictionary):
				continue
			var friend: Dictionary = friend_value
			var line: Label = Label.new()
			var friend_name: String = str(friend.get("username", friend.get("name", "Friend")))
			var presence_value: String = str(friend.get("presence", "?"))
			line.text = "%s  ·  presence %s" % [friend_name, presence_value]
			content.add_child(line)

	_button(content, "Back", Callable(self, "_show_home"))


func _on_send_friend_request() -> void:
	if _friend_user_id_input == null or _friend_feedback == null:
		return
	var user_id: int = int(_friend_user_id_input.text)
	if user_id <= 0:
		_friend_feedback.text = "Enter a valid user ID."
		return
	var result: Dictionary = await AltoriaPlatform.send_friend_request(user_id)
	if bool(result.get("ok", false)):
		_friend_feedback.text = "Request sent."
	else:
		_friend_feedback.text = str(result.get("error", "Request failed"))


func _show_friend_requests() -> void:
	_clear_content()
	var title: Label = Label.new()
	title.text = "Incoming Friend Requests"
	content.add_child(title)

	var feedback: Label = Label.new()
	content.add_child(feedback)
	var result: Dictionary = await AltoriaPlatform.get_friend_requests()
	if not bool(result.get("ok", false)):
		feedback.text = str(result.get("error", "Could not load friend requests"))
	else:
		var rows: Array = _extract_array(_unwrap_data(result), ["requests", "friend_requests"])
		for row_value in rows:
			if not (row_value is Dictionary):
				continue
			var request_row: Dictionary = row_value
			var request_id: int = int(request_row.get("id", 0))
			var row: HBoxContainer = HBoxContainer.new()
			content.add_child(row)

			var label: Label = Label.new()
			label.text = str(request_row.get("from_username", "User"))
			label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			row.add_child(label)

			var accept_callback: Callable = Callable(self, "_on_accept_friend_request").bind(request_id, feedback)
			var decline_callback: Callable = Callable(self, "_on_decline_friend_request").bind(request_id, feedback)
			_button(row, "Accept", accept_callback)
			_button(row, "Decline", decline_callback)

	_button(content, "Back", Callable(self, "_show_home"))


func _on_accept_friend_request(request_id: int, feedback: Label) -> void:
	var result: Dictionary = await AltoriaPlatform.accept_friend_request(request_id)
	if bool(result.get("ok", false)):
		feedback.text = "Friend request accepted."
		_show_friend_requests()
	else:
		feedback.text = str(result.get("error", "Could not accept request"))


func _on_decline_friend_request(request_id: int, feedback: Label) -> void:
	var result: Dictionary = await AltoriaPlatform.decline_friend_request(request_id)
	if bool(result.get("ok", false)):
		feedback.text = "Friend request declined."
		_show_friend_requests()
	else:
		feedback.text = str(result.get("error", "Could not decline request"))


func _show_chats() -> void:
	_clear_content()
	var title: Label = Label.new()
	title.text = "Messages"
	content.add_child(title)

	_chat_user_id_input = LineEdit.new()
	_chat_user_id_input.placeholder_text = "User ID to message"
	content.add_child(_chat_user_id_input)
	_chat_feedback = Label.new()
	content.add_child(_chat_feedback)
	_button(content, "Start Direct Message", Callable(self, "_on_start_direct_message"))

	var chats_result: Dictionary = await AltoriaPlatform.get_chats()
	if not bool(chats_result.get("ok", false)):
		_chat_feedback.text = str(chats_result.get("error", "Could not load chats"))
	else:
		var chat_rows: Array = _extract_array(_unwrap_data(chats_result), ["chats"])
		for chat_value in chat_rows:
			if not (chat_value is Dictionary):
				continue
			var chat: Dictionary = chat_value
			var chat_id: int = int(chat.get("id", 0))
			var row: HBoxContainer = HBoxContainer.new()
			content.add_child(row)
			var label: Label = Label.new()
			label.text = "Chat #%d  ·  %s" % [chat_id, str(chat.get("name", chat.get("kind", "Conversation")))]
			label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			row.add_child(label)
			var open_callback: Callable = Callable(self, "_show_chat").bind(chat_id)
			_button(row, "Open", open_callback)

	_button(content, "Back", Callable(self, "_show_home"))


func _on_start_direct_message() -> void:
	if _chat_user_id_input == null or _chat_feedback == null:
		return
	var user_id: int = int(_chat_user_id_input.text)
	if user_id <= 0:
		_chat_feedback.text = "Enter a valid user ID."
		return

	var opened: Dictionary = await AltoriaPlatform.open_direct_message(user_id)
	if not bool(opened.get("ok", false)):
		_chat_feedback.text = str(opened.get("error", "Could not create conversation"))
		return

	var data: Variant = _unwrap_data(opened)
	if not (data is Dictionary):
		_chat_feedback.text = "Backend did not return a chat ID."
		return
	var chat_data: Dictionary = data
	var chat_id: int = int(chat_data.get("id", chat_data.get("chat_id", 0)))
	if chat_id > 0:
		_show_chat(chat_id)
	else:
		_chat_feedback.text = "Backend did not return a chat ID."


func _show_chat(chat_id: int) -> void:
	_clear_content()
	_active_chat_id = chat_id

	var title: Label = Label.new()
	title.text = "Conversation #%d" % chat_id
	content.add_child(title)

	var transcript: TextEdit = TextEdit.new()
	transcript.editable = false
	transcript.size_flags_vertical = Control.SIZE_EXPAND_FILL
	content.add_child(transcript)

	var result: Dictionary = await AltoriaPlatform.get_chat_messages(chat_id)
	if bool(result.get("ok", false)):
		var message_rows: Array = _extract_array(_unwrap_data(result), ["messages"])
		for message_value in message_rows:
			if not (message_value is Dictionary):
				continue
			var message: Dictionary = message_value
			var sender: String = str(message.get("username", message.get("sender", "User")))
			var body: String = str(message.get("body", ""))
			transcript.text += "%s: %s\n" % [sender, body]
	else:
		transcript.text = str(result.get("error", "Could not load messages"))

	_message_composer = LineEdit.new()
	_message_composer.placeholder_text = "Write a message"
	content.add_child(_message_composer)
	_message_feedback = Label.new()
	content.add_child(_message_feedback)
	_button(content, "Send", Callable(self, "_on_send_chat_message"))
	_button(content, "Back to Chats", Callable(self, "_show_chats"))


func _on_send_chat_message() -> void:
	if _message_composer == null or _message_feedback == null:
		return
	var message_text: String = _message_composer.text.strip_edges()
	if message_text.is_empty():
		_message_feedback.text = "Write a message first."
		return
	var sent: Dictionary = await AltoriaPlatform.send_chat_message(_active_chat_id, message_text)
	if bool(sent.get("ok", false)):
		_show_chat(_active_chat_id)
	else:
		_message_feedback.text = str(sent.get("error", "Could not send message"))


func _show_catalog() -> void:
	_clear_content()
	var title: Label = Label.new()
	title.text = "Catalog"
	content.add_child(title)
	var feedback: Label = Label.new()
	content.add_child(feedback)

	var result: Dictionary = await AltoriaPlatform.get_catalog()
	if not bool(result.get("ok", false)):
		feedback.text = str(result.get("error", "Could not load catalog"))
	else:
		var rows: Array = _extract_array(_unwrap_data(result), ["items", "catalog"])
		for item_value in rows:
			if not (item_value is Dictionary):
				continue
			var item: Dictionary = item_value
			var row: HBoxContainer = HBoxContainer.new()
			content.add_child(row)
			var label: Label = Label.new()
			label.text = "%s  ·  %s" % [str(item.get("name", "Catalog item")), str(item.get("price", "Price unavailable"))]
			label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			row.add_child(label)
			var item_id: int = int(item.get("id", 0))
			var purchase_callback: Callable = Callable(self, "_on_purchase_item").bind(item_id, feedback)
			_button(row, "Purchase", purchase_callback)

	_button(content, "Back", Callable(self, "_show_home"))


func _on_purchase_item(item_id: int, feedback: Label) -> void:
	var purchase: Dictionary = await AltoriaPlatform.purchase_catalog_item(item_id)
	if bool(purchase.get("ok", false)):
		feedback.text = "Purchase completed."
	else:
		feedback.text = str(purchase.get("error", "Purchase failed"))


func _show_avatar() -> void:
	_clear_content()
	var heading: Label = Label.new()
	heading.text = "Avatar & Appearance"
	content.add_child(heading)

	var result: Dictionary = await AltoriaPlatform.get_my_avatar()
	var avatar_data: Variant = _unwrap_data(result)
	_avatar_editor = TextEdit.new()
	_avatar_editor.custom_minimum_size.y = 220.0
	if bool(result.get("ok", false)):
		_avatar_editor.text = JSON.stringify(avatar_data, "  ")
	else:
		_avatar_editor.text = str(result.get("error", "Could not load avatar"))
	content.add_child(_avatar_editor)
	_button(content, "Save Avatar Changes", Callable(self, "_on_save_avatar"))
	_button(content, "Back", Callable(self, "_show_home"))


func _on_save_avatar() -> void:
	if _avatar_editor == null:
		return
	var parsed: Variant = JSON.parse_string(_avatar_editor.text)
	if not (parsed is Dictionary):
		_set_status("Avatar JSON must be an object")
		return
	var changes: Dictionary = parsed
	var updated: Dictionary = await AltoriaPlatform.update_my_avatar(changes)
	if bool(updated.get("ok", false)):
		_set_status("Avatar updated")
	else:
		_set_status(str(updated.get("error", "Could not update avatar")))


func _show_inventory() -> void:
	await _show_api_list("Inventory", Callable(self, "_fetch_inventory"))


func _fetch_inventory() -> Dictionary:
	var user_id: int = int(AltoriaPlatform.user.get("id", 0))
	return await AltoriaPlatform.get_inventory(user_id)


func _show_groups() -> void:
	await _show_api_list("Groups", Callable(self, "_fetch_groups"))


func _fetch_groups() -> Dictionary:
	return await AltoriaPlatform.fetch_groups()


func _show_forums() -> void:
	await _show_api_list("Forums", Callable(self, "_fetch_forums"))


func _fetch_forums() -> Dictionary:
	return await AltoriaPlatform.get_forums()


func _show_transactions() -> void:
	await _show_api_list("Transactions", Callable(self, "_fetch_transactions"))


func _fetch_transactions() -> Dictionary:
	return await AltoriaPlatform.get_transactions()


func _show_wallet() -> void:
	_clear_content()
	var heading: Label = Label.new()
	heading.text = "Wallet"
	content.add_child(heading)

	var result: Dictionary = await AltoriaPlatform.get_wallet()
	var data: Variant = _unwrap_data(result)
	var label: Label = Label.new()
	if bool(result.get("ok", false)):
		label.text = JSON.stringify(data)
	else:
		label.text = str(result.get("error", "Could not load wallet"))
	content.add_child(label)

	_button(content, "View transactions", Callable(self, "_show_transactions"))
	_button(content, "Back", Callable(self, "_show_home"))


func _show_login() -> void:
	_clear_content()
	_login_username_input = LineEdit.new()
	_login_username_input.placeholder_text = "Username"
	content.add_child(_login_username_input)

	_login_password_input = LineEdit.new()
	_login_password_input.placeholder_text = "Password"
	_login_password_input.secret = true
	content.add_child(_login_password_input)

	var feedback: Label = Label.new()
	content.add_child(feedback)
	_button(content, "Sign in", Callable(self, "_on_sign_in").bind(feedback))
	_button(content, "Back", Callable(self, "_show_home"))


func _on_sign_in(feedback: Label) -> void:
	if _login_username_input == null or _login_password_input == null:
		return
	var result: Dictionary = await AltoriaPlatform.login(_login_username_input.text, _login_password_input.text)
	if bool(result.get("ok", false)):
		feedback.text = "Signed in."
		if _launch_studio_after_login:
			_launch_studio_after_login = false
			_open_studio()
		else:
			_show_home()
	else:
		feedback.text = str(result.get("error", "Sign-in failed"))


func _show_player() -> void:
	_clear_content()
	var title: Label = Label.new()
	title.text = "Discover experiences"
	title.add_theme_font_size_override("font_size", 28)
	content.add_child(title)

	var feedback: Label = Label.new()
	content.add_child(feedback)
	var list: VBoxContainer = VBoxContainer.new()
	content.add_child(list)

	var result: Dictionary = await AltoriaPlatform.get_games()
	if not bool(result.get("ok", false)):
		feedback.text = str(result.get("error", "Could not load games"))
	else:
		var games: Array = _extract_array(_unwrap_data(result), ["games", "experiences"])
		for game_value in games:
			if not (game_value is Dictionary):
				continue
			var game: Dictionary = game_value
			var row: HBoxContainer = HBoxContainer.new()
			list.add_child(row)
			var label: Label = Label.new()
			var game_name: String = str(game.get("name", "Experience"))
			var game_id: int = int(game.get("id", 0))
			label.text = "%s  (#%d)" % [game_name, game_id]
			label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			row.add_child(label)
			var play_callback: Callable = Callable(self, "_play_game").bind(game_id, feedback)
			_button(row, "Play", play_callback)

	_button(content, "Back", Callable(self, "_show_home"))


func _play_game(game_id: int, feedback: Label) -> void:
	feedback.text = "Finding a server..."
	var joined: Dictionary = await AltoriaPlatform.join_game(game_id)
	if not bool(joined.get("ok", false)):
		feedback.text = str(joined.get("error", "Matchmaking failed"))
		return

	AltoriaPlatform.user["current_game_id"] = game_id
	if not AltoriaGameNet.connection_failed.is_connected(_on_game_connection_failed):
		AltoriaGameNet.connection_failed.connect(_on_game_connection_failed)
	if not AltoriaGameNet.disconnected.is_connected(_on_game_disconnected):
		AltoriaGameNet.disconnected.connect(_on_game_disconnected)

	feedback.text = "Match found. Connecting with ENet..."
	var match_data_value: Variant = _unwrap_data(joined)
	if not (match_data_value is Dictionary):
		feedback.text = "Matchmaking returned invalid server data."
		return
	var match_data: Dictionary = match_data_value
	var connect_error: Error = AltoriaGameNet.connect_to_match(match_data)
	if connect_error != OK:
		feedback.text = "ENet connect error: %s" % connect_error
		await AltoriaPlatform.leave_game()


func _open_studio() -> void:
	if not AltoriaPlatform.is_authenticated():
		_show_login()
		return
	var packed_scene: PackedScene = load("res://scenes/studio.tscn")
	if packed_scene == null:
		_set_status("Studio scene is missing")
		return
	var studio_instance: Node = packed_scene.instantiate()
	get_tree().root.add_child(studio_instance)
	hide()


func _logout() -> void:
	await AltoriaPlatform.logout()
	_show_home()


func _button(parent: Node, caption: String, callback: Callable) -> void:
	var button: Button = Button.new()
	button.text = caption
	button.pressed.connect(callback)
	parent.add_child(button)


func _on_game_connection_failed(reason: String) -> void:
	AltoriaPlatform.notification_received.emit(reason)
	await AltoriaPlatform.leave_game()


func _on_game_disconnected() -> void:
	await AltoriaPlatform.leave_game()
	var game_world: Node = get_tree().root.get_node_or_null("GameWorld")
	if game_world != null:
		game_world.queue_free()
	show()
	_show_player()


func _on_game_message(message: Dictionary) -> void:
	var message_type: String = str(message.get("type", ""))
	if message_type == "authenticated":
		var game_id: int = int(AltoriaPlatform.user.get("current_game_id", 0))
		var presence_result: Dictionary = await AltoriaPlatform.start_presence("game", game_id)
		if not bool(presence_result.get("ok", false)):
			var error_text: String = str(presence_result.get("error", "Presence request failed"))
			AltoriaPlatform.notification_received.emit("Connected to server, but game presence could not start: " + error_text)

		var packed_scene: PackedScene = load("res://scenes/game_world.tscn")
		if packed_scene == null:
			AltoriaPlatform.notification_received.emit("Could not load the game world scene.")
			return
		var world_instance: Node = packed_scene.instantiate()
		get_tree().root.add_child(world_instance)
		hide()

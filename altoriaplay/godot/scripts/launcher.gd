extends Control

var root: VBoxContainer
var status_label: Label
var content: Control

var _launch_studio_after_login := false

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
	var bg := ColorRect.new()
	bg.color = Color("#111827")
	bg.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(bg)
	root = VBoxContainer.new()
	root.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	root.add_theme_constant_override("margin_left", 28)
	root.add_theme_constant_override("margin_right", 28)
	root.add_theme_constant_override("margin_top", 22)
	root.add_theme_constant_override("margin_bottom", 22)
	add_child(root)
	var header := HBoxContainer.new()
	root.add_child(header)
	var title := Label.new()
	title.text = "ALTORIAPLAY  /  GODOT 4.8"
	title.add_theme_font_size_override("font_size", 24)
	header.add_child(title)
	var spacer := Control.new()
	spacer.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	header.add_child(spacer)
	status_label = Label.new()
	status_label.text = "Offline"
	header.add_child(status_label)
	var sep := HSeparator.new()
	root.add_child(sep)
	content = VBoxContainer.new()
	content.size_flags_vertical = Control.SIZE_EXPAND_FILL
	root.add_child(content)

func _clear_content() -> void:
	for child in content.get_children():
		child.queue_free()

func _show_home() -> void:
	_clear_content()
	status_label.text = "Online" if AltoriaPlatform.is_authenticated() else "Offline"
	var heading := Label.new()
	heading.text = "Welcome to AltoriaPlay"
	heading.add_theme_font_size_override("font_size", 34)
	content.add_child(heading)
	var desc := Label.new()
	desc.text = "Create worlds, publish experiences, and play with friends."
	content.add_child(desc)
	var actions := HBoxContainer.new()
	content.add_child(actions)
	_button(actions, "Full Platform (C#)", _open_csharp_platform)
	if not OS.has_feature("altoriaplay_studio"):
		_button(actions, "Player", _show_player)
	if not OS.has_feature("altoriaplay_player"):
		_button(actions, "Studio", _open_studio)
	if not AltoriaPlatform.is_authenticated():
		_button(actions, "Log in", _show_login)
	else:
		_button(actions, "Log out", _logout)
		var platform_tools := HBoxContainer.new()
		content.add_child(platform_tools)
		_button(platform_tools, "Friends", _show_friends)
		_button(platform_tools, "Friend Requests", _show_friend_requests)
		_button(platform_tools, "Catalog", _show_catalog)
		_button(platform_tools, "Inventory", func(): _show_api_list("Inventory", func(): AltoriaPlatform.get_inventory(int(AltoriaPlatform.user.get("id", 0)))))
		_button(platform_tools, "Wallet", _show_wallet)
		_button(platform_tools, "Avatar", _show_avatar)
		var community_tools := HBoxContainer.new()
		content.add_child(community_tools)
		_button(community_tools, "Groups", func(): _show_api_list("Groups", AltoriaPlatform.get_groups))
		_button(community_tools, "Forums", func(): _show_api_list("Forums", AltoriaPlatform.get_forums))
		_button(community_tools, "Chats", _show_chats)
	var settings := HBoxContainer.new()
	content.add_child(settings)
	var api_edit := LineEdit.new()
	api_edit.placeholder_text = "Backend URL"
	api_edit.text = AltoriaPlatform.api_base
	api_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	settings.add_child(api_edit)
	_button(settings, "Save API URL", func():
		AltoriaPlatform.api_base = api_edit.text.trim_suffix("/")
		AltoriaPlatform.save_settings()
	)

func _show_api_list(title_text: String, request_callable: Callable) -> void:
	_clear_content()
	var heading := Label.new()
	heading.text = title_text
	heading.add_theme_font_size_override("font_size", 28)
	content.add_child(heading)
	var feedback := Label.new()
	content.add_child(feedback)
	var result: Dictionary = await request_callable.call()
	if not result.ok:
		feedback.text = str(result.get("error", "Request failed"))
	else:
		var payload: Variant = result.get("data", {})
		var data: Variant = payload.get("data", payload) if payload is Dictionary else payload
		var rows: Array = data if data is Array else []
		if data is Dictionary:
			for key in ["friends", "requests", "items", "assets", "groups", "forums", "chats", "messages", "inventory"]:
				if data.get(key) is Array:
					rows = data[key]
					break
		for row in rows:
			var line := Label.new()
			line.text = JSON.stringify(row)
			line.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
			content.add_child(line)
		if rows.is_empty():
			feedback.text = JSON.stringify(data)
	_button(content, "Back", _show_home)

func _show_friends() -> void:
	_clear_content()
	var title := Label.new()
	title.text = "Friends & Requests"
	content.add_child(title)
	var user_id := LineEdit.new()
	user_id.placeholder_text = "User ID to add"
	content.add_child(user_id)
	var feedback := Label.new()
	content.add_child(feedback)
	_button(content, "Send Friend Request", func():
		var result: Dictionary = await AltoriaPlatform.send_friend_request(int(user_id.text))
		feedback.text = "Request sent" if result.ok else str(result.error)
	)
	var friends: Dictionary = await AltoriaPlatform.list_friends()
	var payload: Variant = friends.get("data", {})
	var rows: Array = payload.get("data", payload) if payload is Dictionary else []
	for friend in rows:
		var line := Label.new()
		line.text = "%s  ·  presence %s" % [friend.get("username", friend.get("name", "Friend")), friend.get("presence", "?")]
		content.add_child(line)
	_button(content, "Back", _show_home)

func _show_friend_requests() -> void:
	_clear_content()
	var title := Label.new()
	title.text = "Incoming Friend Requests"
	content.add_child(title)
	var feedback := Label.new()
	content.add_child(feedback)
	var result: Dictionary = await AltoriaPlatform.get_friend_requests()
	var payload: Variant = result.get("data", {})
	var rows: Array = payload.get("data", payload) if payload is Dictionary else []
	if not result.ok:
		feedback.text = str(result.error)
	for request_row in rows:
		var row := HBoxContainer.new()
		content.add_child(row)
		var request_id := int(request_row.get("id", 0))
		var label := Label.new()
		label.text = str(request_row.get("from_username", "User"))
		label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		row.add_child(label)
		_button(row, "Accept", func():
			var action: Dictionary = await AltoriaPlatform.accept_friend_request(request_id)
			feedback.text = "Friend request accepted" if action.ok else str(action.error)
			if action.ok: _show_friend_requests()
		)
		_button(row, "Decline", func():
			var action: Dictionary = await AltoriaPlatform.decline_friend_request(request_id)
			feedback.text = "Friend request declined" if action.ok else str(action.error)
			if action.ok: _show_friend_requests()
		)
	_button(content, "Back", _show_home)

func _show_chats() -> void:
	_clear_content()
	var title := Label.new()
	title.text = "Messages"
	content.add_child(title)
	var user_id := LineEdit.new()
	user_id.placeholder_text = "User ID to message"
	content.add_child(user_id)
	var feedback := Label.new()
	content.add_child(feedback)
	_button(content, "Start Direct Message", func():
		var opened: Dictionary = await AltoriaPlatform.open_direct_message(int(user_id.text))
		if not opened.ok:
			feedback.text = str(opened.error)
			return
		var payload: Variant = opened.get("data", {})
		var data: Dictionary = payload.get("data", payload) if payload is Dictionary else {}
		var chat_id := int(data.get("id", data.get("chat_id", 0)))
		if chat_id > 0: _show_chat(chat_id)
		else: feedback.text = "Backend did not return a chat ID"
	)
	var chats: Dictionary = await AltoriaPlatform.get_chats()
	var payload: Variant = chats.get("data", {})
	var data: Variant = payload.get("data", payload) if payload is Dictionary else payload
	var rows: Array = data if data is Array else data.get("chats", []) if data is Dictionary else []
	for chat in rows:
		var row := HBoxContainer.new()
		content.add_child(row)
		var chat_id := int(chat.get("id", 0))
		var label := Label.new()
		label.text = "Chat #%d  ·  %s" % [chat_id, str(chat.get("name", chat.get("kind", "Conversation")))]
		label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		row.add_child(label)
		_button(row, "Open", func(): _show_chat(chat_id))
	_button(content, "Back", _show_home)

func _show_chat(chat_id: int) -> void:
	_clear_content()
	var title := Label.new()
	title.text = "Conversation #%d" % chat_id
	content.add_child(title)
	var transcript := TextEdit.new()
	transcript.editable = false
	transcript.size_flags_vertical = Control.SIZE_EXPAND_FILL
	content.add_child(transcript)
	var result: Dictionary = await AltoriaPlatform.get_chat_messages(chat_id)
	var payload: Variant = result.get("data", {})
	var data: Variant = payload.get("data", payload) if payload is Dictionary else payload
	var messages: Array = data if data is Array else data.get("messages", []) if data is Dictionary else []
	for message in messages:
		transcript.text += "%s: %s\n" % [message.get("username", message.get("sender", "User")), message.get("body", "")]
	if not result.ok:
		transcript.text = str(result.error)
	var composer := LineEdit.new()
	composer.placeholder_text = "Write a message"
	content.add_child(composer)
	var feedback := Label.new()
	content.add_child(feedback)
	_button(content, "Send", func():
		var sent: Dictionary = await AltoriaPlatform.send_chat_message(chat_id, composer.text)
		feedback.text = "Message sent" if sent.ok else str(sent.error)
		if sent.ok: _show_chat(chat_id)
	)
	_button(content, "Back to Chats", _show_chats)

func _show_catalog() -> void:
	_clear_content()
	var title := Label.new()
	title.text = "Catalog"
	content.add_child(title)
	var feedback := Label.new()
	content.add_child(feedback)
	var result: Dictionary = await AltoriaPlatform.get_catalog()
	var payload: Variant = result.get("data", {})
	var data: Variant = payload.get("data", payload) if payload is Dictionary else payload
	var rows: Array = data if data is Array else data.get("items", []) if data is Dictionary else []
	if not result.ok:
		feedback.text = str(result.error)
	for item in rows:
		var row := HBoxContainer.new()
		content.add_child(row)
		var label := Label.new()
		label.text = "%s  ·  %s" % [item.get("name", "Catalog item"), item.get("price", "Price unavailable")]
		label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		row.add_child(label)
		var item_id := int(item.get("id", 0))
		_button(row, "Purchase", func():
			var purchase: Dictionary = await AltoriaPlatform.purchase_catalog_item(item_id)
			feedback.text = "Purchase completed" if purchase.ok else str(purchase.error)
		)
	_button(content, "Back", _show_home)

func _show_avatar() -> void:
	_clear_content()
	var heading := Label.new()
	heading.text = "Avatar & Appearance"
	content.add_child(heading)
	var result: Dictionary = await AltoriaPlatform.get_my_avatar()
	var payload: Variant = result.get("data", {})
	var data: Variant = payload.get("data", payload) if payload is Dictionary else payload
	var details := TextEdit.new()
	details.custom_minimum_size.y = 220
	details.text = JSON.stringify(data, "  ") if result.ok else str(result.error)
	content.add_child(details)
	_button(content, "Save Avatar Changes", func():
		var parsed: Variant = JSON.parse_string(details.text)
		if not parsed is Dictionary:
			return
		var updated: Dictionary = await AltoriaPlatform.update_my_avatar(parsed)
		_set_status("Avatar updated" if updated.ok else str(updated.error))
	)
	_button(content, "Back", _show_home)

func _show_wallet() -> void:
	_clear_content()
	var heading := Label.new()
	heading.text = "Wallet & Economy"
	content.add_child(heading)
	var result: Dictionary = await AltoriaPlatform.get_wallet()
	var label := Label.new()
	label.text = JSON.stringify(result.get("data", result)) if result.ok else str(result.error)
	content.add_child(label)
	var transactions := Button.new()
	transactions.text = "View transactions"
	transactions.pressed.connect(func(): _show_api_list("Transactions", AltoriaPlatform.get_transactions))
	content.add_child(transactions)
	_button(content, "Back", _show_home)

func _show_login() -> void:
	_clear_content()
	var user := LineEdit.new()
	user.placeholder_text = "Username"
	content.add_child(user)
	var password := LineEdit.new()
	password.placeholder_text = "Password"
	password.secret = true
	content.add_child(password)
	var feedback := Label.new()
	content.add_child(feedback)
	_button(content, "Sign in", func():
		var result: Dictionary = await AltoriaPlatform.login(user.text, password.text)
		feedback.text = "Signed in." if result.ok else result.error
		if result.ok:
			if _launch_studio_after_login:
				_launch_studio_after_login = false
				_open_studio()
			else:
				_show_home()
	)
	_button(content, "Back", _show_home)

func _show_player() -> void:
	_clear_content()
	var title := Label.new()
	title.text = "Discover experiences"
	title.add_theme_font_size_override("font_size", 28)
	content.add_child(title)
	var feedback := Label.new()
	content.add_child(feedback)
	var list := VBoxContainer.new()
	content.add_child(list)
	var result: Dictionary = await AltoriaPlatform.get_games()
	if not result.ok:
		feedback.text = result.error
	else:
		var data: Variant = result.data.get("data", result.data)
		var games: Array = data if data is Array else data.get("games", []) if data is Dictionary else []
		for game in games:
			var row := HBoxContainer.new()
			list.add_child(row)
			var label := Label.new()
			label.text = "%s  (#%s)" % [game.get("name", "Experience"), game.get("id", "?")]
			label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			row.add_child(label)
			var id := int(game.get("id", 0))
			_button(row, "Play", func():
				feedback.text = "Finding a server..."
				var joined: Dictionary = await AltoriaPlatform.join_game(id)
				if joined.ok:
					AltoriaPlatform.user["current_game_id"] = id
					if not AltoriaGameNet.connection_failed.is_connected(_on_game_connection_failed):
						AltoriaGameNet.connection_failed.connect(_on_game_connection_failed)
					if not AltoriaGameNet.disconnected.is_connected(_on_game_disconnected):
						AltoriaGameNet.disconnected.connect(_on_game_disconnected)
					feedback.text = "Match found. Connecting with ENet..."
					var match_data: Dictionary = joined.data.get("data", joined.data)
					var err := AltoriaGameNet.connect_to_match(match_data)
					if err != OK:
						feedback.text = "ENet connect error: %s" % err
						await AltoriaPlatform.leave_game()
				else: feedback.text = joined.error
			)
	_button(content, "Back", _show_home)

func _open_studio() -> void:
	if not AltoriaPlatform.is_authenticated():
		_show_login()
		return
	var scene := load("res://scenes/studio.tscn").instantiate()
	get_tree().root.add_child(scene)
	hide()

func _logout() -> void:
	await AltoriaPlatform.logout()
	_show_home()

func _button(parent: Node, caption: String, callback: Callable) -> void:
	var b := Button.new()
	b.text = caption
	b.pressed.connect(callback)
	parent.add_child(b)

func _on_game_connection_failed(reason: String) -> void:
	AltoriaPlatform.notification_received.emit(reason)
	await AltoriaPlatform.leave_game()

func _on_game_disconnected() -> void:
	await AltoriaPlatform.leave_game()
	var world := get_tree().root.get_node_or_null("GameWorld")
	if world:
		world.queue_free()
	show()
	_show_player()

func _on_game_message(message: Dictionary) -> void:
	if str(message.get("type", "")) == "authenticated":
		var game_id := int(AltoriaPlatform.user.get("current_game_id", 0))
		var presence_result: Dictionary = await AltoriaPlatform.start_presence("game", game_id)
		if not presence_result.ok:
			AltoriaPlatform.notification_received.emit("Connected to server, but game presence could not start: " + str(presence_result.error))
		var world := load("res://scenes/game_world.tscn").instantiate()
		get_tree().root.add_child(world)
		hide()

func _open_csharp_platform() -> void:
	var scene := load("res://scenes/platform_hub.tscn")
	if scene == null:
		_set_status("C# platform scene could not be loaded")
		return
	var hub := scene.instantiate()
	get_tree().root.add_child(hub)
	hide()

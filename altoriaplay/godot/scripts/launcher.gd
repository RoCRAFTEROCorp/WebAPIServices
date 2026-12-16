extends Control

var root_box: VBoxContainer
var status_label: Label
var message_label: Label
var username_input: LineEdit
var password_input: LineEdit
var content_box: VBoxContainer
var _busy := false

func _ready() -> void:
	_build_shell()
	if AltoriaPlatform.is_authenticated() and await AltoriaPlatform.restore_login():
		_show_home()
	else:
		_show_login()

func _build_shell() -> void:
	var panel := PanelContainer.new()
	panel.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	add_child(panel)
	var margin := MarginContainer.new()
	margin.add_theme_constant_override("margin_left", 36)
	margin.add_theme_constant_override("margin_right", 36)
	margin.add_theme_constant_override("margin_top", 28)
	margin.add_theme_constant_override("margin_bottom", 28)
	panel.add_child(margin)
	root_box = VBoxContainer.new()
	root_box.add_theme_constant_override("separation", 10)
	margin.add_child(root_box)
	var title := Label.new()
	title.text = "ALTORIAPLAY"
	title.add_theme_font_size_override("font_size", 32)
	root_box.add_child(title)
	status_label = Label.new()
	root_box.add_child(status_label)
	message_label = Label.new()
	root_box.add_child(message_label)
	content_box = VBoxContainer.new()
	content_box.add_theme_constant_override("separation", 8)
	root_box.add_child(content_box)

func _clear_content() -> void:
	for child in content_box.get_children():
		child.queue_free()

func _button(label: String, callback: Callable) -> void:
	var item := Button.new()
	item.text = label
	item.pressed.connect(callback)
	content_box.add_child(item)

func _show_login() -> void:
	_clear_content()
	status_label.text = "Offline · Sign in"
	username_input = LineEdit.new()
	username_input.placeholder_text = "Username or email"
	content_box.add_child(username_input)
	password_input = LineEdit.new()
	password_input.placeholder_text = "Password"
	password_input.secret = true
	content_box.add_child(password_input)
	_button("Log in", _login)
	_add_backend_setting()

func _login() -> void:
	if _busy:
		return
	_busy = true
	message_label.text = "Signing in…"
	var result: Dictionary = await AltoriaPlatform.login(username_input.text.strip_edges(), password_input.text)
	_busy = false
	if result.get("ok", false):
		_show_home()
	else:
		message_label.text = str(result.get("error", "Login failed"))

func _show_home() -> void:
	_clear_content()
	status_label.text = "Online · %s" % str(AltoriaPlatform.user.get("username", "Player"))
	_button("Discover experiences", _show_games)
	_button("Friends", _show_friends)
	_button("Inventory", _show_inventory)
	_button("Catalog", _show_catalog)
	_button("Groups", _show_groups)
	_button("Forums", _show_forums)
	_button("Chats", _show_chats)
	_button("Open Studio", _open_studio)
	_button("Log out", _logout)
	_add_backend_setting()

func _add_backend_setting() -> void:
	var edit := LineEdit.new()
	edit.placeholder_text = "Backend URL"
	edit.text = AltoriaPlatform.api_base
	content_box.add_child(edit)
	var save := Button.new()
	save.text = "Save backend URL"
	save.pressed.connect(func() -> void:
		var value := edit.text.strip_edges().trim_suffix("/")
		if value.begins_with("http://") or value.begins_with("https://"):
			AltoriaPlatform.api_base = value
			AltoriaPlatform.save_settings()
			message_label.text = "Backend URL saved"
		else:
			message_label.text = "Enter a valid HTTP or HTTPS URL"
	)
	content_box.add_child(save)

func _show_result(title: String, result: Dictionary) -> void:
	_clear_content()
	status_label.text = title
	if not result.get("ok", false):
		message_label.text = str(result.get("error", "Request failed"))
		_button("Back", _show_home)
		return
	var data: Variant = result.get("data", {})
	var output := RichTextLabel.new()
	output.fit_content = true
	output.custom_minimum_size.y = 280
	output.text = JSON.stringify(data, "  ")
	content_box.add_child(output)
	_button("Back", _show_home)

func _show_games() -> void:
	message_label.text = "Loading experiences…"
	var result: Dictionary = await AltoriaPlatform.get_games()
	_show_result("Discover experiences", result)

func _show_friends() -> void:
	_show_result("Friends", await AltoriaPlatform.list_friends())
func _show_inventory() -> void:
	_show_result("Inventory", await AltoriaPlatform.get_inventory())
func _show_catalog() -> void:
	_show_result("Catalog", await AltoriaPlatform.get_catalog())
func _show_groups() -> void:
	_show_result("Groups", await AltoriaPlatform.get_groups())
func _show_forums() -> void:
	_show_result("Forums", await AltoriaPlatform.get_forums())
func _show_chats() -> void:
	_show_result("Chats", await AltoriaPlatform.get_chats())

func _open_studio() -> void:
	get_tree().change_scene_to_file("res://scenes/studio.tscn")

func _logout() -> void:
	await AltoriaPlatform.logout()
	message_label.text = "Signed out"
	_show_login()

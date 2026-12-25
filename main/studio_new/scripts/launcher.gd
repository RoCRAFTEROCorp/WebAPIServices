extends Control

var root: VBoxContainer
var status_label: Label
var content: Control

func _ready() -> void:
    if OS.get_cmdline_user_args().has("--server"):
        get_tree().change_scene_to_file("res://scenes/dedicated_server.tscn")
        return
    _build_ui()
    if not AltoriaGameNet.game_message.is_connected(_on_game_message):
        AltoriaGameNet.game_message.connect(_on_game_message)
    if AltoriaPlatform.is_authenticated():
        await AltoriaPlatform.restore_login()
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
    _button(actions, "Player", _show_player)
    _button(actions, "Studio", _open_studio)
    if not AltoriaPlatform.is_authenticated():
        _button(actions, "Log in", _show_login)
    else:
        _button(actions, "Log out", _logout)
    var settings := HBoxContainer.new()
    content.add_child(settings)
    var api_edit := LineEdit.new()
    api_edit.placeholder_text = "Backend URL"
    api_edit.text = AltoriaPlatform.api_base
    api_edit.size_flags_horizontal = Control.SIZE_EXPAND_FILL
    settings.add_child(api_edit)
    _button(settings, "Save API URL", func(): AltoriaPlatform.api_base = api_edit.text.trim_suffix("/"); AltoriaPlatform.save_settings())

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
        if result.ok: _show_home()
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
        var games: Array = data.get("games", []) if data is Dictionary else []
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
                    feedback.text = "Match found. Connecting with ENet..."
                    var match_data: Dictionary = joined.data.get("data", joined.data)
                    var err := AltoriaGameNet.connect_to_match(match_data)
                    if err != OK:
                        feedback.text = "ENet connect error: %s" % err
                        await AltoriaPlatform.leave_game()
                    else:
                        if not AltoriaGameNet.connection_failed.is_connected(_on_game_connection_failed):
                            AltoriaGameNet.connection_failed.connect(_on_game_connection_failed)
                        if not AltoriaGameNet.disconnected.is_connected(_on_game_disconnected):
                            AltoriaGameNet.disconnected.connect(_on_game_disconnected)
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
        var world := load("res://scenes/game_world.tscn").instantiate()
        get_tree().root.add_child(world)
        hide()

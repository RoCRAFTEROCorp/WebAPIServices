extends Control

var body: VBoxContainer
var status_label: Label
var username_edit: LineEdit
var password_edit: LineEdit
var message_label: Label

func _ready() -> void:
    _build_ui()
    if AltoriaPlatform.is_authenticated():
        var restored = await AltoriaPlatform.restore_login()
        if restored:
            _show_home()
            return
    _show_login()

func _build_ui() -> void:
    var panel = PanelContainer.new()
    panel.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
    add_child(panel)
    var margin = MarginContainer.new()
    margin.add_theme_constant_override("margin_left", 32)
    margin.add_theme_constant_override("margin_right", 32)
    margin.add_theme_constant_override("margin_top", 24)
    margin.add_theme_constant_override("margin_bottom", 24)
    panel.add_child(margin)
    body = VBoxContainer.new()
    body.add_theme_constant_override("separation", 12)
    margin.add_child(body)
    var heading = Label.new()
    heading.text = "ALTOPIAPLAY"
    heading.add_theme_font_size_override("font_size", 30)
    body.add_child(heading)
    status_label = Label.new()
    body.add_child(status_label)
    message_label = Label.new()
    body.add_child(message_label)

func _clear_body() -> void:
    for child in body.get_children():
        if child != status_label and child != message_label:
            child.queue_free()

func _show_login() -> void:
    _clear_body()
    status_label.text = "Offline · Sign in"
    username_edit = LineEdit.new()
    username_edit.placeholder_text = "Username or email"
    body.add_child(username_edit)
    password_edit = LineEdit.new()
    password_edit.placeholder_text = "Password"
    password_edit.secret = true
    body.add_child(password_edit)
    var login_button = Button.new()
    login_button.text = "Log in"
    login_button.pressed.connect(_on_login)
    body.add_child(login_button)
    _add_api_setting()

func _on_login() -> void:
    message_label.text = "Signing in..."
    var result = await AltoriaPlatform.login(username_edit.text.strip_edges(), password_edit.text)
    if result.get("ok", false):
        _show_home()
    else:
        message_label.text = str(result.get("error", "Login failed"))

func _show_home() -> void:
    _clear_body()
    status_label.text = "Online · %s" % str(AltoriaPlatform.user.get("username", "Player"))
    _add_button("Play", _show_games)
    _add_button("Open Studio", _open_studio)
    _add_button("Friends", _show_friends)
    _add_button("Log out", _logout)
    _add_api_setting()

func _add_button(caption: String, callback: Callable) -> void:
    var button = Button.new()
    button.text = caption
    button.pressed.connect(callback)
    body.add_child(button)

func _add_api_setting() -> void:
    var edit = LineEdit.new()
    edit.placeholder_text = "Backend URL"
    edit.text = AltoriaPlatform.api_base
    body.add_child(edit)
    var save = Button.new()
    save.text = "Save backend URL"
    save.pressed.connect(func():
        AltoriaPlatform.api_base = edit.text.strip_edges().trim_suffix("/")
        AltoriaPlatform.save_settings()
        message_label.text = "Backend URL saved"
    )
    body.add_child(save)

func _show_games() -> void:
    var result = await AltoriaPlatform.get_games()
    if not result.get("ok", false):
        message_label.text = str(result.get("error", "Could not load games"))
        return
    message_label.text = "Games loaded. Matchmaking UI can be connected to the backend response."

func _show_friends() -> void:
    var result = await AltoriaPlatform.list_friends()
    if not result.get("ok", false):
        message_label.text = str(result.get("error", "Could not load friends"))
        return
    message_label.text = JSON.stringify(result.get("data", {}))

func _open_studio() -> void:
    get_tree().change_scene_to_file("res://scenes/studio.tscn")

func _logout() -> void:
    await AltoriaPlatform.logout()
    _show_login()

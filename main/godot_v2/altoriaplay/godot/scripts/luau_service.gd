extends Node

var runtime: Object
var _extension_resource: Resource

func _ready() -> void:
	var extension_path := "res://extensions/luau_runtime/altoria_luau.gdextension"
	if ResourceLoader.exists(extension_path):
		_extension_resource = load(extension_path)
	if ClassDB.class_exists("AltoriaLuauRuntime"):
		runtime = ClassDB.instantiate("AltoriaLuauRuntime")
	else:
		push_warning("Altoria Luau GDExtension is not built. Script editing remains available; execution is disabled.")

func is_available() -> bool:
	return runtime != null

func compile(source: String) -> PackedByteArray:
	if runtime == null:
		return PackedByteArray()
	return runtime.call("compile", source)

func execute(source: String) -> Dictionary:
	if runtime == null:
		return {"ok": false, "error": "Build extensions/luau_runtime before running Luau scripts"}
	return runtime.call("execute", source)

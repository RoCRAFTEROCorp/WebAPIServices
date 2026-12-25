extends SceneTree

const Codec = preload("res://autoload/format_codec.gd")

func _initialize() -> void:
	var document := {
		"name": "Codec Smoke Test",
		"description": "Round-trip test",
		"engine_version": "Godot 4.8",
		"instances": [{
			"id": "root_part",
			"parent_id": "",
			"class": "Part",
			"name": "Part",
			"transform": [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 2.0, 0.0, 1.0],
			"properties": {}
		}],
		"assets": []
	}
	var tail := PackedByteArray([0, 1, 2, 255, 65, 80, 70])
	var atpf := Codec.encode_atpf(document, tail)
	assert(not atpf.is_empty(), "ATPF encode failed")
	var decoded_place := Codec.decode_atpf(atpf)
	assert(decoded_place.ok, "ATPF decode failed: %s" % decoded_place.get("error", ""))
	assert(decoded_place.binary_tail == tail, "ATPF binary tail was not preserved")
	var atpm := Codec.encode_atpm(document)
	assert(Codec.decode_atpm(atpm).ok, "ATPM round-trip failed")
	var atml := Codec.encode_atml(document)
	assert(Codec.decode_atml(atml).ok, "ATML round-trip failed")
	var atxm := Codec.encode_atxm(document)
	assert(Codec.decode_atxm(atxm).ok, "ATXM round-trip failed")
	var cyclic := document.duplicate(true)
	cyclic.instances[0].parent_id = "root_part"
	assert(not Codec.validate_document(cyclic).ok, "Parent cycle was not rejected")
	print("AltoriaPlay Godot format codec smoke tests passed (ATPF/ATPM/ATML/ATXM + binary tail + cycle validation).")
	quit(0)

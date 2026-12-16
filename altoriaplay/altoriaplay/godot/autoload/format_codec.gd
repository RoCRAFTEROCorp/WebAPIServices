extends RefCounted

# Byte-compatible with altoriaplay/internal/formats/atpf.go (format version 1).
const VERSION := 1
const MAX_PLACE_BYTES := 200 * 1024 * 1024
const MAX_ASSET_BYTES := 50 * 1024 * 1024

static func _pack_container(magic: String, document: Dictionary, binary_tail: PackedByteArray = PackedByteArray(), limit: int = MAX_ASSET_BYTES) -> PackedByteArray:
	var json_bytes := JSON.stringify(document).to_utf8_buffer()
	if json_bytes.size() + binary_tail.size() + 12 > limit:
		push_error("Altoria format payload exceeds size limit")
		return PackedByteArray()
	var stream := StreamPeerBuffer.new()
	stream.big_endian = false
	stream.put_data(magic.to_utf8_buffer())
	stream.put_u32(VERSION)
	stream.put_u32(json_bytes.size())
	stream.put_data(json_bytes)
	stream.put_data(binary_tail)
	return stream.data_array

static func _encode_checked(magic: String, document: Dictionary, tail: PackedByteArray = PackedByteArray(), limit: int = MAX_ASSET_BYTES) -> PackedByteArray:
	var validation := validate_document(document, magic)
	if not bool(validation.get("ok", false)):
		push_error(str(validation.get("error", "Document validation failed")))
		return PackedByteArray()
	return _pack_container(magic, document, tail, limit)

static func encode_atpf(document: Dictionary, binary_tail: PackedByteArray = PackedByteArray()) -> PackedByteArray:
	return _encode_checked("ATPF", document, binary_tail, MAX_PLACE_BYTES)

static func encode_atpm(document: Dictionary) -> PackedByteArray:
	return _encode_checked("ATPM", document)

static func encode_atml(document: Dictionary) -> PackedByteArray:
	return _encode_checked("ATML", document)

static func _unpack_container(raw: PackedByteArray, expected_magic: String, limit: int, allow_tail: bool) -> Dictionary:
	if raw.size() < 12 or raw.size() > limit:
		return {"ok": false, "error": "Invalid file size"}
	if raw.slice(0, 4).get_string_from_utf8() != expected_magic:
		return {"ok": false, "error": "Invalid %s signature" % expected_magic}
	var stream := StreamPeerBuffer.new()
	stream.big_endian = false
	stream.data_array = raw
	stream.seek(4)
	var version := stream.get_u32()
	var payload_size := int(stream.get_u32())
	if version != VERSION:
		return {"ok": false, "error": "Unsupported %s version %d" % [expected_magic, version]}
	if payload_size < 2 or payload_size > raw.size() - 12 or (not allow_tail and payload_size != raw.size() - 12):
		return {"ok": false, "error": "Invalid %s payload length" % expected_magic}
	var payload := raw.slice(12, 12 + payload_size)
	var parsed: Variant = JSON.parse_string(payload.get_string_from_utf8())
	if not (parsed is Dictionary):
		return {"ok": false, "error": "Document JSON must be an object"}
	var tail := raw.slice(12 + payload_size)
	var validation := validate_document(parsed, expected_magic)
	if not bool(validation.get("ok", false)):
		return validation
	return {"ok": true, "document": parsed, "binary_tail": tail, "version": version}

static func decode_atpf(raw: PackedByteArray) -> Dictionary:
	return _unpack_container(raw, "ATPF", MAX_PLACE_BYTES, true)

static func decode_atpm(raw: PackedByteArray) -> Dictionary:
	return _unpack_container(raw, "ATPM", MAX_ASSET_BYTES, false)

static func decode_atml(raw: PackedByteArray) -> Dictionary:
	return _unpack_container(raw, "ATML", MAX_ASSET_BYTES, false)

static func encode_atxm(document: Dictionary) -> PackedByteArray:
	var validation := validate_document(document, "ATXM")
	if not bool(validation.get("ok", false)):
		push_error(str(validation.get("error", "Document validation failed")))
		return PackedByteArray()
	var payload := Marshalls.raw_to_base64(JSON.stringify(document).to_utf8_buffer())
	var xml := "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<altoria format=\"atxm\" version=\"1\"><payload>%s</payload></altoria>" % payload
	var bytes := xml.to_utf8_buffer()
	if bytes.size() > MAX_ASSET_BYTES:
		return PackedByteArray()
	return bytes

static func decode_atxm(raw: PackedByteArray) -> Dictionary:
	if raw.is_empty() or raw.size() > MAX_ASSET_BYTES:
		return {"ok": false, "error": "ATXM is empty or too large"}
	var parser := XMLParser.new()
	var err := parser.open_buffer(raw)
	if err != OK:
		return {"ok": false, "error": "Malformed ATXM XML"}
	var format_name := ""
	var version := 0
	var payload := ""
	while parser.read() == OK:
		if parser.get_node_type() == XMLParser.NODE_ELEMENT and parser.get_node_name() == "altoria":
			format_name = parser.get_named_attribute_value("format")
			version = int(parser.get_named_attribute_value("version"))
		elif parser.get_node_type() == XMLParser.NODE_ELEMENT and parser.get_node_name() == "payload":
			if parser.read() == OK and parser.get_node_type() == XMLParser.NODE_TEXT:
				payload = parser.get_node_data().strip_edges()
	if format_name != "atxm" or version != VERSION or payload.is_empty():
		return {"ok": false, "error": "Invalid ATXM envelope"}
	var decoded := Marshalls.base64_to_raw(payload)
	var parsed: Variant = JSON.parse_string(decoded.get_string_from_utf8())
	if not (parsed is Dictionary):
		return {"ok": false, "error": "Invalid ATXM JSON payload"}
	var validation := validate_document(parsed, "ATXM")
	if not bool(validation.get("ok", false)):
		return validation
	return {"ok": true, "document": parsed, "binary_tail": PackedByteArray(), "version": version}

static func validate_document(document: Dictionary, format_name: String = "Altoria") -> Dictionary:
	var name := str(document.get("name", "")).strip_edges()
	if name.is_empty() or name.length() > 128:
		return {"ok": false, "error": "%s document name must contain 1-128 characters" % format_name}
	if str(document.get("engine_version", "")).length() > 128:
		return {"ok": false, "error": "engine_version exceeds 128 characters"}
	var instances: Variant = document.get("instances", [])
	if not (instances is Array) or instances.size() > 100000:
		return {"ok": false, "error": "Invalid or excessive instance list"}
	var asset_list: Variant = document.get("assets", [])
	if not (asset_list is Array) or asset_list.size() > 10000:
		return {"ok": false, "error": "Invalid or excessive asset list"}
	var ids := {}
	var parents := {}
	for index in instances.size():
		var instance: Variant = instances[index]
		if not (instance is Dictionary):
			return {"ok": false, "error": "Instance %d must be an object" % index}
		var class_type := str(instance.get("class", instance.get("class_name", ""))).strip_edges()
		var instance_name := str(instance.get("name", "")).strip_edges()
		if class_type.is_empty() or instance_name.is_empty() or class_type.length() > 128 or instance_name.length() > 128:
			return {"ok": false, "error": "Instance %d needs a class and name" % index}
		var transform: Variant = instance.get("transform", [])
		if not (transform is Array) or transform.size() != 16:
			return {"ok": false, "error": "Instance %d transform must contain 16 numbers" % index}
		for value in transform:
			if not (value is int or value is float) or is_nan(float(value)) or is_inf(float(value)):
				return {"ok": false, "error": "Instance %d transform contains invalid numbers" % index}
		var instance_id := str(instance.get("id", ""))
		var parent_id := str(instance.get("parent_id", ""))
		if instance_id.length() > 128 or parent_id.length() > 128:
			return {"ok": false, "error": "Instance %d identifier exceeds 128 characters" % index}
		if not instance_id.is_empty():
			if ids.has(instance_id):
				return {"ok": false, "error": "Duplicate instance id: %s" % instance_id}
			ids[instance_id] = true
			parents[instance_id] = parent_id
	for index in instances.size():
		var parent_id := str(instances[index].get("parent_id", ""))
		if not parent_id.is_empty() and not ids.has(parent_id):
			return {"ok": false, "error": "Instance %d references missing parent %s" % [index, parent_id]}
	var state := {}
	for instance_id in ids.keys():
		var current_id := str(instance_id)
		var path: Array[String] = []
		while not current_id.is_empty():
			var mark := int(state.get(current_id, 0))
			if mark == 1:
				return {"ok": false, "error": "Document contains a parent cycle"}
			if mark == 2:
				break
			state[current_id] = 1
			path.append(current_id)
			current_id = str(parents.get(current_id, ""))
		for visited_id in path:
			state[visited_id] = 2
	return {"ok": true}

static func detect_and_decode(raw: PackedByteArray) -> Dictionary:
	if raw.size() >= 4:
		match raw.slice(0, 4).get_string_from_utf8():
			"ATPF": return decode_atpf(raw)
			"ATPM": return decode_atpm(raw)
			"ATML": return decode_atml(raw)
	if raw.get_string_from_utf8().strip_edges().begins_with("<"):
		return decode_atxm(raw)
	return {"ok": false, "error": "Unknown Altoria document format"}

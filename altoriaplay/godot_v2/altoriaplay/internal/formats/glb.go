package formats

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
	"io"
)

const (
	glbMagic     uint32 = 0x46546c67
	glbJSONChunk uint32 = 0x4e4f534a
	glbBINChunk  uint32 = 0x004e4942
)

// ValidateGLB validates the GLB 2.0 container and the cross-references that
// commonly caused corrupt models to reach the catalog. It deliberately keeps
// resource limits bounded: accepting more legal glTF structures must not make
// uploads an unbounded CPU or memory workload.
func ValidateGLB(raw []byte) error {
	if len(raw) < 20 || len(raw) > MaxAssetBytes {
		return errors.New("GLB is truncated or exceeds the asset size limit")
	}
	if binary.LittleEndian.Uint32(raw[0:4]) != glbMagic {
		return errors.New("GLB magic header is invalid")
	}
	if binary.LittleEndian.Uint32(raw[4:8]) != 2 {
		return errors.New("only GLB version 2 is supported")
	}
	if uint64(binary.LittleEndian.Uint32(raw[8:12])) != uint64(len(raw)) {
		return errors.New("GLB declared length does not match uploaded bytes")
	}

	var jsonChunk, binChunk []byte
	seenJSON, seenBIN := false, false
	for offset := 12; offset < len(raw); {
		if len(raw)-offset < 8 {
			return errors.New("GLB chunk header is truncated")
		}
		chunkLength := uint64(binary.LittleEndian.Uint32(raw[offset : offset+4]))
		chunkType := binary.LittleEndian.Uint32(raw[offset+4 : offset+8])
		offset += 8
		if chunkLength%4 != 0 || chunkLength > uint64(len(raw)-offset) {
			return errors.New("GLB chunk length or alignment is invalid")
		}
		chunk := raw[offset : offset+int(chunkLength)]
		switch chunkType {
		case glbJSONChunk:
			if seenJSON || offset != 20 {
				return errors.New("GLB must contain exactly one leading JSON chunk")
			}
			jsonChunk, seenJSON = chunk, true
		case glbBINChunk:
			if !seenJSON || seenBIN {
				return errors.New("GLB BIN chunk is duplicated or precedes JSON")
			}
			binChunk, seenBIN = chunk, true
		default:
			// glTF 2.0 permits extension-defined chunks. Unknown chunks are
			// retained in the original file and safely skipped by this validator.
		}
		offset += int(chunkLength)
	}
	if !seenJSON {
		return errors.New("GLB JSON chunk is missing")
	}

	jsonChunk = bytes.TrimRight(jsonChunk, " \t\r\n\x00")
	if err := validateGLBJSON(jsonChunk); err != nil {
		return fmt.Errorf("GLB JSON structure is invalid: %w", err)
	}
	var doc glbDocument
	if err := json.Unmarshal(jsonChunk, &doc); err != nil {
		return fmt.Errorf("GLB JSON chunk is invalid: %w", err)
	}
	if doc.Asset.Version != "2.0" {
		return errors.New("GLB asset.version must be 2.0")
	}
	if doc.Asset.MinVersion != "" && doc.Asset.MinVersion != "2.0" {
		return errors.New("GLB asset.minVersion is not supported")
	}
	if len(doc.Buffers) > 1 {
		return errors.New("GLB must use a single embedded binary buffer")
	}
	var bufferLength uint64
	if len(doc.Buffers) == 1 {
		if doc.Buffers[0].URI != nil {
			return errors.New("GLB buffer must be embedded, not referenced by URI")
		}
		bufferLength = doc.Buffers[0].ByteLength
		if bufferLength == 0 || bufferLength > uint64(len(binChunk)) || uint64(len(binChunk))-bufferLength > 3 {
			return errors.New("GLB binary chunk length does not match buffers[0].byteLength")
		}
	} else if len(binChunk) != 0 {
		return errors.New("GLB contains a BIN chunk but no buffer declaration")
	}

	for i, view := range doc.BufferViews {
		if view.Buffer == nil || *view.Buffer < 0 || *view.Buffer >= len(doc.Buffers) || view.ByteLength == 0 {
			return fmt.Errorf("GLB bufferView %d has an invalid buffer or byteLength", i)
		}
		if view.ByteOffset > bufferLength || view.ByteLength > bufferLength-view.ByteOffset {
			return fmt.Errorf("GLB bufferView %d exceeds its buffer", i)
		}
		if view.ByteStride != 0 && (view.ByteStride < 4 || view.ByteStride > 252 || view.ByteStride%4 != 0) {
			return fmt.Errorf("GLB bufferView %d has an invalid byteStride", i)
		}
	}
	for i, accessor := range doc.Accessors {
		if accessor.Count == 0 || accessor.ComponentType == 0 || accessor.Type == "" {
			return fmt.Errorf("GLB accessor %d is missing required layout fields", i)
		}
		componentSize, ok := glbComponentSize(accessor.ComponentType)
		if !ok {
			return fmt.Errorf("GLB accessor %d has an unsupported componentType", i)
		}
		components, ok := glbTypeComponents(accessor.Type)
		if !ok {
			return fmt.Errorf("GLB accessor %d has an unsupported type", i)
		}
		if accessor.BufferView == nil && accessor.Sparse == nil {
			return fmt.Errorf("GLB accessor %d has neither a bufferView nor sparse data", i)
		}
		if accessor.BufferView != nil {
			viewIndex := *accessor.BufferView
			if viewIndex < 0 || viewIndex >= len(doc.BufferViews) {
				return fmt.Errorf("GLB accessor %d references a missing bufferView", i)
			}
			view := doc.BufferViews[viewIndex]
			stride := uint64(view.ByteStride)
			elementSize := uint64(componentSize * components)
			if stride == 0 {
				stride = elementSize
			}
			if stride < elementSize || accessor.ByteOffset > view.ByteLength || accessor.ByteOffset%uint64(componentSize) != 0 {
				return fmt.Errorf("GLB accessor %d has an invalid stride or offset", i)
			}
			if accessor.Count > uint64(MaxAssetBytes)/elementSize {
				return fmt.Errorf("GLB accessor %d exceeds the supported element count", i)
			}
			needed := (accessor.Count-1)*stride + elementSize
			if needed > view.ByteLength-accessor.ByteOffset {
				return fmt.Errorf("GLB accessor %d exceeds its bufferView", i)
			}
		}
		if accessor.Sparse != nil {
			if accessor.Sparse.Count == 0 || accessor.Sparse.Count > accessor.Count {
				return fmt.Errorf("GLB accessor %d has an invalid sparse count", i)
			}
			if accessor.Sparse.Indices.BufferView < 0 || accessor.Sparse.Indices.BufferView >= len(doc.BufferViews) ||
				accessor.Sparse.Values.BufferView < 0 || accessor.Sparse.Values.BufferView >= len(doc.BufferViews) {
				return fmt.Errorf("GLB accessor %d sparse data references a missing bufferView", i)
			}
			if accessor.Sparse.Indices.ComponentType != 5121 && accessor.Sparse.Indices.ComponentType != 5123 && accessor.Sparse.Indices.ComponentType != 5125 {
				return fmt.Errorf("GLB accessor %d sparse indices use an invalid componentType", i)
			}
		}
	}
	for i, mesh := range doc.Meshes {
		if len(mesh.Primitives) == 0 {
			return fmt.Errorf("GLB mesh %d has no primitives", i)
		}
		for j, primitive := range mesh.Primitives {
			if len(primitive.Attributes) == 0 {
				return fmt.Errorf("GLB mesh %d primitive %d has no attributes", i, j)
			}
			for semantic, index := range primitive.Attributes {
				if index < 0 || index >= len(doc.Accessors) {
					return fmt.Errorf("GLB mesh %d primitive %d attribute %s references a missing accessor", i, j, semantic)
				}
			}
			if primitive.Indices != nil && (*primitive.Indices < 0 || *primitive.Indices >= len(doc.Accessors)) {
				return fmt.Errorf("GLB mesh %d primitive %d references a missing indices accessor", i, j)
			}
			if primitive.Material != nil && (*primitive.Material < 0 || *primitive.Material >= len(doc.Materials)) {
				return fmt.Errorf("GLB mesh %d primitive %d references a missing material", i, j)
			}
			if primitive.Mode != nil && (*primitive.Mode < 0 || *primitive.Mode > 6) {
				return fmt.Errorf("GLB mesh %d primitive %d has an invalid mode", i, j)
			}
		}
	}
	for i, node := range doc.Nodes {
		if node.Mesh != nil && (*node.Mesh < 0 || *node.Mesh >= len(doc.Meshes)) {
			return fmt.Errorf("GLB node %d references a missing mesh", i)
		}
		for _, child := range node.Children {
			if child < 0 || child >= len(doc.Nodes) || child == i {
				return fmt.Errorf("GLB node %d has an invalid child", i)
			}
		}
	}
	// A glTF node may have at most one parent and the scene graph must be
	// acyclic. Use an iterative walk to avoid recursion on hostile input.
	parents := make([]int, len(doc.Nodes))
	for _, node := range doc.Nodes {
		for _, child := range node.Children {
			parents[child]++
			if parents[child] > 1 {
				return fmt.Errorf("GLB node %d has more than one parent", child)
			}
		}
	}
	state := make([]uint8, len(doc.Nodes))
	for start := range doc.Nodes {
		if state[start] == 2 {
			continue
		}
		stack := []struct{ node, child int }{{node: start}}
		for len(stack) > 0 {
			top := &stack[len(stack)-1]
			if state[top.node] == 0 {
				state[top.node] = 1
			}
			children := doc.Nodes[top.node].Children
			if top.child >= len(children) {
				state[top.node] = 2
				stack = stack[:len(stack)-1]
				continue
			}
			child := children[top.child]
			top.child++
			if state[child] == 1 {
				return errors.New("GLB node hierarchy contains a cycle")
			}
			if state[child] == 0 {
				stack = append(stack, struct{ node, child int }{node: child})
			}
		}
	}
	for i, scene := range doc.Scenes {
		for _, node := range scene.Nodes {
			if node < 0 || node >= len(doc.Nodes) {
				return fmt.Errorf("GLB scene %d references a missing node", i)
			}
		}
	}
	if doc.Scene != nil && (*doc.Scene < 0 || *doc.Scene >= len(doc.Scenes)) {
		return errors.New("GLB default scene references a missing scene")
	}
	return nil
}

// validateGLBJSON enforces a shallow nesting limit and rejects duplicate
// object keys. encoding/json otherwise accepts duplicate keys, which can make
// different platform parsers interpret the same uploaded asset differently.
func validateGLBJSON(raw []byte) error {
	decoder := json.NewDecoder(bytes.NewReader(raw))
	if err := scanGLBJSONValue(decoder, 0); err != nil {
		return err
	}
	if _, err := decoder.Token(); err != io.EOF {
		if err == nil {
			return errors.New("unexpected trailing JSON value")
		}
		return err
	}
	return nil
}

func scanGLBJSONValue(decoder *json.Decoder, depth int) error {
	if depth > 96 {
		return errors.New("JSON nesting exceeds 96 levels")
	}
	token, err := decoder.Token()
	if err != nil {
		return err
	}
	delimiter, ok := token.(json.Delim)
	if !ok {
		return nil
	}
	switch delimiter {
	case '{':
		keys := make(map[string]struct{})
		for decoder.More() {
			keyToken, err := decoder.Token()
			if err != nil {
				return err
			}
			key, ok := keyToken.(string)
			if !ok {
				return errors.New("object key is not a string")
			}
			if _, exists := keys[key]; exists {
				return fmt.Errorf("duplicate object key %q", key)
			}
			keys[key] = struct{}{}
			if err := scanGLBJSONValue(decoder, depth+1); err != nil {
				return err
			}
		}
		end, err := decoder.Token()
		if err != nil {
			return err
		}
		if end != json.Delim('}') {
			return errors.New("unterminated JSON object")
		}
	case '[':
		for decoder.More() {
			if err := scanGLBJSONValue(decoder, depth+1); err != nil {
				return err
			}
		}
		end, err := decoder.Token()
		if err != nil {
			return err
		}
		if end != json.Delim(']') {
			return errors.New("unterminated JSON array")
		}
	default:
		return errors.New("unexpected JSON delimiter")
	}
	return nil
}

type glbDocument struct {
	Asset struct {
		Version    string `json:"version"`
		MinVersion string `json:"minVersion"`
	} `json:"asset"`
	Buffers []struct {
		ByteLength uint64  `json:"byteLength"`
		URI        *string `json:"uri"`
	} `json:"buffers"`
	BufferViews []struct {
		Buffer     *int   `json:"buffer"`
		ByteOffset uint64 `json:"byteOffset"`
		ByteLength uint64 `json:"byteLength"`
		ByteStride uint32 `json:"byteStride"`
	} `json:"bufferViews"`
	Accessors []struct {
		BufferView    *int   `json:"bufferView"`
		ByteOffset    uint64 `json:"byteOffset"`
		ComponentType int    `json:"componentType"`
		Count         uint64 `json:"count"`
		Type          string `json:"type"`
		Sparse        *struct {
			Count   uint64 `json:"count"`
			Indices struct {
				BufferView    int `json:"bufferView"`
				ComponentType int `json:"componentType"`
			} `json:"indices"`
			Values struct {
				BufferView int `json:"bufferView"`
			} `json:"values"`
		} `json:"sparse"`
	} `json:"accessors"`
	Meshes []struct {
		Primitives []struct {
			Attributes map[string]int `json:"attributes"`
			Indices    *int           `json:"indices"`
			Material   *int           `json:"material"`
			Mode       *int           `json:"mode"`
		} `json:"primitives"`
	} `json:"meshes"`
	Materials []json.RawMessage `json:"materials"`
	Nodes     []struct {
		Mesh     *int  `json:"mesh"`
		Children []int `json:"children"`
	} `json:"nodes"`
	Scenes []struct {
		Nodes []int `json:"nodes"`
	} `json:"scenes"`
	Scene *int `json:"scene"`
}

func glbComponentSize(componentType int) (int, bool) {
	switch componentType {
	case 5120, 5121:
		return 1, true
	case 5122, 5123:
		return 2, true
	case 5125, 5126:
		return 4, true
	default:
		return 0, false
	}
}
func glbTypeComponents(kind string) (int, bool) {
	switch kind {
	case "SCALAR":
		return 1, true
	case "VEC2":
		return 2, true
	case "VEC3":
		return 3, true
	case "VEC4", "MAT2":
		return 4, true
	case "MAT3":
		return 9, true
	case "MAT4":
		return 16, true
	default:
		return 0, false
	}
}

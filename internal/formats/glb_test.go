package formats

import (
	"encoding/base64"
	"encoding/binary"
	"testing"
)

func testGLBBytes() []byte {
	jsonChunk := []byte(`{"asset":{"version":"2.0"},"buffers":[{"byteLength":4}]}`)
	for len(jsonChunk)%4 != 0 {
		jsonChunk = append(jsonChunk, ' ')
	}
	binChunk := []byte{1, 2, 3, 4}
	total := 12 + 8 + len(jsonChunk) + 8 + len(binChunk)
	out := make([]byte, 12, total)
	binary.LittleEndian.PutUint32(out[0:4], glbMagic)
	binary.LittleEndian.PutUint32(out[4:8], 2)
	binary.LittleEndian.PutUint32(out[8:12], uint32(total))
	chunkHeader := make([]byte, 8)
	binary.LittleEndian.PutUint32(chunkHeader[0:4], uint32(len(jsonChunk)))
	binary.LittleEndian.PutUint32(chunkHeader[4:8], glbJSONChunk)
	out = append(out, chunkHeader...)
	out = append(out, jsonChunk...)
	binary.LittleEndian.PutUint32(chunkHeader[0:4], uint32(len(binChunk)))
	binary.LittleEndian.PutUint32(chunkHeader[4:8], glbBINChunk)
	out = append(out, chunkHeader...)
	out = append(out, binChunk...)
	return out
}

func TestValidateGLB2Container(t *testing.T) {
	raw := testGLBBytes()
	if err := ValidateGLB(raw); err != nil {
		t.Fatalf("valid GLB rejected: %v", err)
	}
	if _, err := ValidateAsset("meshpart", base64.StdEncoding.EncodeToString(raw)); err != nil {
		t.Fatalf("catalog MeshPart GLB rejected: %v", err)
	}
	if _, err := ValidateAsset("glb", base64.StdEncoding.EncodeToString(raw)); err != nil {
		t.Fatalf("GLB asset rejected: %v", err)
	}
}

func TestValidateGLBRejectsBadLengthAndVersion(t *testing.T) {
	raw := testGLBBytes()
	brokenLength := append([]byte(nil), raw...)
	binary.LittleEndian.PutUint32(brokenLength[8:12], uint32(len(raw)-4))
	if err := ValidateGLB(brokenLength); err == nil {
		t.Fatal("GLB with a mismatched declared length was accepted")
	}
	badVersion := append([]byte(nil), raw...)
	binary.LittleEndian.PutUint32(badVersion[4:8], 1)
	if err := ValidateGLB(badVersion); err == nil {
		t.Fatal("GLB 1.0 container was accepted")
	}
}

func buildGLBForJSON(t *testing.T, jsonText string, binaryChunk []byte) []byte {
	t.Helper()
	jsonChunk := []byte(jsonText)
	for len(jsonChunk)%4 != 0 {
		jsonChunk = append(jsonChunk, ' ')
	}
	for len(binaryChunk)%4 != 0 {
		binaryChunk = append(binaryChunk, 0)
	}
	total := 12 + 8 + len(jsonChunk)
	if binaryChunk != nil {
		total += 8 + len(binaryChunk)
	}
	out := make([]byte, 12, total)
	binary.LittleEndian.PutUint32(out[0:4], glbMagic)
	binary.LittleEndian.PutUint32(out[4:8], 2)
	binary.LittleEndian.PutUint32(out[8:12], uint32(total))
	header := make([]byte, 8)
	binary.LittleEndian.PutUint32(header[0:4], uint32(len(jsonChunk)))
	binary.LittleEndian.PutUint32(header[4:8], glbJSONChunk)
	out = append(out, header...)
	out = append(out, jsonChunk...)
	if binaryChunk != nil {
		binary.LittleEndian.PutUint32(header[0:4], uint32(len(binaryChunk)))
		binary.LittleEndian.PutUint32(header[4:8], glbBINChunk)
		out = append(out, header...)
		out = append(out, binaryChunk...)
	}
	return out
}

func TestValidateGLBChecksMeshAccessorAndNodeReferences(t *testing.T) {
	valid := `{"asset":{"version":"2.0"},"buffers":[{"byteLength":36}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0}`
	if err := ValidateGLB(buildGLBForJSON(t, valid, make([]byte, 36))); err != nil {
		t.Fatalf("valid mesh GLB rejected: %v", err)
	}
	badAccessor := `{"asset":{"version":"2.0"},"buffers":[{"byteLength":12}],"bufferViews":[{"buffer":0,"byteLength":12}],"accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3"}]}`
	if err := ValidateGLB(buildGLBForJSON(t, badAccessor, make([]byte, 12))); err == nil {
		t.Fatal("GLB accessor extending beyond its bufferView was accepted")
	}
	badNode := `{"asset":{"version":"2.0"},"nodes":[{"children":[1]},{"children":[0]}]}`
	if err := ValidateGLB(buildGLBForJSON(t, badNode, nil)); err == nil {
		t.Fatal("cyclic GLB node hierarchy was accepted")
	}
}

func TestValidateGLBRejectsDuplicateJSONKeys(t *testing.T) {
	duplicate := `{"asset":{"version":"2.0","version":"1.0"}}`
	if err := ValidateGLB(buildGLBForJSON(t, duplicate, nil)); err == nil {
		t.Fatal("GLB with duplicate JSON keys was accepted")
	}
}

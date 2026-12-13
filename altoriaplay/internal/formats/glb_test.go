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

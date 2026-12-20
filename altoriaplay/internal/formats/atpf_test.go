package formats

import (
	"bytes"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"strings"
	"testing"
)

func TestATPFEncodeDecodeRoundTrip(t *testing.T) {
	doc := &ATDocument{Name: "test place", EngineVersion: "1.0", Instances: []Instance{{
		Class: "Part", Name: "Spawn",
		Transform: []float64{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
	}}}
	raw, err := EncodeATPF(doc, []byte("asset-tail"))
	if err != nil {
		t.Fatalf("EncodeATPF: %v", err)
	}
	if err := ValidateATPF(raw); err != nil {
		t.Fatalf("ValidateATPF: %v", err)
	}
	got, tail, err := DecodeATPF(raw)
	if err != nil {
		t.Fatalf("DecodeATPF: %v", err)
	}
	if got.Name != doc.Name || len(got.Instances) != 1 || string(tail) != "asset-tail" {
		t.Fatalf("unexpected decoded data: %#v tail=%q", got, tail)
	}
}

func TestATPFRejectsUnsupportedVersion(t *testing.T) {
	raw, err := EncodeATPF(&ATDocument{Name: "test", Instances: []Instance{}}, nil)
	if err != nil {
		t.Fatal(err)
	}
	binary.LittleEndian.PutUint32(raw[4:8], 99)
	if err := ValidateATPF(raw); err == nil || !strings.Contains(err.Error(), "unsupported ATPF version") {
		t.Fatalf("expected unsupported version error, got %v", err)
	}
}

func TestDecodeATPMRejectsUnsupportedVersion(t *testing.T) {
	raw, err := EncodeATPM(&ATDocument{Name: "asset", Instances: []Instance{}})
	if err != nil {
		t.Fatal(err)
	}
	binary.LittleEndian.PutUint32(raw[4:8], 2)
	if _, err := DecodeATPM(raw); err == nil {
		t.Fatal("expected unsupported version error")
	}
}

func TestDecodeATPFRejectsTruncatedLength(t *testing.T) {
	raw := []byte{'A', 'T', 'P', 'F', 1, 0, 0, 0, 255, 255, 255, 127}
	if _, _, err := DecodeATPF(raw); err == nil {
		t.Fatal("expected truncated length error")
	}
}

func TestValidateATPFRejectsInvalidInstanceTransform(t *testing.T) {
	doc := &ATDocument{Name: "place", Instances: []Instance{{Class: "Part", Name: "Spawn", Transform: []float64{1, 2}}}}
	raw, err := EncodeATPF(doc, nil)
	if err != nil {
		t.Fatal(err)
	}
	if err := ValidateATPF(raw); err == nil {
		t.Fatal("expected invalid transform to be rejected")
	}
}

func TestDecodeATPMRejectsTrailingBytes(t *testing.T) {
	raw, err := EncodeATPM(&ATDocument{Name: "asset", Instances: []Instance{}})
	if err != nil {
		t.Fatal(err)
	}
	raw = append(raw, 0)
	if _, err := DecodeATPM(raw); err == nil {
		t.Fatal("expected trailing ATPM bytes to be rejected")
	}
}

func TestATPMAndATXMRoundTrip(t *testing.T) {
	doc := &ATDocument{Name: "asset", EngineVersion: "1.0", Instances: []Instance{{
		Class: "MeshPart", Name: "Cube",
		Transform:  []float64{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
		Properties: map[string]any{"material": "metal"},
	}}}
	atpm, err := EncodeATPM(doc)
	if err != nil {
		t.Fatal(err)
	}
	got, err := DecodeATPM(atpm)
	if err != nil {
		t.Fatal(err)
	}
	if got.Name != "asset" || len(got.Instances) != 1 {
		t.Fatalf("unexpected ATPM decode: %#v", got)
	}
	atxm, err := EncodeATXM(doc)
	if err != nil {
		t.Fatal(err)
	}
	got, err = DecodeATXM(atxm)
	if err != nil {
		t.Fatal(err)
	}
	if got.Name != "asset" || len(got.Instances) != 1 {
		t.Fatalf("unexpected ATXM decode: %#v", got)
	}
}

func TestValidateAssetRecognizesEngineExtensions(t *testing.T) {
	doc := &ATDocument{Name: "place", Instances: []Instance{}}
	atpf, err := EncodeATPF(doc, nil)
	if err != nil {
		t.Fatal(err)
	}
	atpm, err := EncodeATPM(doc)
	if err != nil {
		t.Fatal(err)
	}
	atxm, err := EncodeATXM(doc)
	if err != nil {
		t.Fatal(err)
	}
	atml, err := EncodeATML(doc)
	if err != nil {
		t.Fatal(err)
	}
	for _, tc := range []struct {
		kind string
		raw  []byte
	}{{"atpf", atpf}, {"atpm", atpm}, {"atml", atml}, {"atxm", atxm}} {
		if _, err := ValidateAsset(tc.kind, base64.StdEncoding.EncodeToString(tc.raw)); err != nil {
			t.Errorf("%s rejected: %v", tc.kind, err)
		}
	}
}

func TestATPFPreservesDataModelIdentityAndPlatformMetadata(t *testing.T) {
	doc := &ATDocument{
		Name: "Place with hierarchy", Description: "DataModel metadata",
		PlatformGameID: 98765, EngineVersion: "altoria-1.0",
		Instances: []Instance{
			{ID: "workspace-1", Class: "Workspace", Name: "Workspace",
				Transform: []float64{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}},
			{ID: "part-1", ParentID: "workspace-1", Class: "Part", Name: "Part",
				Transform: []float64{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 0, 0, 1}},
		},
	}
	raw, err := EncodeATPF(doc, nil)
	if err != nil {
		t.Fatal(err)
	}
	if err := ValidateATPF(raw); err != nil {
		t.Fatal(err)
	}
	decoded, _, err := DecodeATPF(raw)
	if err != nil {
		t.Fatal(err)
	}
	if decoded.Description != doc.Description || decoded.PlatformGameID != doc.PlatformGameID {
		t.Fatalf("metadata was not preserved: %#v", decoded)
	}
	if len(decoded.Instances) != 2 || decoded.Instances[1].ID != "part-1" || decoded.Instances[1].ParentID != "workspace-1" {
		t.Fatalf("DataModel identity was not preserved: %#v", decoded.Instances)
	}
}

func TestValidateATPFRejectsParentCycle(t *testing.T) {
	identity := []float64{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}
	doc := &ATDocument{Name: "cycle", Instances: []Instance{
		{ID: "a", ParentID: "b", Class: "Folder", Name: "A", Transform: identity},
		{ID: "b", ParentID: "a", Class: "Folder", Name: "B", Transform: identity},
	}}
	raw, err := EncodeATPF(doc, nil)
	if err != nil {
		t.Fatal(err)
	}
	if err := ValidateATPF(raw); err == nil || !strings.Contains(err.Error(), "parent cycle") {
		t.Fatalf("expected parent cycle validation error, got %v", err)
	}
}

func TestInstanceUnmarshalAcceptsLegacyClassName(t *testing.T) {
	var instance Instance
	if err := json.Unmarshal([]byte(`{"class_name":"MeshPart","name":"LegacyMesh"}`), &instance); err != nil {
		t.Fatal(err)
	}
	if instance.Class != "MeshPart" || instance.Name != "LegacyMesh" {
		t.Fatalf("legacy class_name was not mapped: %#v", instance)
	}
	if err := json.Unmarshal([]byte(`{"class":"Part","class_name":"MeshPart","name":"Canonical"}`), &instance); err != nil {
		t.Fatal(err)
	}
	if instance.Class != "Part" {
		t.Fatalf("canonical class field did not take precedence: %#v", instance)
	}
}

func TestATPMAndATXMValidationRejectMalformedInstanceData(t *testing.T) {
	doc := &ATDocument{Name: "malformed model", Instances: []Instance{{
		Class: "MeshPart", Name: "Broken", Transform: []float64{1, 0, 0},
	}}}
	atpm, err := EncodeATPM(doc)
	if err != nil {
		t.Fatal(err)
	}
	if err := ValidateATPM(atpm); err == nil {
		t.Fatal("ATPM validator accepted an invalid transform")
	}
	if _, err := ValidateAsset("atpm", base64.StdEncoding.EncodeToString(atpm)); err == nil {
		t.Fatal("catalog asset validator accepted malformed ATPM instance data")
	}
	atxm, err := EncodeATXM(doc)
	if err != nil {
		t.Fatal(err)
	}
	if err := ValidateATXM(atxm); err == nil {
		t.Fatal("ATXM validator accepted an invalid transform")
	}
}

func TestValidateATPFRejectsOutOfRangeBinaryAsset(t *testing.T) {
	doc := &ATDocument{Name: "asset manifest", Instances: []Instance{}, Assets: []Asset{{Kind: "texture", ID: "texture-1", Offset: 3, Length: 4}}}
	raw, err := EncodeATPF(doc, []byte{1, 2, 3, 4})
	if err != nil {
		t.Fatal(err)
	}
	if err := ValidateATPF(raw); err == nil {
		t.Fatal("ATPF accepted an asset range outside its binary tail")
	}
}

func TestATPFValidatesStudioBinaryMeshManifest(t *testing.T) {
	identity := []float64{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}
	tail := make([]byte, 42) // 3 P3F32 vertices followed by 3 U16 indices.
	tail[36], tail[38], tail[40] = 0, 1, 2
	doc := &ATDocument{
		Name: "binary mesh place", EngineVersion: "altoria-1.0",
		Instances:    []Instance{{ID: "meshpart-1", Class: "MeshPart", Name: "Triangle", Transform: identity}},
		BinaryAssets: []BinaryAssetRef{{ID: "mesh-1", Kind: "mesh", InstanceID: "meshpart-1", VertexFormat: "P3F32", IndexFormat: "U16", VertexOffset: 0, VertexLength: 36, IndexOffset: 36, IndexLength: 6, VertexCount: 3, VertexStride: 12, IndexCount: 3, BaseColor: [4]float64{1, 1, 1, 1}, AttachmentRotation: [4]float64{0, 0, 0, 1}, AttachmentScale: [3]float64{1, 1, 1}, Roughness: 1, AlphaCutoff: 0.5, NormalScale: 1, OcclusionStrength: 1, AlphaMode: "OPAQUE"}},
	}
	raw, err := EncodeATPF(doc, tail)
	if err != nil {
		t.Fatal(err)
	}
	if err := ValidateATPF(raw); err != nil {
		t.Fatalf("valid binary mesh manifest rejected: %v", err)
	}

	badTail := append([]byte(nil), tail...)
	badTail[40] = 3
	bad, err := EncodeATPF(doc, badTail)
	if err != nil {
		t.Fatal(err)
	}
	if err := ValidateATPF(bad); err == nil {
		t.Fatal("ATPF accepted an index outside the mesh vertex range")
	}
}

func TestATPFAllowsOmittedIdentityTransform(t *testing.T) {
	raw := []byte(`{"name":"identity default","engine_version":"altoria-1.0","instances":[{"id":"root","class":"Folder","name":"Root"}]}`)
	var payload bytes.Buffer
	payload.WriteString(MagicATPF)
	_ = binary.Write(&payload, binary.LittleEndian, uint32(FormatVer))
	_ = binary.Write(&payload, binary.LittleEndian, uint32(len(raw)))
	payload.Write(raw)
	if err := ValidateATPF(payload.Bytes()); err != nil {
		t.Fatalf("ATPF should default an omitted transform to identity: %v", err)
	}
}

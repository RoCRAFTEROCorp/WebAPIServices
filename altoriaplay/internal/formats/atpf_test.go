package formats

import (
	"encoding/binary"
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

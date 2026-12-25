package handlers

import (
	"testing"

	"altoriaplay/internal/formats"
)

func TestDevelopmentAssetUploadAcceptsATML(t *testing.T) {
	format, err := normalizeAssetFormat("atml", "atml")
	if err != nil || format != "atml" {
		t.Fatalf("ATML format normalization failed: format=%q err=%v", format, err)
	}
	doc := &formats.ATDocument{
		Name:          "ATML test model",
		EngineVersion: "Godot 4.8",
		Instances: []formats.Instance{{
			ID: "root", Class: "Part", Name: "Part",
			Transform: []float64{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
		}},
	}
	raw, err := formats.EncodeATML(doc)
	if err != nil {
		t.Fatal(err)
	}
	if err := validDevelopmentBlob("atml", "atml", raw); err != nil {
		t.Fatalf("valid ATML development asset rejected: %v", err)
	}
}

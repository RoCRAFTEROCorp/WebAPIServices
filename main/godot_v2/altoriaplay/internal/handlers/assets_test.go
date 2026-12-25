package handlers

import (
	"encoding/json"
	"testing"
)

func TestGameAssetDependencyJSONShape(t *testing.T) {
	dependency := gameAssetDependency{
		Asset: developmentAsset{
			ID:      42,
			OwnerID: 7,
			Name:    "Example model",
			Format:  "atpm",
			SHA256:  "abc123",
		},
		Required: true,
	}

	encoded, err := json.Marshal(dependency)
	if err != nil {
		t.Fatalf("marshal dependency: %v", err)
	}

	var decoded struct {
		Asset    map[string]any `json:"asset"`
		Required bool           `json:"required"`
	}
	if err := json.Unmarshal(encoded, &decoded); err != nil {
		t.Fatalf("unmarshal dependency: %v", err)
	}
	if !decoded.Required {
		t.Fatal("required dependency flag was not serialized")
	}
	if decoded.Asset["id"] != float64(42) || decoded.Asset["format"] != "atpm" {
		t.Fatalf("unexpected nested asset metadata: %#v", decoded.Asset)
	}
}

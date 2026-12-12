package handlers

import (
	"encoding/json"
	"net/http/httptest"
	"testing"

	"altoriaplay/internal/config"
)

func TestValidPresenceStatusUsesConfiguredCodes(t *testing.T) {
	allowed := map[int]struct{}{10: {}, 20: {}}
	for _, value := range []int{10, 20} {
		if !validPresenceStatus(value, allowed) {
			t.Fatalf("configured presence status %d should be accepted", value)
		}
	}
	for _, value := range []int{0, 1, 2, 3, 30} {
		if validPresenceStatus(value, allowed) {
			t.Fatalf("unconfigured presence status %d should be rejected", value)
		}
	}
}

func TestInventoryCategoryMapsAvatarTypes(t *testing.T) {
	categories := config.DefaultAvatarCategories()
	tests := []struct {
		assetType string
		group     string
		subtype   string
	}{
		{assetType: "Hat", group: "Accessories", subtype: "Hat"},
		{assetType: "TShirtAccessory", group: "Tops", subtype: "TShirtAccessory"},
		{assetType: "PantsAccessory", group: "Bottoms", subtype: "PantsAccessory"},
		{assetType: "RightShoeAccessory", group: "Shoes", subtype: "RightShoeAccessory"},
		{assetType: "AvatarAnimations", group: "Avatar Animations", subtype: "AvatarAnimations"},
	}
	for _, tt := range tests {
		got := inventoryCategoryForAsset(tt.assetType, categories)
		if got.Category != tt.group || got.CategoryType != tt.subtype {
			t.Errorf("%s mapped to category=%q type=%q; want category=%q type=%q", tt.assetType, got.Category, got.CategoryType, tt.group, tt.subtype)
		}
	}
}

func TestNormalizeBodyColorPatch(t *testing.T) {
	input := map[string]string{"Head": "#aabbcc", "left_arm": "#102030"}
	got, err := normalizeBodyColorPatch(&input)
	if err != nil {
		t.Fatalf("valid body colors rejected: %v", err)
	}
	if got["head"] != "#AABBCC" || got["left_arm"] != "#102030" {
		t.Fatalf("unexpected normalized colors: %#v", got)
	}
}

func TestNormalizeBodyColorPatchRejectsInvalidPartsAndColors(t *testing.T) {
	cases := []map[string]string{
		{"face": "#FFFFFF"},
		{"head": "red"},
		{"torso": "#12345"},
	}
	for _, input := range cases {
		if _, err := normalizeBodyColorPatch(&input); err == nil {
			t.Errorf("expected invalid body color patch to be rejected: %#v", input)
		}
	}
}

func TestAvatarCategoriesEndpointPreservesCategoryPayload(t *testing.T) {
	w := httptest.NewRecorder()
	h := AvatarCategories(config.DefaultAvatarCategories())
	h.ServeHTTP(w, httptest.NewRequest("GET", "/altoriaplay-service/avatar/categories", nil))
	if w.Code != 200 {
		t.Fatalf("expected HTTP 200, got %d", w.Code)
	}
	var response struct {
		OK   bool `json:"ok"`
		Data struct {
			Categories []json.RawMessage `json:"categories"`
		} `json:"data"`
	}
	if err := json.Unmarshal(w.Body.Bytes(), &response); err != nil {
		t.Fatalf("category response is not valid JSON: %v", err)
	}
	if !response.OK || len(response.Data.Categories) != 21 {
		t.Fatalf("unexpected category response: ok=%v count=%d", response.OK, len(response.Data.Categories))
	}
	var faceCategory map[string]any
	if err := json.Unmarshal(response.Data.Categories[16], &faceCategory); err != nil {
		t.Fatal(err)
	}
	if value, exists := faceCategory["filter"]; !exists || value != nil {
		t.Fatal("top-level Faces category should preserve filter:null")
	}
}

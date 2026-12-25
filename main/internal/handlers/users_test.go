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

func TestDefaultUserSettingsAndEnums(t *testing.T) {
	settings := defaultUserSettings()
	if settings["profile_visibility"] != "public" || settings["message_privacy"] != "friends" || settings["presence_visibility"] != "everyone" || settings["theme"] != "system" {
		t.Fatalf("unexpected default user settings: %#v", settings)
	}
	for _, key := range []string{"profile_search_visibility", "games_visibility", "friends_visibility", "chat_visibility", "inventory_visibility", "groups_visibility", "forums_visibility"} {
		if _, ok := settings[key]; !ok {
			t.Errorf("missing privacy setting %q", key)
		}
	}
	merged, err := mergeUserSettingsJSON(`{"profile_visibility":"private","games_visibility":"friends"}`)
	if err != nil {
		t.Fatal(err)
	}
	if merged["profile_visibility"] != "public" || merged["games_visibility"] != "friends" || merged["presence_visibility"] != "everyone" {
		t.Fatalf("profile direct access must stay public while feature privacy is retained: %#v", merged)
	}
	if !oneOf("friends", "everyone", "friends", "nobody") || oneOf("all", "everyone", "friends", "nobody") {
		t.Fatal("settings enum validation is incorrect")
	}
}

func TestPresenceVisibilityDefaultsAndPolicyAliases(t *testing.T) {
	settings, err := mergeUserSettingsJSON(`{"theme":"dark"}`)
	if err != nil {
		t.Fatal(err)
	}
	if settings["presence_visibility"] != "everyone" {
		t.Fatalf("presence visibility default = %#v, want everyone", settings["presence_visibility"])
	}
	if !presenceVisibleWithSettings(map[string]any{"show_online_status": true, "presence_visibility": "public"}, 0, 7, false) {
		t.Fatal("public alias should make presence visible to anonymous viewers")
	}
	if presenceVisibleWithSettings(map[string]any{"show_online_status": true, "presence_visibility": "friends"}, 0, 7, false) {
		t.Fatal("friends-only presence must remain hidden from anonymous viewers")
	}
	if presenceVisibleWithSettings(map[string]any{"show_online_status": false, "presence_visibility": "everyone"}, 0, 7, false) {
		t.Fatal("show_online_status=false must hide presence from other viewers")
	}
	if !presenceVisibleWithSettings(map[string]any{"show_online_status": false, "presence_visibility": "nobody"}, 7, 7, false) {
		t.Fatal("account owner must always see their own presence")
	}
}

func TestProfileImageAndWebsiteURLValidation(t *testing.T) {
	for _, value := range []string{"", "https://cdn.example.com/avatar.png", "/media/users/42/avatar.png"} {
		if !validProfileImageURL(value) {
			t.Errorf("expected profile image URL %q to be accepted", value)
		}
	}
	for _, value := range []string{"javascript:alert(1)", "//evil.example/image.png", "https://"} {
		if validProfileImageURL(value) {
			t.Errorf("expected profile image URL %q to be rejected", value)
		}
	}
	if !validHTTPURL("https://example.com/") || validHTTPURL("/relative") || validHTTPURL("javascript:alert(1)") {
		t.Fatal("website URL validation is incorrect")
	}
}

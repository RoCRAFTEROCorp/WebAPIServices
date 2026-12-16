package handlers

import (
	"encoding/json"
	"net/http/httptest"
	"testing"
)

func TestErrorMessagesStartUppercase(t *testing.T) {
	w := httptest.NewRecorder()
	errJSON(w, 400, "invalid group id")
	if w.Code != 400 {
		t.Fatalf("expected 400, got %d", w.Code)
	}
	var body map[string]string
	if err := json.Unmarshal(w.Body.Bytes(), &body); err != nil {
		t.Fatal(err)
	}
	if body["error"] != "Invalid group id" {
		t.Fatalf("unexpected error message: %q", body["error"])
	}
}

func TestValidGroupImageURL(t *testing.T) {
	for _, value := range []string{"", "https://cdn.example.com/group.png", "http://cdn.example.com/cover.jpg"} {
		if !validGroupImageURL(value) {
			t.Errorf("expected URL %q to be accepted", value)
		}
	}
	for _, value := range []string{"javascript:alert(1)", "https://", "//cdn.example.com/image.png", "ftp://cdn.example.com/image.png"} {
		if validGroupImageURL(value) {
			t.Errorf("expected URL %q to be rejected", value)
		}
	}
}

package handlers

import (
	"errors"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
)

func TestDecodeRejectsTrailingJSON(t *testing.T) {
	r := httptest.NewRequest("POST", "/", strings.NewReader(`{"name":"x"} {"name":"y"}`))
	var body struct {
		Name string `json:"name"`
	}
	if err := decode(r, &body); err == nil {
		t.Fatal("expected trailing JSON to be rejected")
	}
}

func TestDecodeAcceptsSingleJSONValue(t *testing.T) {
	r := httptest.NewRequest("POST", "/", strings.NewReader(" {\"name\":\"Altoria\"} \n"))
	var body struct {
		Name string `json:"name"`
	}
	if err := decode(r, &body); err != nil {
		t.Fatalf("decode failed: %v", err)
	}
	if body.Name != "Altoria" {
		t.Fatalf("unexpected name %q", body.Name)
	}
}

func TestPathIntRequiresPositiveInteger(t *testing.T) {
	for _, value := range []string{"", "0", "-1", "abc"} {
		r := httptest.NewRequest("GET", "/", nil)
		r.SetPathValue("id", value)
		if _, err := pathInt(r, "id"); err == nil {
			t.Fatalf("expected %q to be rejected", value)
		}
	}
	r := httptest.NewRequest("GET", "/", nil)
	r.SetPathValue("id", "42")
	if id, err := pathInt(r, "id"); err != nil || id != 42 {
		t.Fatalf("expected id 42, got %d, err=%v", id, err)
	}
}

func TestDecodeIdentifiesOversizedBody(t *testing.T) {
	r := httptest.NewRequest("POST", "/", strings.NewReader(`{"name":"oversized"}`))
	r.Body = http.MaxBytesReader(httptest.NewRecorder(), r.Body, 4)
	var body struct {
		Name string `json:"name"`
	}
	err := decode(r, &body)
	if !errors.Is(err, errRequestBodyTooLarge) {
		t.Fatalf("expected body-too-large error, got %v", err)
	}
}

func TestDecodeFailureUsesPayloadTooLarge(t *testing.T) {
	w := httptest.NewRecorder()
	decodeFailure(w, errRequestBodyTooLarge, "invalid JSON")
	if w.Code != 413 {
		t.Fatalf("expected HTTP 413, got %d", w.Code)
	}
}

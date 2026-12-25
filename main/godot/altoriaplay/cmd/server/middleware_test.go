package main

import (
	"bytes"
	"io"
	"net/http"
	"net/http/httptest"
	"testing"
)

func TestGroupSettingsPOSTUsesGroupAssetLimit(t *testing.T) {
	handler := withAPIBodyLimits(8<<20, 1<<20, 64<<10, 1<<20, 1<<20, 4<<20,
		http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			w.WriteHeader(http.StatusNoContent)
		}))

	for _, method := range []string{http.MethodPost, http.MethodPatch} {
		req := httptest.NewRequest(method, "/altoriaplay-service/groups/123/settings", bytes.NewReader(make([]byte, 2<<20)))
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusNoContent {
			t.Fatalf("%s settings request status = %d, want %d; body=%s", method, rec.Code, http.StatusNoContent, rec.Body.String())
		}
	}
}

func TestGroupSettingsPOSTStillHonorsGlobalBodyCap(t *testing.T) {
	handler := withAPIBodyLimits(3<<20, 1<<20, 64<<10, 1<<20, 1<<20, 4<<20,
		http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			_, _ = io.Copy(io.Discard, r.Body)
			w.WriteHeader(http.StatusNoContent)
		}))
	req := httptest.NewRequest(http.MethodPost, "/altoriaplay-service/groups/123/settings", bytes.NewReader(make([]byte, 4<<20)))
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	if rec.Code != http.StatusRequestEntityTooLarge {
		t.Fatalf("status = %d, want %d; body=%s", rec.Code, http.StatusRequestEntityTooLarge, rec.Body.String())
	}
}

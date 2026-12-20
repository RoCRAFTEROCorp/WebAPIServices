package main

import (
	"net/http"
	"net/http/httptest"
	"testing"
)

func TestDevelopmentAssetGETHandlerDispatchesLegacyRoutes(t *testing.T) {
	newPathValueHandler := func(name string) http.Handler {
		return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			_, _ = w.Write([]byte(r.PathValue(name)))
		})
	}

	mux := http.NewServeMux()
	mux.Handle("GET /altoriaplay-service/assets/", developmentAssetGETHandler(
		newPathValueHandler("upload_id"),
		newPathValueHandler("id"),
		newPathValueHandler("id"),
	))
	// Keep representative neighboring patterns registered: these are used by
	// the real server and must remain compatible with the dispatcher subtree.
	mux.Handle("GET /altoriaplay-service/assets/{id}", newPathValueHandler("id"))
	mux.Handle("GET /altoriaplay-service/assets/{id}/versions/{version_id}/download", newPathValueHandler("version_id"))
	mux.Handle("POST /altoriaplay-service/assets/uploads/{upload_id}/complete", http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) {
		w.WriteHeader(http.StatusNoContent)
	}))

	tests := []struct {
		name string
		path string
		want string
	}{
		{name: "upload status", path: "/altoriaplay-service/assets/uploads/up-123", want: "up-123"},
		{name: "asset download", path: "/altoriaplay-service/assets/42/download", want: "42"},
		{name: "asset versions", path: "/altoriaplay-service/assets/42/versions", want: "42"},
		{name: "asset version download keeps specific route", path: "/altoriaplay-service/assets/42/versions/v3/download", want: "v3"},
		{name: "asset summary keeps specific route", path: "/altoriaplay-service/assets/42", want: "42"},
	}

	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			req := httptest.NewRequest(http.MethodGet, tt.path, nil)
			resp := httptest.NewRecorder()
			mux.ServeHTTP(resp, req)
			if resp.Code != http.StatusOK {
				t.Fatalf("status = %d, want %d; body=%s", resp.Code, http.StatusOK, resp.Body.String())
			}
			if got := resp.Body.String(); got != tt.want {
				t.Fatalf("body = %q, want %q", got, tt.want)
			}
		})
	}
}

func TestGroupContentRoutesAreRegistered(t *testing.T) {
	mux := http.NewServeMux()
	registerGroupContentRoutes(mux, false, nil, nil)
	for _, route := range []struct {
		method string
		path   string
	}{
		{http.MethodGet, "/altoriaplay-service/groups/12/wall"},
		{http.MethodPost, "/altoriaplay-service/groups/12/wall"},
		{http.MethodGet, "/altoriaplay-service/groups/12/announcements"},
		{http.MethodPost, "/altoriaplay-service/groups/12/announcements"},
	} {
		t.Run(route.method+" "+route.path, func(t *testing.T) {
			req := httptest.NewRequest(route.method, route.path, nil)
			resp := httptest.NewRecorder()
			mux.ServeHTTP(resp, req)
			if resp.Code != http.StatusServiceUnavailable {
				t.Fatalf("route was not matched by group feature gate: status=%d body=%s", resp.Code, resp.Body.String())
			}
		})
	}
}

package handlers

import (
	"net/http"

	"altoriaplay/internal/config"
)

// FeatureStatus returns the boot-time feature flags exposed by the public API.
func FeatureStatus(features config.FeatureFlags) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		ok(w, features)
	}
}

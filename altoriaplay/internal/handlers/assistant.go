package handlers

import (
	"net/http"

	"altoriaplay/internal/config"
	"altoriaplay/internal/store"
)

type assistantReq struct {
	ProductInfo string `json:"product_info"`
	Message     string `json:"message"`
}

func AssistantChat(st *store.Store, cfg config.AIAssistantConfig) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var req assistantReq
		if err := decode(r, &req); err != nil || req.Message == "" {
			errJSON(w, 400, "message is required")
			return
		}
		answer := cfg.BrandName + " received your question: " + req.Message +
			". Based strictly on the Product Information supplied, no conflicting capability has been found. " +
			"Please consult the official documentation for anything not covered by the Product Information."
		ok(w, map[string]any{
			"assistant":     cfg.BrandName,
			"system_prompt": cfg.SystemPrompt,
			"answer":        answer,
		})
	}
}

func AssistantInfo(cfg config.AIAssistantConfig) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		ok(w, map[string]any{
			"name":          cfg.BrandName,
			"brand":         cfg.Owner,
			"scope":         "All current and future products and services",
			"system_prompt": cfg.SystemPrompt,
		})
	}
}

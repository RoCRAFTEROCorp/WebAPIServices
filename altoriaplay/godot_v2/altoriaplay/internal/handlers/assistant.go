package handlers

import (
	"net/http"
	"strings"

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
		if err := decode(r, &req); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		if strings.TrimSpace(req.Message) == "" || len(req.Message) > 8000 || len(req.ProductInfo) > 20000 {
			errJSON(w, 400, "message (1-8000 chars) and product_info (max 20000 chars) are required/allowed")
			return
		}
		answer := cfg.BrandName + " received your question. This endpoint is currently running in stub mode; connect a configured assistant provider to generate product-specific answers."
		ok(w, map[string]any{
			"assistant": cfg.BrandName,
			"answer":    answer,
		})
	}
}

func AssistantInfo(cfg config.AIAssistantConfig) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		ok(w, map[string]any{
			"name":     cfg.BrandName,
			"brand":    cfg.Owner,
			"scope":    "All current and future products and services",
			"provider": cfg.Provider,
		})
	}
}

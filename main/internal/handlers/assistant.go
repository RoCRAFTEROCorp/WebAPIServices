package handlers

import (
	"context"
	"errors"
	"net/http"
	"strings"
	"time"

	"altoriaplay/internal/assistant"
)

type assistantReq struct {
	ProductInfo string `json:"product_info"`
	Message     string `json:"message"`
	Model       string `json:"model,omitempty"`
}

type assistantModelReq struct {
	Model string `json:"model"`
}

func AssistantChat(service *assistant.Service) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if service == nil {
			errJSON(w, http.StatusServiceUnavailable, "AI assistant service unavailable")
			return
		}
		var req assistantReq
		if err := decode(r, &req); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		if strings.TrimSpace(req.Message) == "" || len(req.Message) > 8000 || len(req.ProductInfo) > 20000 || len(req.Model) > 256 {
			errJSON(w, http.StatusBadRequest, "message (1-8000 chars), product_info (max 20000 chars), or model (max 256 chars) is invalid")
			return
		}

		ctx, cancel := context.WithTimeout(r.Context(), 10*time.Minute)
		defer cancel()
		result, err := service.Chat(ctx, req.ProductInfo, req.Message, req.Model)
		if err != nil {
			writeAssistantError(w, err)
			return
		}
		ok(w, map[string]any{
			"assistant": serviceBrandName(service),
			"answer":    result.Answer,
			"model":     result.Model,
			"provider":  result.Provider,
		})
	}
}

func AssistantModels(service *assistant.Service) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if service == nil {
			errJSON(w, http.StatusServiceUnavailable, "AI assistant service unavailable")
			return
		}
		ctx, cancel := context.WithTimeout(r.Context(), 20*time.Second)
		defer cancel()
		models, err := service.ListModels(ctx)
		if err != nil {
			writeAssistantError(w, err)
			return
		}
		ok(w, map[string]any{
			"provider":       service.Provider(),
			"selected_model": service.SelectedModel(),
			"models":         models,
		})
	}
}

func AssistantSelectModel(service *assistant.Service) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if service == nil {
			errJSON(w, http.StatusServiceUnavailable, "AI assistant service unavailable")
			return
		}
		if !service.ModelSelectionEnabled() {
			errJSON(w, http.StatusForbidden, "runtime model selection is disabled by configuration")
			return
		}
		var req assistantModelReq
		if err := decode(r, &req); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		if strings.TrimSpace(req.Model) == "" || len(req.Model) > 256 {
			errJSON(w, http.StatusBadRequest, "model (1-256 chars) is required")
			return
		}
		ctx, cancel := context.WithTimeout(r.Context(), 20*time.Second)
		defer cancel()
		if err := service.SelectModel(ctx, req.Model); err != nil {
			writeAssistantError(w, err)
			return
		}
		ok(w, map[string]any{
			"provider":       service.Provider(),
			"selected_model": service.SelectedModel(),
		})
	}
}

func AssistantInfo(service *assistant.Service) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if service == nil {
			errJSON(w, http.StatusServiceUnavailable, "AI assistant service unavailable")
			return
		}
		ok(w, map[string]any{
			"name":                    serviceBrandName(service),
			"brand":                   serviceOwner(service),
			"scope":                   "RoCRAFTERO products and services",
			"provider":                service.Provider(),
			"selected_model":          service.SelectedModel(),
			"model_selection_enabled": service.ModelSelectionEnabled(),
		})
	}
}

func writeAssistantError(w http.ResponseWriter, err error) {
	switch {
	case errors.Is(err, assistant.ErrModelSelectionDisabled):
		errJSON(w, http.StatusForbidden, err.Error())
	case errors.Is(err, assistant.ErrModelUnavailable):
		errJSON(w, http.StatusBadRequest, err.Error())
	case errors.Is(err, assistant.ErrNoModels), errors.Is(err, assistant.ErrNotConfigured):
		errJSON(w, http.StatusServiceUnavailable, err.Error())
	default:
		errJSON(w, http.StatusBadGateway, err.Error())
	}
}

// Brand and owner are provided by service metadata to keep provider details
// out of the handler constructors.
func serviceBrandName(service *assistant.Service) string { return service.BrandName() }
func serviceOwner(service *assistant.Service) string     { return service.Owner() }

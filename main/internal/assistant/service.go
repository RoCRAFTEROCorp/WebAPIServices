// Package assistant provides provider-backed inference for the RoCRAFTERO AI Assistant.
// It intentionally has no dependency on AltoriaPlay business services.
package assistant

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"sort"
	"strings"
	"sync"
	"time"

	"altoriaplay/internal/config"
)

var (
	ErrModelUnavailable       = errors.New("requested model is not available from the configured provider")
	ErrModelSelectionDisabled = errors.New("runtime model selection is disabled by configuration")
	ErrNoModels               = errors.New("the configured provider has no available models")
	ErrNotConfigured          = errors.New("the AI assistant provider is not configured for inference")
)

const maxProviderResponseBytes = 4 << 20

// Model is the subset of provider model metadata needed by the assistant UI.
type Model struct {
	Name              string `json:"name"`
	Size              int64  `json:"size,omitempty"`
	ModifiedAt        string `json:"modified_at,omitempty"`
	Family            string `json:"family,omitempty"`
	ParameterSize     string `json:"parameter_size,omitempty"`
	QuantizationLevel string `json:"quantization_level,omitempty"`
}

type ChatResult struct {
	Answer   string `json:"answer"`
	Model    string `json:"model"`
	Provider string `json:"provider"`
}

type Service struct {
	cfg        config.AIAssistantConfig
	httpClient *http.Client

	mu            sync.RWMutex
	selectedModel string
}

func New(cfg config.AIAssistantConfig) *Service {
	timeout := time.Duration(cfg.TimeoutSeconds) * time.Second
	if timeout <= 0 {
		timeout = 120 * time.Second
	}
	return &Service{
		cfg:           cfg,
		selectedModel: strings.TrimSpace(cfg.Model),
		httpClient: &http.Client{
			Timeout: timeout,
			// Provider endpoints are configured by the server operator. Do not
			// follow redirects: in particular, never forward a configured API key
			// to a different host as part of an automatic redirect.
			CheckRedirect: func(_ *http.Request, _ []*http.Request) error { return http.ErrUseLastResponse },
		},
	}
}

func (s *Service) Provider() string {
	if s == nil {
		return ""
	}
	return s.cfg.Provider
}

func (s *Service) BrandName() string {
	if s == nil {
		return "RoCRAFTERO AI Assistant"
	}
	return s.cfg.BrandName
}

func (s *Service) Owner() string {
	if s == nil {
		return ""
	}
	return s.cfg.Owner
}

func (s *Service) BaseURL() string {
	if s == nil {
		return ""
	}
	return s.cfg.BaseURL
}

func (s *Service) SelectedModel() string {
	if s == nil {
		return ""
	}
	s.mu.RLock()
	defer s.mu.RUnlock()
	return s.selectedModel
}

func (s *Service) ModelSelectionEnabled() bool {
	return s != nil && s.cfg.AllowModelSelection
}

func (s *Service) ListModels(ctx context.Context) ([]Model, error) {
	if s == nil || s.cfg.Provider == "" || s.cfg.Provider == "stub" {
		return nil, ErrNotConfigured
	}

	var models []Model
	switch s.cfg.Provider {
	case "ollama":
		var response struct {
			Models []struct {
				Name       string `json:"name"`
				Model      string `json:"model"`
				Size       int64  `json:"size"`
				ModifiedAt string `json:"modified_at"`
				Details    struct {
					Family            string `json:"family"`
					ParameterSize     string `json:"parameter_size"`
					QuantizationLevel string `json:"quantization_level"`
				} `json:"details"`
			} `json:"models"`
		}
		if err := s.getJSON(ctx, s.ollamaURL("/tags"), &response); err != nil {
			return nil, err
		}
		for _, item := range response.Models {
			name := strings.TrimSpace(item.Name)
			if name == "" {
				name = strings.TrimSpace(item.Model)
			}
			if name == "" {
				continue
			}
			models = append(models, Model{
				Name: name, Size: item.Size, ModifiedAt: item.ModifiedAt,
				Family: item.Details.Family, ParameterSize: item.Details.ParameterSize,
				QuantizationLevel: item.Details.QuantizationLevel,
			})
		}
	case "openai-compatible":
		var response struct {
			Data []struct {
				ID string `json:"id"`
			} `json:"data"`
		}
		if err := s.getJSON(ctx, s.openAIURL("/models"), &response); err != nil {
			return nil, err
		}
		for _, item := range response.Data {
			if name := strings.TrimSpace(item.ID); name != "" {
				models = append(models, Model{Name: name})
			}
		}
	default:
		return nil, ErrNotConfigured
	}

	sort.Slice(models, func(i, j int) bool { return models[i].Name < models[j].Name })
	return models, nil
}

// SelectModel changes the active model for subsequent chats. Selection is
// deliberately checked against the provider's live model list.
func (s *Service) SelectModel(ctx context.Context, modelName string) error {
	if s == nil || !s.cfg.AllowModelSelection {
		return ErrModelSelectionDisabled
	}
	modelName = strings.TrimSpace(modelName)
	if modelName == "" || len(modelName) > 256 {
		return ErrModelUnavailable
	}
	models, err := s.ListModels(ctx)
	if err != nil {
		return err
	}
	for _, model := range models {
		if model.Name == modelName {
			s.mu.Lock()
			s.selectedModel = modelName
			s.mu.Unlock()
			return nil
		}
	}
	return ErrModelUnavailable
}

func (s *Service) Chat(ctx context.Context, productInfo, userMessage, requestedModel string) (ChatResult, error) {
	if s == nil || s.cfg.Provider == "" || s.cfg.Provider == "stub" {
		return ChatResult{}, ErrNotConfigured
	}
	if strings.TrimSpace(requestedModel) != "" && !s.cfg.AllowModelSelection {
		return ChatResult{}, ErrModelSelectionDisabled
	}
	modelName := strings.TrimSpace(requestedModel)
	if modelName == "" {
		modelName = s.SelectedModel()
	}
	if modelName == "" {
		models, err := s.ListModels(ctx)
		if err != nil {
			return ChatResult{}, err
		}
		if len(models) == 0 {
			return ChatResult{}, ErrNoModels
		}
		modelName = models[0].Name
		s.mu.Lock()
		if s.selectedModel == "" {
			s.selectedModel = modelName
		} else {
			modelName = s.selectedModel
		}
		s.mu.Unlock()
	}

	// A per-request model must also be present on the provider. This keeps the
	// chat endpoint from turning arbitrary client input into model selection.
	if strings.TrimSpace(requestedModel) != "" {
		models, err := s.ListModels(ctx)
		if err != nil {
			return ChatResult{}, err
		}
		found := false
		for _, candidate := range models {
			if candidate.Name == modelName {
				found = true
				break
			}
		}
		if !found {
			return ChatResult{}, ErrModelUnavailable
		}
	}

	messages := []chatMessage{{Role: "system", Content: s.systemMessage(productInfo)}, {Role: "user", Content: userMessage}}
	var answer string
	switch s.cfg.Provider {
	case "ollama":
		payload := struct {
			Model    string        `json:"model"`
			Messages []chatMessage `json:"messages"`
			Stream   bool          `json:"stream"`
		}{Model: modelName, Messages: messages, Stream: false}
		var response struct {
			Message struct {
				Content string `json:"content"`
			} `json:"message"`
			Error string `json:"error"`
		}
		if err := s.postJSON(ctx, s.ollamaURL("/chat"), payload, &response); err != nil {
			return ChatResult{}, err
		}
		if response.Error != "" {
			return ChatResult{}, fmt.Errorf("provider error: %s", response.Error)
		}
		answer = response.Message.Content
	case "openai-compatible":
		payload := struct {
			Model    string        `json:"model"`
			Messages []chatMessage `json:"messages"`
			Stream   bool          `json:"stream"`
		}{Model: modelName, Messages: messages, Stream: false}
		var response struct {
			Choices []struct {
				Message struct {
					Content string `json:"content"`
				} `json:"message"`
			} `json:"choices"`
			Error json.RawMessage `json:"error"`
		}
		if err := s.postJSON(ctx, s.openAIURL("/chat/completions"), payload, &response); err != nil {
			return ChatResult{}, err
		}
		if len(response.Choices) == 0 {
			return ChatResult{}, errors.New("provider returned no chat choices")
		}
		answer = response.Choices[0].Message.Content
	default:
		return ChatResult{}, ErrNotConfigured
	}
	answer = strings.TrimSpace(answer)
	if answer == "" {
		return ChatResult{}, errors.New("provider returned an empty answer")
	}
	return ChatResult{Answer: answer, Model: modelName, Provider: s.cfg.Provider}, nil
}

type chatMessage struct {
	Role    string `json:"role"`
	Content string `json:"content"`
}

func (s *Service) systemMessage(productInfo string) string {
	prompt := strings.TrimSpace(s.cfg.SystemPrompt)
	if prompt == "" {
		prompt = "You are " + s.cfg.BrandName + ". Respond helpfully and do not invent product capabilities."
	}
	if strings.TrimSpace(productInfo) != "" {
		prompt += "\n\nProduct Information (use as the source of truth):\n" + strings.TrimSpace(productInfo)
	}
	return prompt
}

func (s *Service) ollamaURL(endpoint string) string {
	base := strings.TrimRight(strings.TrimSpace(s.cfg.BaseURL), "/")
	if strings.HasSuffix(base, "/api") {
		return base + endpoint
	}
	return base + "/api" + endpoint
}

func (s *Service) openAIURL(endpoint string) string {
	base := strings.TrimRight(strings.TrimSpace(s.cfg.BaseURL), "/")
	if !strings.HasSuffix(base, "/v1") {
		base += "/v1"
	}
	return base + endpoint
}

func (s *Service) getJSON(ctx context.Context, target string, out any) error {
	return s.doJSON(ctx, http.MethodGet, target, nil, out)
}

func (s *Service) postJSON(ctx context.Context, target string, payload, out any) error {
	return s.doJSON(ctx, http.MethodPost, target, payload, out)
}

func (s *Service) doJSON(ctx context.Context, method, target string, payload, out any) error {
	var body io.Reader
	if payload != nil {
		encoded, err := json.Marshal(payload)
		if err != nil {
			return fmt.Errorf("encode provider request: %w", err)
		}
		body = bytes.NewReader(encoded)
	}
	req, err := http.NewRequestWithContext(ctx, method, target, body)
	if err != nil {
		return fmt.Errorf("create provider request: %w", err)
	}
	req.Header.Set("Accept", "application/json")
	if payload != nil {
		req.Header.Set("Content-Type", "application/json")
	}
	if key := strings.TrimSpace(s.cfg.APIKey); key != "" {
		req.Header.Set("Authorization", "Bearer "+key)
	}

	resp, err := s.httpClient.Do(req)
	if err != nil {
		return fmt.Errorf("AI provider request failed: %w", err)
	}
	defer resp.Body.Close()
	responseBytes, err := io.ReadAll(io.LimitReader(resp.Body, maxProviderResponseBytes+1))
	if err != nil {
		return fmt.Errorf("read AI provider response: %w", err)
	}
	if len(responseBytes) > maxProviderResponseBytes {
		return errors.New("AI provider response exceeded the 4 MiB limit")
	}
	if resp.StatusCode < 200 || resp.StatusCode >= 300 {
		return fmt.Errorf("AI provider returned HTTP %d", resp.StatusCode)
	}
	if err := json.Unmarshal(responseBytes, out); err != nil {
		return fmt.Errorf("decode AI provider response: %w", err)
	}
	return nil
}

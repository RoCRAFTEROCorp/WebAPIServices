package assistant

import (
	"context"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"altoriaplay/internal/config"
)

func TestOllamaModelDiscoverySelectionAndChat(t *testing.T) {
	var gotChat struct {
		Model    string `json:"model"`
		Stream   bool   `json:"stream"`
		Messages []struct {
			Role    string `json:"role"`
			Content string `json:"content"`
		} `json:"messages"`
	}

	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/json")
		switch {
		case r.Method == http.MethodGet && r.URL.Path == "/api/tags":
			_, _ = w.Write([]byte(`{"models":[{"name":"llama3.2:latest","size":100,"details":{"family":"llama","parameter_size":"3B"}},{"model":"qwen2.5:latest"}]}`))
		case r.Method == http.MethodPost && r.URL.Path == "/api/chat":
			if err := json.NewDecoder(r.Body).Decode(&gotChat); err != nil {
				t.Errorf("decode chat request: %v", err)
			}
			_, _ = w.Write([]byte(`{"message":{"role":"assistant","content":"Hello from Qwen."},"done":true}`))
		default:
			http.NotFound(w, r)
		}
	}))
	defer server.Close()

	svc := New(config.AIAssistantConfig{
		BrandName: "RoCRAFTERO AI Assistant", Provider: "ollama", BaseURL: server.URL,
		AllowModelSelection: true, SystemPrompt: "Use product facts only.",
	})

	models, err := svc.ListModels(context.Background())
	if err != nil {
		t.Fatalf("ListModels() error = %v", err)
	}
	if len(models) != 2 || models[0].Name != "llama3.2:latest" || models[1].Name != "qwen2.5:latest" {
		t.Fatalf("unexpected models: %#v", models)
	}
	if err := svc.SelectModel(context.Background(), "qwen2.5:latest"); err != nil {
		t.Fatalf("SelectModel() error = %v", err)
	}
	if svc.SelectedModel() != "qwen2.5:latest" {
		t.Fatalf("selected model = %q", svc.SelectedModel())
	}

	result, err := svc.Chat(context.Background(), "RoCRAFTERO is a creator tool.", "What is RoCRAFTERO?", "")
	if err != nil {
		t.Fatalf("Chat() error = %v", err)
	}
	if result.Answer != "Hello from Qwen." || result.Model != "qwen2.5:latest" || result.Provider != "ollama" {
		t.Fatalf("unexpected chat result: %#v", result)
	}
	if gotChat.Model != "qwen2.5:latest" || gotChat.Stream {
		t.Fatalf("unexpected Ollama payload: %#v", gotChat)
	}
	if len(gotChat.Messages) != 2 || gotChat.Messages[0].Role != "system" ||
		!strings.Contains(gotChat.Messages[0].Content, "Use product facts only.") ||
		!strings.Contains(gotChat.Messages[0].Content, "RoCRAFTERO is a creator tool.") ||
		gotChat.Messages[1].Content != "What is RoCRAFTERO?" {
		t.Fatalf("product information/system prompt not composed correctly: %#v", gotChat.Messages)
	}
}

func TestOpenAICompatibleProviderUsesV1EndpointsAndBearerKey(t *testing.T) {
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Header.Get("Authorization") != "Bearer test-secret" {
			t.Errorf("Authorization = %q, want bearer key", r.Header.Get("Authorization"))
		}
		w.Header().Set("Content-Type", "application/json")
		switch r.URL.Path {
		case "/v1/models":
			_, _ = w.Write([]byte(`{"data":[{"id":"model-a"},{"id":"model-b"}]}`))
		case "/v1/chat/completions":
			_, _ = w.Write([]byte(`{"choices":[{"message":{"role":"assistant","content":"Compatible response."}}]}`))
		default:
			http.NotFound(w, r)
		}
	}))
	defer server.Close()

	svc := New(config.AIAssistantConfig{
		Provider: "openai-compatible", BaseURL: server.URL, APIKey: "test-secret",
		TimeoutSeconds: 2, AllowModelSelection: true,
	})
	models, err := svc.ListModels(context.Background())
	if err != nil {
		t.Fatalf("ListModels() error = %v", err)
	}
	if len(models) != 2 || models[0].Name != "model-a" {
		t.Fatalf("unexpected models: %#v", models)
	}
	result, err := svc.Chat(context.Background(), "", "Say hello", "model-b")
	if err != nil {
		t.Fatalf("Chat() error = %v", err)
	}
	if result.Model != "model-b" || result.Answer != "Compatible response." {
		t.Fatalf("unexpected result: %#v", result)
	}
}

func TestSelectModelRejectsUnavailableModel(t *testing.T) {
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/json")
		_, _ = w.Write([]byte(`{"models":[{"name":"installed-model"}]}`))
	}))
	defer server.Close()

	svc := New(config.AIAssistantConfig{Provider: "ollama", BaseURL: server.URL, AllowModelSelection: true})
	if err := svc.SelectModel(context.Background(), "not-installed"); err != ErrModelUnavailable {
		t.Fatalf("SelectModel() error = %v, want ErrModelUnavailable", err)
	}
}

func TestPerRequestModelMustExist(t *testing.T) {
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/json")
		_, _ = w.Write([]byte(`{"models":[{"name":"installed-model"}]}`))
	}))
	defer server.Close()

	svc := New(config.AIAssistantConfig{Provider: "ollama", BaseURL: server.URL, AllowModelSelection: true})
	_, err := svc.Chat(context.Background(), "", "hello", "not-installed")
	if err != ErrModelUnavailable {
		t.Fatalf("Chat() error = %v, want ErrModelUnavailable", err)
	}
}

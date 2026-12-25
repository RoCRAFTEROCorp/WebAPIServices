# RoCRAFTERO AI Assistant provider setup

The RoCRAFTERO AI Assistant is served independently under `/ai-assistant-service/`.
These settings and routes do not configure or change the separate `/altoriaplay-service/`.

## Ollama (default)

1. Install and start Ollama on the machine reachable by the Go API server.
2. Download at least one model with Ollama, for example `ollama pull llama3.2`.
3. Keep the default provider configuration or set the following values in `config.json`:

```json
{
  "ai_assistant": {
    "enabled": true,
    "brand_name": "RoCRAFTERO AI Assistant",
    "owner": "RoCRAFTERO Corp",
    "provider": "ollama",
    "base_url": "http://127.0.0.1:11434",
    "model": "",
    "timeout_seconds": 120,
    "allow_model_selection": true,
    "system_prompt": "You are the RoCRAFTERO AI Assistant. Answer helpfully and do not invent product capabilities."
  }
}
```

The `base_url` is the Ollama server root. The service uses Ollama's `/api/tags` endpoint to enumerate installed models and `/api/chat` for non-streaming inference. No model is downloaded by the assistant service.

## OpenAI-compatible servers

For another local model server that implements the OpenAI-compatible API, configure:

```json
{
  "ai_assistant": {
    "enabled": true,
    "brand_name": "RoCRAFTERO AI Assistant",
    "owner": "RoCRAFTERO Corp",
    "provider": "openai-compatible",
    "base_url": "http://127.0.0.1:1234/v1",
    "model": "",
    "timeout_seconds": 120,
    "allow_model_selection": true,
    "system_prompt": "You are the RoCRAFTERO AI Assistant. Answer helpfully and do not invent product capabilities."
  }
}
```

The service calls `GET /v1/models` and `POST /v1/chat/completions`. The base URL may omit `/v1`; the service adds it automatically. Set credentials in the server environment rather than committing secrets:

- `AI_ASSISTANT_PROVIDER`
- `AI_ASSISTANT_BASE_URL`
- `AI_ASSISTANT_MODEL`
- `AI_ASSISTANT_API_KEY`

The API key is sent as a Bearer token and is never returned by the assistant endpoints.

## HTTP API

All routes below require `ai_assistant.enabled` to be true.

### Discover installed models

```http
GET /ai-assistant-service/models
```

Returns the configured provider, current selected model, and available model metadata.

### Select or change the active model

```http
PUT /ai-assistant-service/model
Content-Type: application/json

{"model":"llama3.2:latest"}
```

The server checks the model against the provider's current model list before selecting it. The selection applies to subsequent chats in the current server process. To keep a model as the startup default, set `ai_assistant.model` or `AI_ASSISTANT_MODEL`.

### Chat using the selected model

```http
POST /ai-assistant-service/chat
Content-Type: application/json

{
  "product_info": "Product facts supplied to the assistant.",
  "message": "What does this product do?"
}
```

A request may provide an optional `model` to use a different installed model for that one chat, without changing the active selection:

```json
{
  "product_info": "Product facts supplied to the assistant.",
  "message": "Summarize this product.",
  "model": "qwen2.5:latest"
}
```

The chat response includes the answer, provider, and model used. The existing system prompt and supplied product information are sent as the system message.

### Assistant information

```http
GET /ai-assistant-service/info
```

Returns assistant identity, provider, selected model, and whether runtime model selection is enabled.

## Operational notes

- Runtime model selection is held in memory and resets when the API process restarts. Configure `ai_assistant.model` to set the startup default.
- `allow_model_selection: false` disables the model-change endpoint and per-request model overrides.
- `timeout_seconds` defaults to 120 and may be configured up to 600.
- Supported providers are `ollama`, `openai-compatible`, and `stub` (which intentionally has no inference backend).

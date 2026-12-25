package config

import (
	"reflect"
	"testing"
)

func TestDefaultsValidate(t *testing.T) {
	cfg := Defaults()
	if err := cfg.Validate(); err != nil {
		t.Fatalf("default config should validate: %v", err)
	}
	if cfg.Database.MaxOpenConns != 1 {
		t.Fatalf("expected one SQLite connection, got %d", cfg.Database.MaxOpenConns)
	}
	if cfg.Server.MaxBodyBytes < cfg.AltoriaPlay.MaxATPFUploadBytes {
		t.Fatal("request body limit should accommodate raw ATPF uploads")
	}
	if cfg.Server.MaxBodyBytes < 150<<20 {
		t.Fatalf("expected default request body limit of at least 150 MiB, got %d", cfg.Server.MaxBodyBytes)
	}
}

func TestAIAssistantDefaultsAndProviderValidation(t *testing.T) {
	cfg := Defaults()
	if cfg.AIAssistant.Provider != "ollama" || cfg.AIAssistant.BaseURL != "http://127.0.0.1:11434" {
		t.Fatalf("unexpected AI assistant Ollama defaults: provider=%q base_url=%q", cfg.AIAssistant.Provider, cfg.AIAssistant.BaseURL)
	}
	if !cfg.AIAssistant.AllowModelSelection || cfg.AIAssistant.TimeoutSeconds != 120 {
		t.Fatalf("unexpected AI assistant runtime defaults: allow_model_selection=%v timeout=%d", cfg.AIAssistant.AllowModelSelection, cfg.AIAssistant.TimeoutSeconds)
	}

	cfg.AIAssistant.Provider = "openai-compatible"
	cfg.AIAssistant.BaseURL = "http://127.0.0.1:1234/v1"
	if err := cfg.Validate(); err != nil {
		t.Fatalf("valid OpenAI-compatible provider should validate: %v", err)
	}

	cfg = Defaults()
	cfg.AIAssistant.Provider = "unsupported"
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected unsupported AI provider to be rejected")
	}
}

func TestAIAssistantRejectsUnsafeProviderURL(t *testing.T) {
	for _, baseURL := range []string{"localhost:11434", "ftp://localhost:11434", "http://user:pass@localhost:11434"} {
		cfg := Defaults()
		cfg.AIAssistant.BaseURL = baseURL
		if err := cfg.Validate(); err == nil {
			t.Errorf("unsafe AI provider URL %q should be rejected", baseURL)
		}
	}
}

func TestValidateRejectsUnsafeEconomyConfig(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.Economy.CreatorRevenueSharePct = 101
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected revenue share validation error")
	}
}

func TestValidateRejectsMultipleSQLiteConnections(t *testing.T) {
	cfg := Defaults()
	cfg.Database.MaxOpenConns = 2
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected SQLite connection pool validation error")
	}
}

func TestValidateClampsUploadLimitsToFormatAndRequestEnvelope(t *testing.T) {
	cfg := Defaults()
	cfg.Server.MaxBodyBytes = 32 << 20
	cfg.AltoriaPlay.MaxATPFUploadBytes = 200 << 20
	cfg.AltoriaPlay.Catalog.MaxAssetBytes = 50 << 20
	if err := cfg.Validate(); err != nil {
		t.Fatalf("expected bounded upload configuration to validate: %v", err)
	}
	if cfg.AltoriaPlay.MaxATPFUploadBytes > cfg.Server.MaxBodyBytes*3/4 {
		t.Fatalf("ATPF limit exceeds base64 request envelope: %d", cfg.AltoriaPlay.MaxATPFUploadBytes)
	}
	if cfg.AltoriaPlay.Catalog.MaxAssetBytes > cfg.Server.MaxBodyBytes*3/4 {
		t.Fatalf("catalog limit exceeds base64 request envelope: %d", cfg.AltoriaPlay.Catalog.MaxAssetBytes)
	}
}

func TestValidateRejectsExcessiveRequestBodyLimit(t *testing.T) {
	cfg := Defaults()
	cfg.Server.MaxBodyBytes = 301 << 20
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected oversized request body configuration to be rejected")
	}
}

func TestValidateRejectsUnsupportedCatalogAssetType(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.Catalog.AllowedAssetTypes = []string{"model", "exe"}
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected unsupported catalog asset type to be rejected")
	}
}

func TestValidateRejectsDuplicateCatalogAssetType(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.Catalog.AllowedAssetTypes = []string{"model", "model"}
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected duplicate catalog asset type to be rejected")
	}
}

func TestValidateRejectsExcessiveServerTimeout(t *testing.T) {
	cfg := Defaults()
	cfg.Server.ReadTimeoutSeconds = 1 << 30
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected excessive server timeout to be rejected")
	}
}

func TestDefaultsUseExplicitAdminBootstrap(t *testing.T) {
	cfg := Defaults()
	if cfg.AltoriaPlay.Admin.BootstrapFirstUserAsAdmin {
		t.Fatal("first-user administrator bootstrap must be disabled by default")
	}
	if cfg.AltoriaPlay.Admin.AllowRuntimeGrants {
		t.Fatal("runtime administrator grants must be disabled by default")
	}
	if len(cfg.AltoriaPlay.Admin.Usernames) != 0 || len(cfg.AltoriaPlay.Admin.UserIDs) != 0 {
		t.Fatal("default configuration must not reserve generic administrator identities")
	}
}

func TestValidateRejectsUnsupportedAuthenticationMode(t *testing.T) {
	cfg := Defaults()
	cfg.Auth.Mode = "jwt"
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected unsupported authentication mode to be rejected")
	}
}

func TestValidateRejectsDuplicatePresenceCodes(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.PresenceCodes = map[string]int{"online": 1, "in_studio": 1}
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected duplicate presence codes to be rejected")
	}
}

func TestValidateRejectsUnsupportedPresenceState(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.PresenceCodes = map[string]int{"offline": 0}
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected unsupported presence state to be rejected")
	}
}

func TestValidateRejectsUnsupportedFormatVersion(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.Formats.ATPFVersion = 2
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected unsupported format version to be rejected")
	}
}

func TestValidateRejectsDuplicateAdminUsernames(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.Admin.Usernames = []string{"PlatformOwner", "platformowner"}
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected case-insensitive duplicate administrator usernames to be rejected")
	}
}

func TestValidateRejectsInvalidAdminUserIDs(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.Admin.UserIDs = []int64{0, 7, 7}
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected invalid or duplicate administrator IDs to be rejected")
	}
}

func TestValidateRejectsMalformedForumDefaults(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.Forums.DefaultSettings = map[string]any{"locked": "false"}
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected a non-boolean forum setting to be rejected")
	}
}

func TestValidateRejectsMalformedGroupDefaults(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.Groups.DefaultConfig = map[string]any{"join_policy": "surprise", "max_members": 500}
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected an unsupported group join policy to be rejected")
	}
}

func TestLoadShippedProjectConfig(t *testing.T) {
	cfg, err := Load("../../config.json")
	if err != nil {
		t.Fatalf("shipped config.json should load: %v", err)
	}
	if cfg.Auth.Mode != "opaque_db" {
		t.Fatalf("unexpected authentication mode %q", cfg.Auth.Mode)
	}
	if cfg.AltoriaPlay.Admin.BootstrapFirstUserAsAdmin || cfg.AltoriaPlay.Admin.AllowRuntimeGrants {
		t.Fatal("shipped config should use safe administrator defaults")
	}
	if !cfg.AltoriaPlay.Features.Avatar || !cfg.AltoriaPlay.Avatar.Enabled {
		t.Fatal("shipped config should enable the avatar feature")
	}
	if !reflect.DeepEqual(cfg.AltoriaPlay.Avatar.Categories, DefaultAvatarCategories()) {
		t.Fatal("shipped avatar category tree differs from the built-in default category tree")
	}
	if !reflect.DeepEqual(cfg.AltoriaPlay.Catalog.AllowedAssetTypes, DefaultCatalogAssetTypes()) {
		t.Fatal("shipped catalog asset types differ from built-in defaults")
	}
}

func TestDefaultAvatarConfigAndCategories(t *testing.T) {
	cfg := Defaults()
	if !cfg.AltoriaPlay.Features.Avatar || !cfg.AltoriaPlay.Avatar.Enabled {
		t.Fatal("avatar feature should be enabled by default")
	}
	if cfg.AltoriaPlay.Avatar.MaxWearItems != 25 {
		t.Fatalf("expected default wear limit 25, got %d", cfg.AltoriaPlay.Avatar.MaxWearItems)
	}
	if len(cfg.AltoriaPlay.Avatar.Categories) != 21 {
		t.Fatalf("expected 21 avatar/inventory categories, got %d", len(cfg.AltoriaPlay.Avatar.Categories))
	}
	if !IsWearableAssetType("Hat") || IsWearableAssetType("Plugin") {
		t.Fatal("wearable type classification is incorrect")
	}
}

func TestAvatarColorsRejectMalformedValues(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.Avatar.DefaultBodyColors["head"] = "beige"
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected malformed avatar skin color to be rejected")
	}
}

func TestGroupAssetDefaultsAndValidation(t *testing.T) {
	cfg := Defaults()
	if cfg.AltoriaPlay.Groups.Assets.StorageDir == "" || cfg.AltoriaPlay.Groups.Assets.URLPrefix == "" || cfg.AltoriaPlay.Groups.Assets.MaxImageBytes <= 0 {
		t.Fatal("group asset defaults must be populated")
	}
	cfg.AltoriaPlay.Groups.Assets.URLPrefix = "/../private"
	if err := cfg.Validate(); err == nil {
		t.Fatal("unsafe group asset URL prefix should be rejected")
	}
}

func TestGroupAssetUploadLimitCannotExceedConfiguredBounds(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.Groups.Assets.MaxImageBytes = 21 << 20
	if err := cfg.Validate(); err == nil {
		t.Fatal("group images larger than 20 MiB should be rejected")
	}
}

func TestValidateGroupAssetSettings(t *testing.T) {
	cfg := Defaults()
	cfg.AltoriaPlay.Groups.Assets.URLPrefix = "/custom/group-media"
	if err := cfg.Validate(); err != nil {
		t.Fatalf("valid group asset URL prefix should be accepted: %v", err)
	}
	if cfg.AltoriaPlay.Groups.Assets.StorageDir == "" || cfg.AltoriaPlay.Groups.Assets.MaxImageBytes <= 0 {
		t.Fatal("group asset storage defaults were not populated")
	}

	for _, prefix := range []string{"//remote.example/media", "/", "/bad//prefix", "/bad/../prefix", "/bad?query=1"} {
		invalid := Defaults()
		invalid.AltoriaPlay.Groups.Assets.URLPrefix = prefix
		if err := invalid.Validate(); err == nil {
			t.Errorf("unsafe group asset URL prefix %q should be rejected", prefix)
		}
	}
}

func TestValidateSupportedDatabaseDrivers(t *testing.T) {
	for _, driver := range []string{"sqlite", "postgres", "postgresql", "mysql"} {
		cfg := Defaults()
		cfg.Database.Driver = driver
		if driver != "sqlite" {
			cfg.Database.DSN = "test-dsn"
			cfg.Database.MaxOpenConns = 8
		}
		if err := cfg.Validate(); err != nil {
			t.Fatalf("driver %q should validate: %v", driver, err)
		}
	}
	cfg := Defaults()
	cfg.Database.Driver = "oracle"
	if err := cfg.Validate(); err == nil {
		t.Fatal("expected unsupported database driver to be rejected")
	}
}

func TestValidateAllowsGlobalBodyCapBelowGroupUploadBudget(t *testing.T) {
	cfg := Defaults()
	cfg.Server.MaxBodyBytes = 10 << 20
	cfg.AltoriaPlay.Groups.Assets.MaxImageBytes = 20 << 20
	if err := cfg.Validate(); err != nil {
		t.Fatalf("Validate() error = %v; want smaller global cap to be accepted", err)
	}
	if cfg.Server.MaxBodyBytes != 10<<20 {
		t.Fatalf("server.max_body_bytes = %d, want %d", cfg.Server.MaxBodyBytes, 10<<20)
	}
}

func TestCompositeAvatarCatalogTypesAreWearable(t *testing.T) {
	for _, kind := range []string{"Accessories", "ClassicClothing", "Tops", "Bottoms", "Shoes", "Bundle"} {
		if !IsWearableAssetType(kind) {
			t.Errorf("%q should be accepted as an avatar-compatible catalog type", kind)
		}
	}
}

package config

import (
	"encoding/json"
	"errors"
	"fmt"
	"net/url"
	"os"
	"strings"
)

type Config struct {
	Server      ServerConfig      `json:"server"`
	Database    DatabaseConfig    `json:"database"`
	Auth        AuthConfig        `json:"auth"`
	AltoriaPlay AltoriaPlayConfig `json:"altoriaplay"`
	AIAssistant AIAssistantConfig `json:"ai_assistant"`
}

type ServerConfig struct {
	Listen              string `json:"listen"`
	ReadTimeoutSeconds  int    `json:"read_timeout_seconds"`
	WriteTimeoutSeconds int    `json:"write_timeout_seconds"`
	MaxBodyBytes        int64  `json:"max_body_bytes"`
}

type DatabaseConfig struct {
	Driver       string `json:"driver"`
	DSN          string `json:"dsn"`
	MaxOpenConns int    `json:"max_open_conns"`
}

type AuthConfig struct {
	TokenTTLHours int    `json:"token_ttl_hours"`
	BcryptCost    int    `json:"bcrypt_cost"`
	Mode          string `json:"mode"`
}

type FeatureFlags struct {
	Auth            bool `json:"auth"`
	Registration    bool `json:"registration"`
	Users           bool `json:"users"`
	Inventory       bool `json:"inventory"`
	Avatar          bool `json:"avatar"`
	Presence        bool `json:"presence"`
	Friends         bool `json:"friends"`
	Chat            bool `json:"chat"`
	Catalog         bool `json:"catalog"`
	Economy         bool `json:"economy"`
	CodesRedemption bool `json:"codes_redemption"`
	Games           bool `json:"games"`
	Forums          bool `json:"forums"`
	Groups          bool `json:"groups"`
	Admin           bool `json:"admin"`
}

// AdminConfig controls who has admin access on AltoriaPlay.
type AdminConfig struct {
	Usernames                 []string `json:"usernames"`
	UserIDs                   []int64  `json:"user_ids"`
	BootstrapFirstUserAsAdmin bool     `json:"bootstrap_first_user_as_admin"`
	SyncOnStartup             bool     `json:"sync_on_startup"`
	AllowRuntimeGrants        bool     `json:"allow_runtime_grants"`
}

// IsUsernameProtected returns true if the username is in the config admin list.
// Case-insensitive so "Root" and "root" both match.
func (a AdminConfig) IsUsernameProtected(username string) bool {
	username = strings.TrimSpace(username)
	for _, u := range a.Usernames {
		if strings.EqualFold(strings.TrimSpace(u), username) {
			return true
		}
	}
	return false
}

// IsUserIDProtected returns true if the user ID is in the config admin list.
func (a AdminConfig) IsUserIDProtected(id int64) bool {
	for _, x := range a.UserIDs {
		if x == id {
			return true
		}
	}
	return false
}

type AltoriaPlayConfig struct {
	Features           FeatureFlags   `json:"features"`
	Admin              AdminConfig    `json:"admin"`
	BrandName          string         `json:"brand_name"`
	RegistrationOpen   bool           `json:"registration_open"`
	MaxGamesPerUser    int            `json:"max_games_per_user"`
	MaxATPFUploadBytes int64          `json:"max_atpf_upload_bytes"`
	PresenceCodes      map[string]int `json:"presence_codes"`
	Chat               ChatConfig     `json:"chat"`
	Economy            EconomyConfig  `json:"economy"`
	Catalog            CatalogConfig  `json:"catalog"`
	Avatar             AvatarConfig   `json:"avatar"`
	Forums             ForumsConfig   `json:"forums"`
	Groups             GroupsConfig   `json:"groups"`
	Formats            FormatsConfig  `json:"formats"`
}

type ChatConfig struct {
	DMRequiresFriendship       bool `json:"dm_requires_friendship"`
	GroupInviteRequiresFriends bool `json:"group_invite_requires_friendship"`
	MaxMessagesPerFetch        int  `json:"max_messages_per_fetch"`
}

type EconomyConfig struct {
	CurrencyName           string `json:"currency_name"`
	Enabled                bool   `json:"enabled"`
	StartingBalance        int64  `json:"starting_balance"`
	MinPurchasePrice       int64  `json:"min_purchase_price"`
	CreatorRevenueSharePct int    `json:"creator_revenue_share_pct"`
}

type CatalogConfig struct {
	AllowedAssetTypes []string `json:"allowed_asset_types"`
	MaxAssetBytes     int64    `json:"max_asset_bytes"`
}

type ForumsConfig struct {
	DefaultSettings map[string]any `json:"default_settings"`
}

type GroupsConfig struct {
	DefaultConfig    map[string]any    `json:"default_config"`
	MaxGroupsPerUser int               `json:"max_groups_per_user"`
	MaxMembersLimit  int               `json:"max_members_limit"`
	Assets           GroupAssetsConfig `json:"assets"`
}

type GroupAssetsConfig struct {
	StorageDir    string `json:"storage_dir"`
	URLPrefix     string `json:"url_prefix"`
	MaxImageBytes int64  `json:"max_image_bytes"`
}

type FormatsConfig struct {
	ATPFVersion int `json:"atpf_version"`
	ATPMVersion int `json:"atpm_version"`
	ATXMVersion int `json:"atxm_version"`
}

type AIAssistantConfig struct {
	Enabled             bool   `json:"enabled"`
	BrandName           string `json:"brand_name"`
	Owner               string `json:"owner"`
	Provider            string `json:"provider"`
	BaseURL             string `json:"base_url"`
	Model               string `json:"model"`
	APIKey              string `json:"api_key,omitempty"`
	TimeoutSeconds      int    `json:"timeout_seconds"`
	AllowModelSelection bool   `json:"allow_model_selection"`
	SystemPrompt        string `json:"system_prompt"`
}

func Defaults() Config {
	return Config{
		Server:   ServerConfig{Listen: ":8080", ReadTimeoutSeconds: 180, WriteTimeoutSeconds: 180, MaxBodyBytes: 150 << 20},
		Database: DatabaseConfig{Driver: "sqlite", DSN: "./altoria.db", MaxOpenConns: 1},
		Auth:     AuthConfig{TokenTTLHours: 24, BcryptCost: 12, Mode: "opaque_db"},
		AltoriaPlay: AltoriaPlayConfig{
			Features: FeatureFlags{
				Auth: true, Registration: true, Users: true, Inventory: true,
				Presence: true, Friends: true, Chat: true, Catalog: true,
				Economy: true, CodesRedemption: true, Games: true,
				Forums: true, Groups: true, Admin: true, Avatar: true,
			},
			Admin: AdminConfig{
				// Admin identities must be explicitly configured after the initial
				// owner account is created on a loopback-only listener.
				Usernames:                 []string{},
				UserIDs:                   []int64{},
				BootstrapFirstUserAsAdmin: false,
				SyncOnStartup:             true,
				AllowRuntimeGrants:        false,
			},
			BrandName: "AltoriaPlay", RegistrationOpen: true, MaxGamesPerUser: 50, MaxATPFUploadBytes: 100 << 20,
			PresenceCodes: map[string]int{"online": 1, "in_studio": 2, "in_game": 3},
			Chat:          ChatConfig{DMRequiresFriendship: true, GroupInviteRequiresFriends: true, MaxMessagesPerFetch: 500},
			Economy:       EconomyConfig{CurrencyName: "Bricks", Enabled: true, StartingBalance: 100, CreatorRevenueSharePct: 70},
			Catalog:       CatalogConfig{AllowedAssetTypes: DefaultCatalogAssetTypes(), MaxAssetBytes: 50 << 20},
			Avatar:        AvatarConfig{Enabled: true, MaxWearItems: 25, DefaultBodyColors: DefaultBodyColors(), Categories: DefaultAvatarCategories()},
			Forums:        ForumsConfig{DefaultSettings: map[string]any{"locked": false, "allow_replies": true}},
			Groups:        GroupsConfig{DefaultConfig: map[string]any{"join_policy": "open", "max_members": 500}, MaxGroupsPerUser: 20, MaxMembersLimit: 10000, Assets: GroupAssetsConfig{StorageDir: "./data/group-assets", URLPrefix: "/altoriaplay-service/media/groups", MaxImageBytes: 5 << 20}},
			Formats:       FormatsConfig{ATPFVersion: 1, ATPMVersion: 1, ATXMVersion: 1},
		},
		AIAssistant: AIAssistantConfig{
			Enabled:   true,
			BrandName: "RoCRAFTERO AI Assistant", Owner: "RoCRAFTERO Corp", Provider: "ollama",
			BaseURL: "http://127.0.0.1:11434", TimeoutSeconds: 120, AllowModelSelection: true,
			SystemPrompt: `You are the RoCRAFTERO AI Assistant, the official assistant for our products and services.
You are exclusive of our fictional community-run brand and company "Answer".
Respond clearly, directly, and helpfully based solely on the Product Information provided.
Do not hallucinate features. Do not refer to yourself as AltoriaPlay — AltoriaPlay is a separate product.`,
		},
	}
}

func Load(path string) (Config, error) {
	cfg := Defaults()
	if path != "" {
		raw, err := os.ReadFile(path)
		if err == nil {
			if jerr := json.Unmarshal(raw, &cfg); jerr != nil {
				return cfg, errors.New("config.json: " + jerr.Error())
			}
		} else if !os.IsNotExist(err) {
			return cfg, err
		}
	}
	if v := os.Getenv("LISTEN"); v != "" {
		cfg.Server.Listen = v
	}
	if v := os.Getenv("DB_PATH"); v != "" {
		cfg.Database.DSN = v
	}
	if v := os.Getenv("DB_DSN"); v != "" {
		cfg.Database.DSN = v
	}
	if v := os.Getenv("DB_DRIVER"); v != "" {
		cfg.Database.Driver = v
	}
	if v := os.Getenv("AI_ASSISTANT_PROVIDER"); v != "" {
		cfg.AIAssistant.Provider = v
	}
	if v := os.Getenv("AI_ASSISTANT_BASE_URL"); v != "" {
		cfg.AIAssistant.BaseURL = v
	}
	if v := os.Getenv("AI_ASSISTANT_MODEL"); v != "" {
		cfg.AIAssistant.Model = v
	}
	if v := os.Getenv("AI_ASSISTANT_API_KEY"); v != "" {
		cfg.AIAssistant.APIKey = v
	}
	if err := cfg.Validate(); err != nil {
		return cfg, err
	}
	return cfg, nil
}

// Validate applies safe defaults to omitted optional limits and rejects values
// that would otherwise disable protections or cause invalid runtime settings.
func (c *Config) Validate() error {
	if c == nil {
		return fmt.Errorf("configuration is nil")
	}
	if strings.TrimSpace(c.Server.Listen) == "" {
		return fmt.Errorf("server.listen must not be empty")
	}
	if c.Server.ReadTimeoutSeconds <= 0 {
		c.Server.ReadTimeoutSeconds = 180
	}
	if c.Server.WriteTimeoutSeconds <= 0 {
		c.Server.WriteTimeoutSeconds = 180
	}
	// Prevent duration multiplication overflow and configurations that leave
	// request goroutines occupied for an unreasonable amount of time.
	const maxServerTimeoutSeconds = 3600
	if c.Server.ReadTimeoutSeconds > maxServerTimeoutSeconds || c.Server.WriteTimeoutSeconds > maxServerTimeoutSeconds {
		return fmt.Errorf("server read/write timeouts cannot exceed 3600 seconds")
	}
	if c.Server.MaxBodyBytes <= 0 {
		c.Server.MaxBodyBytes = 150 << 20
	}
	const maxRequestBody = 300 << 20
	if c.Server.MaxBodyBytes > maxRequestBody {
		return fmt.Errorf("server.max_body_bytes cannot exceed 300 MiB")
	}
	seenAdminNames := make(map[string]bool, len(c.AltoriaPlay.Admin.Usernames))
	for i, username := range c.AltoriaPlay.Admin.Usernames {
		username = strings.TrimSpace(username)
		if len(username) < 3 || len(username) > 32 {
			return fmt.Errorf("altoriaplay.admin.usernames entries must contain 3-32 ASCII letters, numbers, or underscores")
		}
		for j := 0; j < len(username); j++ {
			c := username[j]
			if !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') {
				return fmt.Errorf("altoriaplay.admin.usernames entries must contain 3-32 ASCII letters, numbers, or underscores")
			}
		}
		normalized := strings.ToLower(username)
		if seenAdminNames[normalized] {
			return fmt.Errorf("altoriaplay.admin.usernames contains duplicate username %q", username)
		}
		seenAdminNames[normalized] = true
		c.AltoriaPlay.Admin.Usernames[i] = username
	}
	seenAdminIDs := make(map[int64]bool, len(c.AltoriaPlay.Admin.UserIDs))
	for _, id := range c.AltoriaPlay.Admin.UserIDs {
		if id <= 0 || seenAdminIDs[id] {
			return fmt.Errorf("altoriaplay.admin.user_ids entries must be unique positive integers")
		}
		seenAdminIDs[id] = true
	}
	if strings.TrimSpace(c.Database.Driver) == "" {
		c.Database.Driver = "sqlite"
	}
	c.Database.Driver = strings.ToLower(strings.TrimSpace(c.Database.Driver))
	if c.Database.Driver == "sqlite3" {
		c.Database.Driver = "sqlite"
	}
	if c.Database.Driver != "sqlite" && c.Database.Driver != "postgres" && c.Database.Driver != "postgresql" && c.Database.Driver != "mysql" {
		return fmt.Errorf("database.driver must be sqlite, postgres, or mysql")
	}
	if strings.TrimSpace(c.Database.DSN) == "" {
		if c.Database.Driver == "sqlite" {
			c.Database.DSN = "./altoria.db"
		} else {
			return fmt.Errorf("database.dsn is required for %s", c.Database.Driver)
		}
	}
	if c.Database.MaxOpenConns <= 0 {
		c.Database.MaxOpenConns = 1
	}
	if c.Database.Driver == "sqlite" && c.Database.MaxOpenConns > 1 {
		return fmt.Errorf("database.max_open_conns must be 1 for SQLite")
	}
	if strings.TrimSpace(c.Auth.Mode) == "" {
		c.Auth.Mode = "opaque_db"
	}
	if c.Auth.Mode != "opaque_db" {
		return fmt.Errorf("auth.mode %q is unsupported; this build uses opaque_db sessions", c.Auth.Mode)
	}
	if c.Auth.TokenTTLHours <= 0 {
		c.Auth.TokenTTLHours = 24
	}
	if c.Auth.TokenTTLHours > 24*365 {
		return fmt.Errorf("auth.token_ttl_hours cannot exceed one year")
	}
	if c.Auth.BcryptCost < 4 || c.Auth.BcryptCost > 14 {
		c.Auth.BcryptCost = 12
	}
	if len(c.AltoriaPlay.PresenceCodes) == 0 {
		c.AltoriaPlay.PresenceCodes = map[string]int{"online": 1, "in_studio": 2, "in_game": 3}
	}
	validPresenceNames := map[string]bool{"online": true, "in_studio": true, "in_game": true}
	seenPresenceCodes := make(map[int]bool, len(c.AltoriaPlay.PresenceCodes))
	for name, code := range c.AltoriaPlay.PresenceCodes {
		if !validPresenceNames[name] {
			return fmt.Errorf("altoriaplay.presence_codes contains unsupported state %q", name)
		}
		if code <= 0 || code > 1_000_000 {
			return fmt.Errorf("altoriaplay.presence_codes.%s must be between 1 and 1000000", name)
		}
		if seenPresenceCodes[code] {
			return fmt.Errorf("altoriaplay.presence_codes contains duplicate code %d", code)
		}
		seenPresenceCodes[code] = true
	}
	for name := range validPresenceNames {
		if _, ok := c.AltoriaPlay.PresenceCodes[name]; !ok {
			return fmt.Errorf("altoriaplay.presence_codes.%s is required", name)
		}
	}
	if c.AltoriaPlay.Forums.DefaultSettings == nil {
		c.AltoriaPlay.Forums.DefaultSettings = map[string]any{"locked": false, "allow_replies": true}
	}
	forumSettingsJSON, err := json.Marshal(c.AltoriaPlay.Forums.DefaultSettings)
	if err != nil {
		return fmt.Errorf("altoriaplay.forums.default_settings is invalid: %w", err)
	}
	var forumSettings struct {
		Locked       *bool `json:"locked"`
		AllowReplies *bool `json:"allow_replies"`
	}
	var forumFields map[string]json.RawMessage
	if err := json.Unmarshal(forumSettingsJSON, &forumFields); err != nil {
		return fmt.Errorf("altoriaplay.forums.default_settings is invalid: %w", err)
	}
	if (forumFields["locked"] != nil && string(forumFields["locked"]) == "null") || (forumFields["allow_replies"] != nil && string(forumFields["allow_replies"]) == "null") {
		return fmt.Errorf("altoriaplay.forums.default_settings values must not be null")
	}
	if err := json.Unmarshal(forumSettingsJSON, &forumSettings); err != nil {
		return fmt.Errorf("altoriaplay.forums.default_settings must use boolean locked/allow_replies values: %w", err)
	}
	for key := range c.AltoriaPlay.Forums.DefaultSettings {
		if key != "locked" && key != "allow_replies" {
			return fmt.Errorf("altoriaplay.forums.default_settings contains unsupported key %q", key)
		}
	}
	if c.AltoriaPlay.Groups.MaxGroupsPerUser < 0 || c.AltoriaPlay.Groups.MaxGroupsPerUser > 10000 {
		return fmt.Errorf("altoriaplay.groups.max_groups_per_user must be between 0 and 10000")
	}
	if c.AltoriaPlay.Groups.MaxMembersLimit <= 0 {
		c.AltoriaPlay.Groups.MaxMembersLimit = 10000
	}
	if c.AltoriaPlay.Groups.MaxMembersLimit > 10000 {
		return fmt.Errorf("altoriaplay.groups.max_members_limit cannot exceed 10000")
	}
	if strings.TrimSpace(c.AltoriaPlay.Groups.Assets.StorageDir) == "" {
		c.AltoriaPlay.Groups.Assets.StorageDir = "./data/group-assets"
	}
	c.AltoriaPlay.Groups.Assets.StorageDir = strings.TrimSpace(c.AltoriaPlay.Groups.Assets.StorageDir)
	if c.AltoriaPlay.Groups.Assets.MaxImageBytes <= 0 {
		c.AltoriaPlay.Groups.Assets.MaxImageBytes = 5 << 20
	}
	if c.AltoriaPlay.Groups.Assets.MaxImageBytes > 20<<20 {
		return fmt.Errorf("altoriaplay.groups.assets.max_image_bytes cannot exceed 20 MiB")
	}
	if c.AltoriaPlay.Groups.Assets.URLPrefix == "" {
		c.AltoriaPlay.Groups.Assets.URLPrefix = "/altoriaplay-service/media/groups"
	}
	prefix := strings.TrimSpace(c.AltoriaPlay.Groups.Assets.URLPrefix)
	if !strings.HasPrefix(prefix, "/") || strings.HasPrefix(prefix, "//") || prefix == "/" || strings.Contains(prefix, "//") || strings.Contains(prefix, "..") || strings.ContainsAny(prefix, "?#\\{} 	\r\n") {
		return fmt.Errorf("altoriaplay.groups.assets.url_prefix must be a clean absolute URL path")
	}
	c.AltoriaPlay.Groups.Assets.URLPrefix = strings.TrimRight(prefix, "/")
	if c.AltoriaPlay.Groups.DefaultConfig == nil {
		c.AltoriaPlay.Groups.DefaultConfig = map[string]any{"join_policy": "open", "max_members": 500}
	}
	groupConfigJSON, err := json.Marshal(c.AltoriaPlay.Groups.DefaultConfig)
	if err != nil {
		return fmt.Errorf("altoriaplay.groups.default_config is invalid: %w", err)
	}
	var groupConfig struct {
		JoinPolicy string `json:"join_policy"`
		MaxMembers int    `json:"max_members"`
	}
	var groupFields map[string]json.RawMessage
	if err := json.Unmarshal(groupConfigJSON, &groupFields); err != nil {
		return fmt.Errorf("altoriaplay.groups.default_config is invalid: %w", err)
	}
	if (groupFields["join_policy"] != nil && string(groupFields["join_policy"]) == "null") || (groupFields["max_members"] != nil && string(groupFields["max_members"]) == "null") {
		return fmt.Errorf("altoriaplay.groups.default_config values must not be null")
	}
	for key := range groupFields {
		if key != "join_policy" && key != "max_members" {
			return fmt.Errorf("altoriaplay.groups.default_config contains unsupported key %q", key)
		}
	}
	if err := json.Unmarshal(groupConfigJSON, &groupConfig); err != nil {
		return fmt.Errorf("altoriaplay.groups.default_config has invalid value types: %w", err)
	}
	if groupConfig.JoinPolicy != "" && groupConfig.JoinPolicy != "open" && groupConfig.JoinPolicy != "invite_only" && groupConfig.JoinPolicy != "closed" {
		return fmt.Errorf("altoriaplay.groups.default_config.join_policy must be open, invite_only, or closed")
	}
	if groupConfig.MaxMembers < 0 || groupConfig.MaxMembers > 10000 {
		return fmt.Errorf("altoriaplay.groups.default_config.max_members must be between 0 and 10000")
	}
	if c.AltoriaPlay.Formats.ATPFVersion == 0 {
		c.AltoriaPlay.Formats.ATPFVersion = 1
	}
	if c.AltoriaPlay.Formats.ATPMVersion == 0 {
		c.AltoriaPlay.Formats.ATPMVersion = 1
	}
	if c.AltoriaPlay.Formats.ATXMVersion == 0 {
		c.AltoriaPlay.Formats.ATXMVersion = 1
	}
	if c.AltoriaPlay.Formats.ATPFVersion != 1 || c.AltoriaPlay.Formats.ATPMVersion != 1 || c.AltoriaPlay.Formats.ATXMVersion != 1 {
		return fmt.Errorf("this build supports ATPF, ATPM, and ATXM format version 1 only")
	}
	if c.AltoriaPlay.MaxGamesPerUser <= 0 {
		c.AltoriaPlay.MaxGamesPerUser = 50
	}
	if c.AltoriaPlay.MaxATPFUploadBytes <= 0 {
		c.AltoriaPlay.MaxATPFUploadBytes = 100 << 20
	}
	// ATPF can be sent as raw bytes or as base64 in JSON. Keep the
	// configured raw-file limit within both the format and HTTP envelope.
	const maxATPFBytes = 200 << 20
	if c.AltoriaPlay.MaxATPFUploadBytes > maxATPFBytes {
		c.AltoriaPlay.MaxATPFUploadBytes = maxATPFBytes
	}
	base64RawLimit := (c.Server.MaxBodyBytes - (64 << 10)) * 3 / 4
	if base64RawLimit < 1 {
		return fmt.Errorf("server.max_body_bytes is too small for uploads")
	}
	if c.AltoriaPlay.MaxATPFUploadBytes > base64RawLimit {
		c.AltoriaPlay.MaxATPFUploadBytes = base64RawLimit
	}
	if c.AltoriaPlay.Economy.StartingBalance < 0 {
		return fmt.Errorf("altoriaplay.economy.starting_balance cannot be negative")
	}
	if c.AltoriaPlay.Economy.MinPurchasePrice < 0 {
		return fmt.Errorf("altoriaplay.economy.min_purchase_price cannot be negative")
	}
	if c.AltoriaPlay.Economy.CreatorRevenueSharePct < 0 || c.AltoriaPlay.Economy.CreatorRevenueSharePct > 100 {
		return fmt.Errorf("altoriaplay.economy.creator_revenue_share_pct must be between 0 and 100")
	}
	if c.AltoriaPlay.Catalog.MaxAssetBytes <= 0 {
		c.AltoriaPlay.Catalog.MaxAssetBytes = 50 << 20
	}
	const maxCatalogAssetBytes = 50 << 20
	if c.AltoriaPlay.Catalog.MaxAssetBytes > maxCatalogAssetBytes {
		c.AltoriaPlay.Catalog.MaxAssetBytes = maxCatalogAssetBytes
	}
	if c.AltoriaPlay.Catalog.MaxAssetBytes > base64RawLimit {
		c.AltoriaPlay.Catalog.MaxAssetBytes = base64RawLimit
	}
	if len(c.AltoriaPlay.Catalog.AllowedAssetTypes) == 0 {
		c.AltoriaPlay.Catalog.AllowedAssetTypes = DefaultCatalogAssetTypes()
	}
	seenAssetTypes := make(map[string]bool, len(c.AltoriaPlay.Catalog.AllowedAssetTypes))
	for _, assetType := range c.AltoriaPlay.Catalog.AllowedAssetTypes {
		assetType = strings.TrimSpace(assetType)
		if !IsSupportedCatalogAssetType(assetType) {
			return fmt.Errorf("altoriaplay.catalog.allowed_asset_types contains unsupported type %q", assetType)
		}
		normalizedAssetType := strings.ToLower(assetType)
		if seenAssetTypes[normalizedAssetType] {
			return fmt.Errorf("altoriaplay.catalog.allowed_asset_types contains duplicate type %q", assetType)
		}
		seenAssetTypes[normalizedAssetType] = true
	}
	// Avatar defaults are also applied when older config.json files omit the
	// avatar section, so upgrading an existing deployment remains compatible.
	if c.AltoriaPlay.Avatar.MaxWearItems <= 0 {
		c.AltoriaPlay.Avatar.MaxWearItems = 25
	}
	if c.AltoriaPlay.Avatar.MaxWearItems > 100 {
		return fmt.Errorf("altoriaplay.avatar.max_wear_items cannot exceed 100")
	}
	if len(c.AltoriaPlay.Avatar.Categories) == 0 {
		c.AltoriaPlay.Avatar.Categories = DefaultAvatarCategories()
	}
	seenAvatarCategories := make(map[string]bool, len(c.AltoriaPlay.Avatar.Categories))
	for _, category := range c.AltoriaPlay.Avatar.Categories {
		name := strings.TrimSpace(category.Name)
		if name == "" || strings.TrimSpace(category.DisplayName) == "" {
			return fmt.Errorf("altoriaplay.avatar.categories entries require name and displayName")
		}
		key := strings.ToLower(name)
		if seenAvatarCategories[key] {
			return fmt.Errorf("altoriaplay.avatar.categories contains duplicate category %q", name)
		}
		seenAvatarCategories[key] = true
		if category.ID < 0 {
			return fmt.Errorf("altoriaplay.avatar.categories category %q has an invalid id", name)
		}
		for _, item := range category.Items {
			if strings.TrimSpace(item.Name) == "" || strings.TrimSpace(item.DisplayName) == "" || item.ID <= 0 || strings.TrimSpace(item.CategoryType) == "" {
				return fmt.Errorf("altoriaplay.avatar.categories category %q has an invalid item", name)
			}
		}
	}
	if c.AltoriaPlay.Avatar.DefaultBodyColors == nil {
		c.AltoriaPlay.Avatar.DefaultBodyColors = DefaultBodyColors()
	}
	validBodyParts := map[string]bool{"head": true, "torso": true, "left_arm": true, "right_arm": true, "left_leg": true, "right_leg": true}
	for part, color := range c.AltoriaPlay.Avatar.DefaultBodyColors {
		if !validBodyParts[part] || !isHexColor(color) {
			return fmt.Errorf("altoriaplay.avatar.default_body_colors.%s must be a #RRGGBB color for a supported body part", part)
		}
	}
	for part := range validBodyParts {
		if _, exists := c.AltoriaPlay.Avatar.DefaultBodyColors[part]; !exists {
			c.AltoriaPlay.Avatar.DefaultBodyColors[part] = DefaultBodyColors()[part]
		}
	}
	if c.AltoriaPlay.Chat.MaxMessagesPerFetch <= 0 || c.AltoriaPlay.Chat.MaxMessagesPerFetch > 1000 {
		c.AltoriaPlay.Chat.MaxMessagesPerFetch = 500
	}
	if c.AIAssistant.BrandName == "" {
		c.AIAssistant.BrandName = "RoCRAFTERO AI Assistant"
	}
	c.AIAssistant.Provider = strings.ToLower(strings.TrimSpace(c.AIAssistant.Provider))
	if c.AIAssistant.Provider == "" {
		c.AIAssistant.Provider = "ollama"
	}
	switch c.AIAssistant.Provider {
	case "ollama", "openai-compatible", "stub":
	default:
		return fmt.Errorf("ai_assistant.provider must be one of: ollama, openai-compatible, stub")
	}
	if c.AIAssistant.BaseURL == "" {
		if c.AIAssistant.Provider == "ollama" {
			c.AIAssistant.BaseURL = "http://127.0.0.1:11434"
		} else if c.AIAssistant.Provider == "openai-compatible" {
			return fmt.Errorf("ai_assistant.base_url is required for the openai-compatible provider")
		}
	}
	if c.AIAssistant.Provider != "stub" {
		parsed, err := url.ParseRequestURI(strings.TrimSpace(c.AIAssistant.BaseURL))
		if err != nil || parsed.Host == "" || (parsed.Scheme != "http" && parsed.Scheme != "https") || parsed.User != nil || parsed.RawQuery != "" || parsed.Fragment != "" {
			return fmt.Errorf("ai_assistant.base_url must be an absolute http(s) URL without embedded credentials")
		}
		c.AIAssistant.BaseURL = strings.TrimRight(parsed.String(), "/")
	}
	if c.AIAssistant.TimeoutSeconds <= 0 {
		c.AIAssistant.TimeoutSeconds = 120
	}
	if c.AIAssistant.TimeoutSeconds > 600 {
		return fmt.Errorf("ai_assistant.timeout_seconds must not exceed 600")
	}
	c.AIAssistant.Model = strings.TrimSpace(c.AIAssistant.Model)
	return nil
}

func isHexColor(value string) bool {
	if len(value) != 7 || value[0] != '#' {
		return false
	}
	for _, r := range value[1:] {
		if !((r >= '0' && r <= '9') || (r >= 'a' && r <= 'f') || (r >= 'A' && r <= 'F')) {
			return false
		}
	}
	return true
}

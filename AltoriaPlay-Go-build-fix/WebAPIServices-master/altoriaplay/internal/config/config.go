package config

import (
	"encoding/json"
	"errors"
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
	for _, u := range a.Usernames {
		if strings.EqualFold(u, username) {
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
	DefaultConfig map[string]any `json:"default_config"`
}

type FormatsConfig struct {
	ATPFVersion int `json:"atpf_version"`
	ATPMVersion int `json:"atpm_version"`
	ATXMVersion int `json:"atxm_version"`
}

type AIAssistantConfig struct {
	Enabled      bool   `json:"enabled"`
	BrandName    string `json:"brand_name"`
	Owner        string `json:"owner"`
	Provider     string `json:"provider"`
	SystemPrompt string `json:"system_prompt"`
}

func Defaults() Config {
	return Config{
		Server:   ServerConfig{Listen: ":8080", ReadTimeoutSeconds: 30, WriteTimeoutSeconds: 30, MaxBodyBytes: 100 << 20},
		Database: DatabaseConfig{Driver: "sqlite", DSN: "./altoria.db", MaxOpenConns: 1},
		Auth:     AuthConfig{TokenTTLHours: 24, BcryptCost: 12, Mode: "opaque_db"},
		AltoriaPlay: AltoriaPlayConfig{
			Features: FeatureFlags{
				Auth: true, Registration: true, Users: true, Inventory: true,
				Presence: true, Friends: true, Chat: true, Catalog: true,
				Economy: true, CodesRedemption: true, Games: true,
				Forums: true, Groups: true, Admin: true,
			},
			Admin: AdminConfig{
				Usernames:                 []string{"root"},
				UserIDs:                   []int64{},
				BootstrapFirstUserAsAdmin: true,
				SyncOnStartup:             true,
				AllowRuntimeGrants:        true,
			},
			BrandName: "AltoriaPlay", RegistrationOpen: true, MaxGamesPerUser: 50, MaxATPFUploadBytes: 100 << 20,
			PresenceCodes: map[string]int{"online": 1, "in_studio": 2, "in_game": 3},
			Chat:          ChatConfig{DMRequiresFriendship: true, GroupInviteRequiresFriends: true, MaxMessagesPerFetch: 500},
			Economy:       EconomyConfig{CurrencyName: "Bricks", Enabled: true, StartingBalance: 100, CreatorRevenueSharePct: 70},
			Catalog:       CatalogConfig{AllowedAssetTypes: []string{"model", "mesh", "xml", "game"}, MaxAssetBytes: 50 << 20},
			Forums:        ForumsConfig{DefaultSettings: map[string]any{"locked": false, "allow_replies": true}},
			Groups:        GroupsConfig{DefaultConfig: map[string]any{"join_policy": "open", "max_members": 500}},
			Formats:       FormatsConfig{ATPFVersion: 1, ATPMVersion: 1, ATXMVersion: 1},
		},
		AIAssistant: AIAssistantConfig{
			Enabled:   true,
			BrandName: "RoCRAFTERO AI Assistant", Owner: "RoCRAFTERO Corp", Provider: "stub",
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
	if v := os.Getenv("DB_DRIVER"); v != "" {
		cfg.Database.Driver = v
	}
	return cfg, nil
}

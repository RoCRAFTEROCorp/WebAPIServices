#!/usr/bin/env bash
# bootstrap.sh — generates the complete AltoriaPlay + RoCRAFTERO AI Assistant project as a zip.
set -euo pipefail

ROOT="altoriaplay"
rm -rf "$ROOT"
mkdir -p "$ROOT"/{cmd/server,internal/{config,store,auth,formats,handlers},studio/src/{render,formats,publish,tools}}

########################################################################
# config.json
########################################################################
cat > "$ROOT/config.json" <<'EOF_JSON'
{
  "server": { "listen": ":8080", "read_timeout_seconds": 30, "write_timeout_seconds": 30, "max_body_bytes": 104857600 },
  "database": { "driver": "sqlite", "dsn": "./altoria.db", "max_open_conns": 1 },
  "auth": { "token_ttl_hours": 24, "bcrypt_cost": 12, "mode": "opaque_db" },
  "altoriaplay": {
    "brand_name": "AltoriaPlay",
    "registration_open": true,
    "max_games_per_user": 50,
    "max_atpf_upload_bytes": 104857600,
    "presence_codes": { "online": 1, "in_studio": 2, "in_game": 3 },
    "chat": { "dm_requires_friendship": true, "group_invite_requires_friendship": true, "max_messages_per_fetch": 500 },
    "economy": { "currency_name": "Bricks", "enabled": true, "starting_balance": 100, "min_purchase_price": 0, "creator_revenue_share_pct": 70 },
    "catalog": { "allowed_asset_types": ["model", "mesh", "xml", "game"], "max_asset_bytes": 52428800 },
    "forums": { "default_settings": { "locked": false, "allow_replies": true } },
    "groups": { "default_config": { "join_policy": "open", "max_members": 500 } },
    "formats": { "atpf_version": 1, "atpm_version": 1, "atxm_version": 1 }
  },
  "ai_assistant": {
    "brand_name": "RoCRAFTERO AI Assistant",
    "owner": "RoCRAFTERO Corp",
    "provider": "stub",
    "system_prompt": "You are the RoCRAFTERO AI Assistant, the official assistant for our products and services. You are exclusive of our fictional community-run brand and company \"Answer\". Respond clearly, directly, and helpfully based solely on the Product Information provided. Do not hallucinate features. Do not refer to yourself as AltoriaPlay — AltoriaPlay is a separate product."
  }
}
EOF_JSON

########################################################################
# go.mod
########################################################################
cat > "$ROOT/go.mod" <<'EOF_GO'
module altoriaplay

go 1.22

require (
	github.com/golang-jwt/jwt/v5 v5.2.1
	golang.org/x/crypto v0.24.0
	modernc.org/sqlite v1.30.0
)
EOF_GO

########################################################################
# internal/config/config.go
########################################################################
cat > "$ROOT/internal/config/config.go" <<'EOF_GO'
package config

import (
	"encoding/json"
	"errors"
	"os"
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

type AltoriaPlayConfig struct {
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
	if v := os.Getenv("LISTEN"); v != "" { cfg.Server.Listen = v }
	if v := os.Getenv("DB_PATH"); v != "" { cfg.Database.DSN = v }
	if v := os.Getenv("DB_DRIVER"); v != "" { cfg.Database.Driver = v }
	return cfg, nil
}
EOF_GO

########################################################################
# internal/store/store.go
########################################################################
cat > "$ROOT/internal/store/store.go" <<'EOF_GO'
package store

import (
	"database/sql"
	"fmt"
	"time"

	_ "modernc.org/sqlite"
)

type Store struct{ DB *sql.DB }

func Open(dsn string) (*Store, error) {
	return OpenWithConfig(DatabaseConfig{Driver: "sqlite", DSN: dsn, MaxOpenConns: 1})
}

type DatabaseConfig struct {
	Driver       string
	DSN          string
	MaxOpenConns int
}

func OpenWithConfig(d DatabaseConfig) (*Store, error) {
	var driver, dsn string
	switch d.Driver {
	case "sqlite":
		driver = "sqlite"
		dsn = d.DSN + "?_pragma=foreign_keys(1)&_pragma=journal_mode(WAL)"
	case "postgres", "pgx":
		driver = "pgx"
		dsn = d.DSN
	case "mysql":
		driver = "mysql"
		dsn = d.DSN
	default:
		return nil, fmt.Errorf("unsupported driver %q", d.Driver)
	}
	db, err := sql.Open(driver, dsn)
	if err != nil { return nil, err }
	if d.MaxOpenConns > 0 { db.SetMaxOpenConns(d.MaxOpenConns) }
	s := &Store{DB: db}
	return s, s.migrate()
}

func (s *Store) Close() error { return s.DB.Close() }

func (s *Store) migrate() error {
	stmts := []string{
		`CREATE TABLE IF NOT EXISTS users (
			id INTEGER PRIMARY KEY AUTOINCREMENT, username TEXT UNIQUE NOT NULL, email TEXT UNIQUE NOT NULL,
			password_hash TEXT NOT NULL, display_name TEXT NOT NULL DEFAULT '', bio TEXT NOT NULL DEFAULT '',
			avatar_url TEXT NOT NULL DEFAULT '', presence INTEGER NOT NULL DEFAULT 1,
			is_admin INTEGER NOT NULL DEFAULT 0, created_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS tokens (token TEXT PRIMARY KEY,
			user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE, expires_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS wallets (user_id INTEGER PRIMARY KEY REFERENCES users(id) ON DELETE CASCADE,
			bricks INTEGER NOT NULL DEFAULT 0)`,
		`CREATE TABLE IF NOT EXISTS catalog_items (
			id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, description TEXT NOT NULL DEFAULT '',
			price_bricks INTEGER NOT NULL DEFAULT 0, asset_type TEXT NOT NULL, asset_blob BLOB,
			creator_id INTEGER NOT NULL REFERENCES users(id), published INTEGER NOT NULL DEFAULT 1,
			created_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS user_inventory (
			id INTEGER PRIMARY KEY AUTOINCREMENT, user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
			catalog_item_id INTEGER NOT NULL REFERENCES catalog_items(id), acquired_at INTEGER NOT NULL,
			equipped INTEGER NOT NULL DEFAULT 0)`,
		`CREATE TABLE IF NOT EXISTS friends (
			user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
			friend_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
			created_at INTEGER NOT NULL, PRIMARY KEY (user_id, friend_id))`,
		`CREATE TABLE IF NOT EXISTS friend_requests (
			id INTEGER PRIMARY KEY AUTOINCREMENT, from_user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
			to_user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
			status TEXT NOT NULL DEFAULT 'pending', created_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS games (
			id INTEGER PRIMARY KEY AUTOINCREMENT, owner_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
			name TEXT NOT NULL, description TEXT NOT NULL DEFAULT '', atpf_blob BLOB,
			published INTEGER NOT NULL DEFAULT 0, created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS forums (
			id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, description TEXT NOT NULL DEFAULT '',
			settings_json TEXT NOT NULL DEFAULT '{}', created_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS forum_posts (
			id INTEGER PRIMARY KEY AUTOINCREMENT, forum_id INTEGER NOT NULL REFERENCES forums(id) ON DELETE CASCADE,
			author_id INTEGER NOT NULL REFERENCES users(id), title TEXT NOT NULL, body TEXT NOT NULL,
			created_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS forum_replies (
			id INTEGER PRIMARY KEY AUTOINCREMENT, post_id INTEGER NOT NULL REFERENCES forum_posts(id) ON DELETE CASCADE,
			author_id INTEGER NOT NULL REFERENCES users(id), body TEXT NOT NULL, created_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS groups (
			id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, description TEXT NOT NULL DEFAULT '',
			owner_id INTEGER NOT NULL REFERENCES users(id), config_json TEXT NOT NULL DEFAULT '{}',
			created_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS group_members (
			group_id INTEGER NOT NULL REFERENCES groups(id) ON DELETE CASCADE,
			user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
			role TEXT NOT NULL DEFAULT 'member', PRIMARY KEY (group_id, user_id))`,
		`CREATE TABLE IF NOT EXISTS chats (
			id INTEGER PRIMARY KEY AUTOINCREMENT, kind TEXT NOT NULL, name TEXT NOT NULL DEFAULT '',
			created_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS chat_members (
			chat_id INTEGER NOT NULL REFERENCES chats(id) ON DELETE CASCADE,
			user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
			PRIMARY KEY (chat_id, user_id))`,
		`CREATE TABLE IF NOT EXISTS messages (
			id INTEGER PRIMARY KEY AUTOINCREMENT, chat_id INTEGER NOT NULL REFERENCES chats(id) ON DELETE CASCADE,
			sender_id INTEGER NOT NULL REFERENCES users(id), body TEXT NOT NULL, created_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS transactions (
			id INTEGER PRIMARY KEY AUTOINCREMENT, user_id INTEGER NOT NULL REFERENCES users(id),
			amount INTEGER NOT NULL, kind TEXT NOT NULL, description TEXT NOT NULL DEFAULT '',
			created_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS redemption_codes (
			id INTEGER PRIMARY KEY AUTOINCREMENT, code TEXT UNIQUE NOT NULL,
			catalog_item_id INTEGER NOT NULL REFERENCES catalog_items(id),
			max_uses INTEGER NOT NULL DEFAULT 1, uses INTEGER NOT NULL DEFAULT 0)`,
		`CREATE TABLE IF NOT EXISTS platform_settings (key TEXT PRIMARY KEY, value TEXT NOT NULL)`,
	}
	for _, q := range stmts {
		if _, err := s.DB.Exec(q); err != nil { return err }
	}
	_, _ = s.DB.Exec(`INSERT OR IGNORE INTO platform_settings(key,value) VALUES
		('bricks_name','Bricks'),('economy_enabled','true'),('registration_open','true'),('max_places_per_user','50')`)
	_, _ = s.DB.Exec(`INSERT OR IGNORE INTO forums(id,name,description,settings_json,created_at)
		VALUES (1,'Announcements','Official AltoriaPlay news','{"locked":false}',?)`, time.Now().Unix())
	return nil
}

func (s *Store) SeedFromConfig(ap BrandConfig) error {
	tx, _ := s.DB.Begin()
	defer tx.Rollback()
	seeds := map[string]string{
		"brand_name":            ap.BrandName,
		"registration_open":     boolStr(ap.RegistrationOpen),
		"max_places_per_user":   itoa(int64(ap.MaxGamesPerUser)),
		"bricks_name":           ap.CurrencyName,
		"economy_enabled":       boolStr(ap.EconomyEnabled),
		"starting_balance":      itoa(ap.StartingBalance),
		"creator_revenue_share": itoa(int64(ap.CreatorRevenueSharePct)),
	}
	for k, v := range seeds {
		_, _ = tx.Exec(`INSERT OR IGNORE INTO platform_settings(key,value) VALUES(?,?)`, k, v)
	}
	return tx.Commit()
}

type BrandConfig struct {
	BrandName              string
	RegistrationOpen       bool
	MaxGamesPerUser        int
	CurrencyName           string
	EconomyEnabled         bool
	StartingBalance        int64
	CreatorRevenueSharePct int
}

func itoa(n int64) string {
	if n == 0 { return "0" }
	neg := n < 0
	if neg { n = -n }
	b := [20]byte{}
	i := len(b)
	for n > 0 { i--; b[i] = byte('0' + n%10); n /= 10 }
	if neg { i--; b[i] = '-' }
	return string(b[i:])
}

func boolStr(b bool) string {
	if b { return "true" }
	return "false"
}
EOF_GO

########################################################################
# internal/store/models.go
########################################################################
cat > "$ROOT/internal/store/models.go" <<'EOF_GO'
package store

type User struct {
	ID          int64  `json:"id"`
	Username    string `json:"username"`
	Email       string `json:"email,omitempty"`
	DisplayName string `json:"display_name"`
	Bio         string `json:"bio"`
	AvatarURL   string `json:"avatar_url"`
	Presence    int    `json:"presence"`
	IsAdmin     bool   `json:"is_admin"`
	CreatedAt   int64  `json:"created_at"`
}

type CatalogItem struct {
	ID          int64  `json:"id"`
	Name        string `json:"name"`
	Description string `json:"description"`
	PriceBricks int64  `json:"price_bricks"`
	AssetType   string `json:"asset_type"`
	CreatorID   int64  `json:"creator_id"`
	Published   bool   `json:"published"`
	CreatedAt   int64  `json:"created_at"`
}

type Game struct {
	ID          int64  `json:"id"`
	OwnerID     int64  `json:"owner_id"`
	Name        string `json:"name"`
	Description string `json:"description"`
	Published   bool   `json:"published"`
	CreatedAt   int64  `json:"created_at"`
	UpdatedAt   int64  `json:"updated_at"`
}
EOF_GO

########################################################################
# internal/auth/auth.go
########################################################################
cat > "$ROOT/internal/auth/auth.go" <<'EOF_GO'
package auth

import (
	"crypto/rand"
	"database/sql"
	"encoding/hex"
	"errors"
	"time"

	"altoriaplay/internal/store"
)

type Manager struct {
	secret string
	ttl    time.Duration
}

func New(secret string, ttl time.Duration) *Manager { return &Manager{secret, ttl} }

func (m *Manager) Issue(st *store.Store, userID int64) (string, error) {
	b := make([]byte, 32)
	if _, err := rand.Read(b); err != nil { return "", err }
	tok := hex.EncodeToString(b)
	_, err := st.DB.Exec(`INSERT INTO tokens(token,user_id,expires_at) VALUES(?,?,?)`,
		tok, userID, time.Now().Add(m.ttl).Unix())
	return tok, err
}

func (m *Manager) Resolve(st *store.Store, tok string) (int64, error) {
	var uid, exp int64
	err := st.DB.QueryRow(`SELECT user_id,expires_at FROM tokens WHERE token=?`, tok).Scan(&uid, &exp)
	if err == sql.ErrNoRows { return 0, errors.New("invalid token") }
	if err != nil { return 0, err }
	if time.Now().Unix() > exp {
		_, _ = st.DB.Exec(`DELETE FROM tokens WHERE token=?`, tok)
		return 0, errors.New("token expired")
	}
	return uid, nil
}

func (m *Manager) Revoke(st *store.Store, tok string) error {
	_, err := st.DB.Exec(`DELETE FROM tokens WHERE token=?`, tok)
	return err
}
EOF_GO

########################################################################
# internal/formats/atpf.go
########################################################################
cat > "$ROOT/internal/formats/atpf.go" <<'EOF_GO'
package formats

import (
	"bytes"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"encoding/xml"
	"errors"
	"fmt"
)

const (
	MagicATPF = "ATPF"
	MagicATPM = "ATPM"
	FormatVer = 1
)

type ATDocument struct {
	Name          string         `json:"name"`
	EngineVersion string         `json:"engine_version"`
	World         map[string]any `json:"world,omitempty"`
	Instances     []Instance     `json:"instances"`
	Assets        []Asset        `json:"assets,omitempty"`
}

type Instance struct {
	Class      string         `json:"class"`
	Name       string         `json:"name"`
	Transform  []float64      `json:"transform"`
	Properties map[string]any `json:"properties,omitempty"`
}

type Asset struct {
	Kind    string `json:"kind"`
	ID      string `json:"id"`
	DataB64 string `json:"data_b64,omitempty"`
}

func EncodeATPF(doc *ATDocument, binaryTail []byte) ([]byte, error) {
	j, err := json.Marshal(doc)
	if err != nil { return nil, err }
	var buf bytes.Buffer
	buf.WriteString(MagicATPF)
	_ = binary.Write(&buf, binary.LittleEndian, uint32(FormatVer))
	_ = binary.Write(&buf, binary.LittleEndian, uint32(len(j)))
	buf.Write(j)
	buf.Write(binaryTail)
	return buf.Bytes(), nil
}

func DecodeATPF(raw []byte) (*ATDocument, []byte, error) {
	if len(raw) < 12 || string(raw[:4]) != MagicATPF { return nil, nil, errors.New("not an ATPF file") }
	ver := binary.LittleEndian.Uint32(raw[4:8])
	if ver != FormatVer { return nil, nil, fmt.Errorf("unsupported ATPF version %d", ver) }
	jlen := binary.LittleEndian.Uint32(raw[8:12])
	if int(12+jlen) > len(raw) { return nil, nil, errors.New("truncated ATPF header") }
	var doc ATDocument
	if err := json.Unmarshal(raw[12:12+jlen], &doc); err != nil { return nil, nil, err }
	return &doc, raw[12+jlen:], nil
}

func ValidateATPF(raw []byte) error {
	if _, _, err := DecodeATPF(raw); err != nil { return err }
	if len(raw) > 200<<20 { return errors.New("ATPF exceeds 200 MiB limit") }
	return nil
}

func EncodeATPM(doc *ATDocument) ([]byte, error) {
	j, err := json.Marshal(doc)
	if err != nil { return nil, err }
	var buf bytes.Buffer
	buf.WriteString(MagicATPM)
	_ = binary.Write(&buf, binary.LittleEndian, uint32(FormatVer))
	_ = binary.Write(&buf, binary.LittleEndian, uint32(len(j)))
	buf.Write(j)
	return buf.Bytes(), nil
}

func DecodeATPM(raw []byte) (*ATDocument, error) {
	if len(raw) < 12 || string(raw[:4]) != MagicATPM { return nil, errors.New("not an ATPM file") }
	jlen := binary.LittleEndian.Uint32(raw[8:12])
	if int(12+jlen) > len(raw) { return nil, errors.New("truncated ATPM") }
	var doc ATDocument
	if err := json.Unmarshal(raw[12:12+jlen], &doc); err != nil { return nil, err }
	return &doc, nil
}

type atxmRoot struct {
	XMLName xml.Name `xml:"altoria"`
	Format  string   `xml:"format,attr"`
	Version int      `xml:"version,attr"`
	JSON    string   `xml:"payload"`
}

func EncodeATXM(doc *ATDocument) ([]byte, error) {
	j, err := json.Marshal(doc)
	if err != nil { return nil, err }
	root := atxmRoot{Format: "atxm", Version: FormatVer, JSON: base64.StdEncoding.EncodeToString(j)}
	out, err := xml.MarshalIndent(root, "", "  ")
	if err != nil { return nil, err }
	return append([]byte(xml.Header), out...), nil
}

func DecodeATXM(raw []byte) (*ATDocument, error) {
	var root atxmRoot
	if err := xml.Unmarshal(raw, &root); err != nil { return nil, err }
	if root.Format != "atxm" { return nil, errors.New("not an ATXM file") }
	j, err := base64.StdEncoding.DecodeString(root.JSON)
	if err != nil { return nil, err }
	var doc ATDocument
	if err := json.Unmarshal(j, &doc); err != nil { return nil, err }
	return &doc, nil
}

func ValidateAsset(kind, b64 string) ([]byte, error) {
	if b64 == "" { return nil, nil }
	raw, err := base64.StdEncoding.DecodeString(b64)
	if err != nil { return nil, errors.New("asset_data_b64 must be base64") }
	switch kind {
	case "model", "mesh":
		if _, err := DecodeATPM(raw); err != nil { return nil, err }
	case "xml":
		if _, err := DecodeATXM(raw); err != nil { return nil, err }
	case "game":
		if err := ValidateATPF(raw); err != nil { return nil, err }
	default:
		return nil, errors.New("unknown asset_type")
	}
	return raw, nil
}
EOF_GO

########################################################################
# internal/handlers/common.go
########################################################################
cat > "$ROOT/internal/handlers/common.go" <<'EOF_GO'
package handlers

import (
	"encoding/json"
	"errors"
	"net/http"
	"strconv"
	"strings"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func writeJSON(w http.ResponseWriter, status int, v any) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(v)
}

func errJSON(w http.ResponseWriter, status int, msg string) {
	writeJSON(w, status, map[string]any{"error": msg})
}

func ok(w http.ResponseWriter, v any) { writeJSON(w, 200, map[string]any{"ok": true, "data": v}) }

func bearer(r *http.Request) string {
	h := r.Header.Get("Authorization")
	if strings.HasPrefix(h, "Bearer ") { return strings.TrimPrefix(h, "Bearer ") }
	return ""
}

func requireAuth(st *store.Store, am *auth.Manager, w http.ResponseWriter, r *http.Request) (int64, bool) {
	uid, err := am.Resolve(st, bearer(r))
	if err != nil {
		errJSON(w, http.StatusUnauthorized, "authentication required")
		return 0, false
	}
	return uid, true
}

func pathInt(r *http.Request, name string) (int64, error) {
	s := r.PathValue(name)
	if s == "" { return 0, errors.New("missing path param") }
	return strconv.ParseInt(s, 10, 64)
}

func decode(r *http.Request, v any) error { return json.NewDecoder(r.Body).Decode(v) }

func itoa(n int64) string {
	if n == 0 { return "0" }
	neg := n < 0
	if neg { n = -n }
	b := [20]byte{}
	i := len(b)
	for n > 0 { i--; b[i] = byte('0' + n%10); n /= 10 }
	if neg { i--; b[i] = '-' }
	return string(b[i:])
}

func isAdmin(st *store.Store, uid int64) bool {
	var a int
	return st.DB.QueryRow(`SELECT is_admin FROM users WHERE id=?`, uid).Scan(&a) == nil && a == 1
}

func userExists(st *store.Store, id int64) bool {
	var x int
	return st.DB.QueryRow(`SELECT 1 FROM users WHERE id=?`, id).Scan(&x) == nil
}

func areFriends(st *store.Store, a, b int64) bool {
	var x int
	return st.DB.QueryRow(`SELECT 1 FROM friends WHERE user_id=? AND friend_id=?`, a, b).Scan(&x) == nil
}

func inChat(st *store.Store, cid, uid int64) bool {
	var x int
	return st.DB.QueryRow(`SELECT 1 FROM chat_members WHERE chat_id=? AND user_id=?`, cid, uid).Scan(&x) == nil
}

func scanUser(st *store.Store, uid int64) (store.User, error) {
	var u store.User
	err := st.DB.QueryRow(
		`SELECT id,username,email,display_name,bio,avatar_url,presence,is_admin,created_at
		 FROM users WHERE id=?`, uid,
	).Scan(&u.ID, &u.Username, &u.Email, &u.DisplayName, &u.Bio, &u.AvatarURL, &u.Presence, &u.IsAdmin, &u.CreatedAt)
	return u, err
}
EOF_GO

########################################################################
# internal/handlers/assistant.go
########################################################################
cat > "$ROOT/internal/handlers/assistant.go" <<'EOF_GO'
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
EOF_GO

########################################################################
# internal/handlers/auth.go
########################################################################
cat > "$ROOT/internal/handlers/auth.go" <<'EOF_GO'
package handlers

import (
	"database/sql"
	"net/http"
	"strings"
	"time"

	"golang.org/x/crypto/bcrypt"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

type creds struct {
	Username string `json:"username"`
	Email    string `json:"email"`
	Password string `json:"password"`
}

func Register(st *store.Store, am *auth.Manager, bcryptCost, startingBalance int64) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var c creds
		if err := decode(r, &c); err != nil { errJSON(w, 400, "invalid JSON body"); return }
		c.Username = strings.TrimSpace(c.Username)
		if len(c.Username) < 3 || len(c.Password) < 6 || !strings.Contains(c.Email, "@") {
			errJSON(w, 400, "username>=3, password>=6, valid email required"); return
		}
		var open string
		_ = st.DB.QueryRow(`SELECT value FROM platform_settings WHERE key='registration_open'`).Scan(&open)
		if open == "false" { errJSON(w, 403, "registration is currently closed"); return }
		hash, _ := bcrypt.GenerateFromPassword([]byte(c.Password), int(bcryptCost))
		res, err := st.DB.Exec(
			`INSERT INTO users(username,email,password_hash,display_name,created_at) VALUES(?,?,?,?,?)`,
			c.Username, c.Email, string(hash), c.Username, time.Now().Unix())
		if err != nil { errJSON(w, 409, "username or email already exists"); return }
		uid, _ := res.LastInsertId()
		_, _ = st.DB.Exec(`INSERT INTO wallets(user_id,bricks) VALUES(?,?)`, uid, startingBalance)
		tok, _ := am.Issue(st, uid)
		ok(w, map[string]any{"user_id": uid, "token": tok})
	}
}

func Login(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var c creds
		if err := decode(r, &c); err != nil { errJSON(w, 400, "invalid JSON body"); return }
		var uid int64
		var hash string
		err := st.DB.QueryRow(`SELECT id,password_hash FROM users WHERE username=? OR email=?`, c.Username, c.Username).Scan(&uid, &hash)
		if err == sql.ErrNoRows { errJSON(w, 401, "invalid credentials"); return }
		if err != nil || bcrypt.CompareHashAndPassword([]byte(hash), []byte(c.Password)) != nil {
			errJSON(w, 401, "invalid credentials"); return
		}
		tok, _ := am.Issue(st, uid)
		ok(w, map[string]any{"user_id": uid, "token": tok})
	}
}

func Logout(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		_ = am.Revoke(st, bearer(r))
		ok(w, map[string]any{"logged_out": true})
	}
}

func Me(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		u, err := scanUser(st, uid)
		if err != nil { errJSON(w, 500, "could not load user"); return }
		ok(w, u)
	}
}
EOF_GO

########################################################################
# internal/handlers/users.go
########################################################################
cat > "$ROOT/internal/handlers/users.go" <<'EOF_GO'
package handlers

import (
	"database/sql"
	"net/http"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func GetUser(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil { errJSON(w, 400, "invalid user id"); return }
		u, err := scanUser(st, id)
		if err == sql.ErrNoRows { errJSON(w, 404, "user not found"); return }
		if err != nil { errJSON(w, 500, "lookup failed"); return }
		ok(w, u)
	}
}

func UpdateMe(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		var body struct {
			DisplayName string `json:"display_name"`
			Bio         string `json:"bio"`
			AvatarURL   string `json:"avatar_url"`
		}
		if err := decode(r, &body); err != nil { errJSON(w, 400, "invalid JSON body"); return }
		_, err := st.DB.Exec(
			`UPDATE users SET display_name=COALESCE(NULLIF(?,''),display_name),
			                  bio=COALESCE(NULLIF(?,''),bio),
			                  avatar_url=COALESCE(NULLIF(?,''),avatar_url)
			 WHERE id=?`, body.DisplayName, body.Bio, body.AvatarURL, uid)
		if err != nil { errJSON(w, 500, "update failed"); return }
		u, _ := scanUser(st, uid)
		ok(w, u)
	}
}

func GetUserInventory(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil { errJSON(w, 400, "invalid user id"); return }
		rows, err := st.DB.Query(
			`SELECT ui.id, ui.catalog_item_id, ui.acquired_at, ui.equipped,
			        c.name, c.description, c.asset_type
			 FROM user_inventory ui JOIN catalog_items c ON c.id = ui.catalog_item_id
			 WHERE ui.user_id=? ORDER BY ui.acquired_at DESC`, id)
		if err != nil { errJSON(w, 500, "inventory lookup failed"); return }
		defer rows.Close()
		items := []map[string]any{}
		for rows.Next() {
			var iid, cid, at int64
			var eq int
			var name, desc, atype string
			_ = rows.Scan(&iid, &cid, &at, &eq, &name, &desc, &atype)
			items = append(items, map[string]any{
				"inventory_id": iid, "catalog_item_id": cid, "acquired_at": at,
				"equipped": eq == 1, "name": name, "description": desc, "asset_type": atype,
			})
		}
		ok(w, items)
	}
}

func SetPresence(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		var body struct{ Status int `json:"status"` }
		if err := decode(r, &body); err != nil || body.Status < 1 || body.Status > 3 {
			errJSON(w, 400, "status must be 1 (Online), 2 (In Studio), or 3 (In Game)")
			return
		}
		_, _ = st.DB.Exec(`UPDATE users SET presence=? WHERE id=?`, body.Status, uid)
		ok(w, map[string]any{"status": body.Status})
	}
}

func GetPresence(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, err := st.DB.Query(`SELECT id,username,presence FROM users`)
		if err != nil { errJSON(w, 500, "presence lookup failed"); return }
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id int64
			var un string
			var pr int
			_ = rows.Scan(&id, &un, &pr)
			out = append(out, map[string]any{"user_id": id, "username": un, "presence": pr})
		}
		ok(w, out)
	}
}
EOF_GO

########################################################################
# internal/handlers/friends.go
########################################################################
cat > "$ROOT/internal/handlers/friends.go" <<'EOF_GO'
package handlers

import (
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func ListFriends(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		rows, err := st.DB.Query(
			`SELECT u.id,u.username,u.display_name,u.presence FROM friends f
			 JOIN users u ON u.id = f.friend_id WHERE f.user_id=?`, uid)
		if err != nil { errJSON(w, 500, "friends lookup failed"); return }
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id int64
			var un, dn string
			var pr int
			_ = rows.Scan(&id, &un, &dn, &pr)
			out = append(out, map[string]any{"id": id, "username": un, "display_name": dn, "presence": pr})
		}
		ok(w, out)
	}
}

func SendFriendRequest(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		var body struct{ ToUserID int64 `json:"to_user_id"` }
		if err := decode(r, &body); err != nil || body.ToUserID == 0 || body.ToUserID == uid {
			errJSON(w, 400, "valid to_user_id required"); return
		}
		if !userExists(st, body.ToUserID) { errJSON(w, 404, "target user not found"); return }
		res, err := st.DB.Exec(
			`INSERT INTO friend_requests(from_user_id,to_user_id,status,created_at) VALUES(?,?,'pending',?)`,
			uid, body.ToUserID, time.Now().Unix())
		if err != nil { errJSON(w, 500, "could not create request"); return }
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"request_id": id})
	}
}

func ListFriendRequests(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		rows, _ := st.DB.Query(
			`SELECT fr.id, fr.from_user_id, u.username, fr.status, fr.created_at
			 FROM friend_requests fr JOIN users u ON u.id=fr.from_user_id
			 WHERE fr.to_user_id=? AND fr.status='pending'`, uid)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, from, at int64
			var un, status string
			_ = rows.Scan(&id, &from, &un, &status, &at)
			out = append(out, map[string]any{
				"id": id, "from_user_id": from, "from_username": un, "status": status, "created_at": at,
			})
		}
		ok(w, out)
	}
}

func AcceptFriendRequest(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		rid, err := pathInt(r, "id")
		if err != nil { errJSON(w, 400, "invalid request id"); return }
		var fromID, toID int64
		var status string
		err = st.DB.QueryRow(`SELECT from_user_id,to_user_id,status FROM friend_requests WHERE id=?`, rid).
			Scan(&fromID, &toID, &status)
		if err != nil || toID != uid || status != "pending" {
			errJSON(w, 400, "request not pending or not addressed to you"); return
		}
		tx, _ := st.DB.Begin()
		now := time.Now().Unix()
		_, _ = tx.Exec(`UPDATE friend_requests SET status='accepted' WHERE id=?`, rid)
		_, _ = tx.Exec(`INSERT OR IGNORE INTO friends(user_id,friend_id,created_at) VALUES(?,?,?)`, fromID, toID, now)
		_, _ = tx.Exec(`INSERT OR IGNORE INTO friends(user_id,friend_id,created_at) VALUES(?,?,?)`, toID, fromID, now)
		if err := tx.Commit(); err != nil { errJSON(w, 500, "transaction failed"); return }
		ok(w, map[string]any{"accepted": true})
	}
}

func DeclineFriendRequest(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		rid, _ := pathInt(r, "id")
		res, err := st.DB.Exec(
			`UPDATE friend_requests SET status='declined' WHERE id=? AND to_user_id=? AND status='pending'`, rid, uid)
		if err != nil { errJSON(w, 500, "failed"); return }
		n, _ := res.RowsAffected()
		if n == 0 { errJSON(w, 400, "request not pending or not yours"); return }
		ok(w, map[string]any{"declined": true})
	}
}
EOF_GO

########################################################################
# internal/handlers/catalog.go
########################################################################
cat > "$ROOT/internal/handlers/catalog.go" <<'EOF_GO'
package handlers

import (
	"database/sql"
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/formats"
	"altoriaplay/internal/store"
)

func ListCatalog(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, err := st.DB.Query(
			`SELECT id,name,description,price_bricks,asset_type,creator_id,created_at
			 FROM catalog_items WHERE published=1 ORDER BY id DESC LIMIT 200`)
		if err != nil { errJSON(w, 500, "catalog lookup failed"); return }
		defer rows.Close()
		out := []store.CatalogItem{}
		for rows.Next() {
			var c store.CatalogItem
			_ = rows.Scan(&c.ID, &c.Name, &c.Description, &c.PriceBricks, &c.AssetType, &c.CreatorID, &c.CreatedAt)
			c.Published = true
			out = append(out, c)
		}
		ok(w, out)
	}
}

func GetCatalogItem(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, _ := pathInt(r, "id")
		var c store.CatalogItem
		err := st.DB.QueryRow(
			`SELECT id,name,description,price_bricks,asset_type,creator_id,published,created_at
			 FROM catalog_items WHERE id=?`, id).
			Scan(&c.ID, &c.Name, &c.Description, &c.PriceBricks, &c.AssetType, &c.CreatorID, &c.Published, &c.CreatedAt)
		if err == sql.ErrNoRows { errJSON(w, 404, "catalog item not found"); return }
		if err != nil { errJSON(w, 500, "lookup failed"); return }
		ok(w, c)
	}
}

func CreateCatalogItem(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		var body struct {
			Name        string `json:"name"`
			Description string `json:"description"`
			PriceBricks int64  `json:"price_bricks"`
			AssetType   string `json:"asset_type"`
			AssetData   string `json:"asset_data_b64"`
		}
		if err := decode(r, &body); err != nil || body.Name == "" {
			errJSON(w, 400, "name required"); return
		}
		switch body.AssetType {
		case "model", "mesh", "xml", "game":
		default:
			errJSON(w, 400, "asset_type must be model|mesh|xml|game"); return
		}
		blob, err := formats.ValidateAsset(body.AssetType, body.AssetData)
		if err != nil { errJSON(w, 400, "invalid asset: "+err.Error()); return }
		res, err := st.DB.Exec(
			`INSERT INTO catalog_items(name,description,price_bricks,asset_type,asset_blob,creator_id,published,created_at)
			 VALUES(?,?,?,?,?,?,0,?)`,
			body.Name, body.Description, body.PriceBricks, body.AssetType, blob, uid, time.Now().Unix())
		if err != nil { errJSON(w, 500, "could not create item"); return }
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"id": id})
	}
}

func PublishCatalogItem(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		id, _ := pathInt(r, "id")
		res, err := st.DB.Exec(`UPDATE catalog_items SET published=1 WHERE id=? AND creator_id=?`, id, uid)
		if err != nil { errJSON(w, 500, "failed"); return }
		n, _ := res.RowsAffected()
		if n == 0 { errJSON(w, 404, "not found or not owned by you"); return }
		ok(w, map[string]any{"published": true})
	}
}

func PurchaseCatalogItem(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		id, _ := pathInt(r, "id")
		var price int64
		var published bool
		err := st.DB.QueryRow(`SELECT price_bricks,published FROM catalog_items WHERE id=?`, id).Scan(&price, &published)
		if err != nil || !published { errJSON(w, 404, "item not available"); return }

		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		var bal int64
		if err := tx.QueryRow(`SELECT bricks FROM wallets WHERE user_id=?`, uid).Scan(&bal); err != nil {
			_, _ = tx.Exec(`INSERT INTO wallets(user_id,bricks) VALUES(?,0)`, uid)
			bal = 0
		}
		if bal < price { errJSON(w, 400, "insufficient Bricks"); return }
		now := time.Now().Unix()
		_, _ = tx.Exec(`UPDATE wallets SET bricks = bricks - ? WHERE user_id=?`, price, uid)
		_, _ = tx.Exec(`INSERT INTO user_inventory(user_id,catalog_item_id,acquired_at) VALUES(?,?,?)`, uid, id, now)
		_, _ = tx.Exec(`INSERT INTO transactions(user_id,amount,kind,description,created_at) VALUES(?,?,?,?,?)`,
			uid, -price, "purchase", "Catalog purchase #"+itoa(id), now)
		if err := tx.Commit(); err != nil { errJSON(w, 500, "purchase failed"); return }
		ok(w, map[string]any{"purchased": id, "charged": price})
	}
}
EOF_GO

########################################################################
# internal/handlers/games.go
########################################################################
cat > "$ROOT/internal/handlers/games.go" <<'EOF_GO'
package handlers

import (
	"database/sql"
	"encoding/base64"
	"io"
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/formats"
	"altoriaplay/internal/store"
)

func ListGames(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, err := st.DB.Query(
			`SELECT id,owner_id,name,description,published,created_at,updated_at
			 FROM games WHERE published=1 ORDER BY updated_at DESC LIMIT 200`)
		if err != nil { errJSON(w, 500, "games lookup failed"); return }
		defer rows.Close()
		out := []store.Game{}
		for rows.Next() {
			var g store.Game
			_ = rows.Scan(&g.ID, &g.OwnerID, &g.Name, &g.Description, &g.Published, &g.CreatedAt, &g.UpdatedAt)
			out = append(out, g)
		}
		ok(w, out)
	}
}

func CreateGame(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		var body struct{ Name, Description string }
		if err := decode(r, &body); err != nil || body.Name == "" {
			errJSON(w, 400, "name required"); return
		}
		now := time.Now().Unix()
		res, _ := st.DB.Exec(
			`INSERT INTO games(owner_id,name,description,published,created_at,updated_at) VALUES(?,?,?,0,?,?)`,
			uid, body.Name, body.Description, now, now)
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"id": id})
	}
}

func GetGame(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, _ := pathInt(r, "id")
		var g store.Game
		err := st.DB.QueryRow(
			`SELECT id,owner_id,name,description,published,created_at,updated_at FROM games WHERE id=?`, id).
			Scan(&g.ID, &g.OwnerID, &g.Name, &g.Description, &g.Published, &g.CreatedAt, &g.UpdatedAt)
		if err == sql.ErrNoRows { errJSON(w, 404, "game not found"); return }
		if err != nil { errJSON(w, 500, "lookup failed"); return }
		ok(w, g)
	}
}

func UpdateGame(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		id, _ := pathInt(r, "id")
		var body struct{ Name, Description string }
		if err := decode(r, &body); err != nil { errJSON(w, 400, "invalid JSON body"); return }
		res, err := st.DB.Exec(
			`UPDATE games SET name=COALESCE(NULLIF(?,''),name),
			                  description=COALESCE(NULLIF(?,''),description),
			                  updated_at=? WHERE id=? AND owner_id=?`,
			body.Name, body.Description, time.Now().Unix(), id, uid)
		if err != nil { errJSON(w, 500, "update failed"); return }
		n, _ := res.RowsAffected()
		if n == 0 { errJSON(w, 404, "not found or not owned"); return }
		ok(w, map[string]any{"updated": true})
	}
}

func PublishGame(st *store.Store, am *auth.Manager, maxBytes int64) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		id, _ := pathInt(r, "id")

		var raw []byte
		ct := r.Header.Get("Content-Type")
		if ct == "application/octet-stream" || ct == "application/atpf" {
			raw, _ = io.ReadAll(io.LimitReader(r.Body, maxBytes))
		} else {
			var body struct{ AtpfB64 string `json:"atpf_b64"` }
			if err := decode(r, &body); err != nil || body.AtpfB64 == "" {
				errJSON(w, 400, `provide raw .ATPF body or {"atpf_b64":"..."}`)
				return
			}
			raw, _ = base64.StdEncoding.DecodeString(body.AtpfB64)
			if int64(len(raw)) > maxBytes { errJSON(w, 413, "ATPF exceeds allowed size"); return }
		}
		if err := formats.ValidateATPF(raw); err != nil {
			errJSON(w, 400, "invalid .ATPF: "+err.Error()); return
		}
		res, err := st.DB.Exec(
			`UPDATE games SET atpf_blob=?, published=1, updated_at=? WHERE id=? AND owner_id=?`,
			raw, time.Now().Unix(), id, uid)
		if err != nil { errJSON(w, 500, "publish failed"); return }
		n, _ := res.RowsAffected()
		if n == 0 { errJSON(w, 404, "not found or not owned"); return }
		ok(w, map[string]any{"published": true, "bytes": len(raw)})
	}
}

func DownloadGame(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, _ := pathInt(r, "id")
		var blob []byte
		var published bool
		err := st.DB.QueryRow(`SELECT atpf_blob,published FROM games WHERE id=?`, id).Scan(&blob, &published)
		if err != nil || !published || blob == nil {
			errJSON(w, 404, "game not published"); return
		}
		w.Header().Set("Content-Type", "application/atpf")
		w.Header().Set("Content-Disposition", "attachment; filename=place.atpf")
		_, _ = w.Write(blob)
	}
}
EOF_GO

########################################################################
# internal/handlers/forums.go
########################################################################
cat > "$ROOT/internal/handlers/forums.go" <<'EOF_GO'
package handlers

import (
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func ListForums(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, _ := st.DB.Query(`SELECT id,name,description,settings_json,created_at FROM forums`)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, at int64
			var n, d, s string
			_ = rows.Scan(&id, &n, &d, &s, &at)
			out = append(out, map[string]any{"id": id, "name": n, "description": d, "settings": s, "created_at": at})
		}
		ok(w, out)
	}
}

func CreateForum(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		if !isAdmin(st, uid) { errJSON(w, 403, "admin only"); return }
		var body struct{ Name, Description string }
		if err := decode(r, &body); err != nil || body.Name == "" { errJSON(w, 400, "name required"); return }
		res, _ := st.DB.Exec(`INSERT INTO forums(name,description,settings_json,created_at) VALUES(?,?,'{}',?)`,
			body.Name, body.Description, time.Now().Unix())
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"id": id})
	}
}

func ListPosts(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		fid, _ := pathInt(r, "id")
		rows, _ := st.DB.Query(
			`SELECT p.id,p.author_id,u.username,p.title,p.body,p.created_at
			 FROM forum_posts p JOIN users u ON u.id=p.author_id
			 WHERE p.forum_id=? ORDER BY p.created_at DESC LIMIT 200`, fid)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, aid, at int64
			var un, t, b string
			_ = rows.Scan(&id, &aid, &un, &t, &b, &at)
			out = append(out, map[string]any{"id": id, "author_id": aid, "author": un, "title": t, "body": b, "created_at": at})
		}
		ok(w, out)
	}
}

func CreatePost(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		fid, _ := pathInt(r, "id")
		var body struct{ Title, Body string }
		if err := decode(r, &body); err != nil || body.Title == "" || body.Body == "" {
			errJSON(w, 400, "title and body required"); return
		}
		res, _ := st.DB.Exec(`INSERT INTO forum_posts(forum_id,author_id,title,body,created_at) VALUES(?,?,?,?,?)`,
			fid, uid, body.Title, body.Body, time.Now().Unix())
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"id": id})
	}
}

func CreateReply(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		pid, _ := pathInt(r, "id")
		var body struct{ Body string `json:"body"` }
		if err := decode(r, &body); err != nil || body.Body == "" {
			errJSON(w, 400, "body required"); return
		}
		res, _ := st.DB.Exec(`INSERT INTO forum_replies(post_id,author_id,body,created_at) VALUES(?,?,?,?)`,
			pid, uid, body.Body, time.Now().Unix())
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"id": id})
	}
}

func UpdateForumSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		if !isAdmin(st, uid) { errJSON(w, 403, "admin only"); return }
		fid, _ := pathInt(r, "id")
		var body struct{ SettingsJSON string `json:"settings_json"` }
		if err := decode(r, &body); err != nil || body.SettingsJSON == "" {
			errJSON(w, 400, "settings_json required"); return
		}
		_, _ = st.DB.Exec(`UPDATE forums SET settings_json=? WHERE id=?`, body.SettingsJSON, fid)
		ok(w, map[string]any{"updated": true})
	}
}
EOF_GO

########################################################################
# internal/handlers/groups.go
########################################################################
cat > "$ROOT/internal/handlers/groups.go" <<'EOF_GO'
package handlers

import (
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func ListGroups(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, _ := st.DB.Query(`SELECT id,name,description,owner_id,config_json,created_at FROM groups LIMIT 200`)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, owner, at int64
			var n, d, cfg string
			_ = rows.Scan(&id, &n, &d, &owner, &cfg, &at)
			out = append(out, map[string]any{"id": id, "name": n, "description": d, "owner_id": owner, "config": cfg})
		}
		ok(w, out)
	}
}

func CreateGroup(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		var body struct{ Name, Description string }
		if err := decode(r, &body); err != nil || body.Name == "" { errJSON(w, 400, "name required"); return }
		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		res, _ := tx.Exec(`INSERT INTO groups(name,description,owner_id,config_json,created_at) VALUES(?,?,?,'{}',?)`,
			body.Name, body.Description, uid, time.Now().Unix())
		id, _ := res.LastInsertId()
		_, _ = tx.Exec(`INSERT INTO group_members(group_id,user_id,role) VALUES(?,?,'owner')`, id, uid)
		_ = tx.Commit()
		ok(w, map[string]any{"id": id})
	}
}

func GetGroup(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, _ := pathInt(r, "id")
		var gid, owner, at int64
		var n, d, cfg string
		err := st.DB.QueryRow(`SELECT id,name,description,owner_id,config_json,created_at FROM groups WHERE id=?`, id).
			Scan(&gid, &n, &d, &owner, &cfg, &at)
		if err != nil { errJSON(w, 404, "group not found"); return }
		rows, _ := st.DB.Query(`SELECT user_id,role FROM group_members WHERE group_id=?`, id)
		defer rows.Close()
		members := []map[string]any{}
		for rows.Next() {
			var u int64
			var r string
			_ = rows.Scan(&u, &r)
			members = append(members, map[string]any{"user_id": u, "role": r})
		}
		ok(w, map[string]any{"id": gid, "name": n, "description": d, "owner_id": owner,
			"config": cfg, "created_at": at, "members": members})
	}
}

func UpdateGroupConfig(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		id, _ := pathInt(r, "id")
		var body struct{ ConfigJSON string `json:"config_json"` }
		if err := decode(r, &body); err != nil || body.ConfigJSON == "" {
			errJSON(w, 400, "config_json required"); return
		}
		res, err := st.DB.Exec(`UPDATE groups SET config_json=? WHERE id=? AND owner_id=?`, body.ConfigJSON, id, uid)
		if err != nil { errJSON(w, 500, "failed"); return }
		n, _ := res.RowsAffected()
		if n == 0 { errJSON(w, 404, "not found or not owned"); return }
		ok(w, map[string]any{"updated": true})
	}
}

func JoinGroup(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		id, _ := pathInt(r, "id")
		_, err := st.DB.Exec(`INSERT OR IGNORE INTO group_members(group_id,user_id,role) VALUES(?,?,'member')`, id, uid)
		if err != nil { errJSON(w, 500, "join failed"); return }
		ok(w, map[string]any{"joined": true})
	}
}
EOF_GO

########################################################################
# internal/handlers/chat.go
########################################################################
cat > "$ROOT/internal/handlers/chat.go" <<'EOF_GO'
package handlers

import (
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func ListChats(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		rows, _ := st.DB.Query(
			`SELECT c.id,c.kind,c.name FROM chats c JOIN chat_members m ON m.chat_id=c.id WHERE m.user_id=?`, uid)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id int64
			var kind, name string
			_ = rows.Scan(&id, &kind, &name)
			out = append(out, map[string]any{"id": id, "kind": kind, "name": name})
		}
		ok(w, out)
	}
}

func OpenDM(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		var body struct{ UserID int64 `json:"user_id"` }
		if err := decode(r, &body); err != nil || body.UserID == 0 { errJSON(w, 400, "user_id required"); return }
		if !areFriends(st, uid, body.UserID) { errJSON(w, 403, "you can only DM friends"); return }

		var chatID int64
		err := st.DB.QueryRow(
			`SELECT c.id FROM chats c
			 JOIN chat_members a ON a.chat_id=c.id AND a.user_id=?
			 JOIN chat_members b ON b.chat_id=c.id AND b.user_id=?
			 WHERE c.kind='dm' LIMIT 1`, uid, body.UserID).Scan(&chatID)
		if err == nil { ok(w, map[string]any{"id": chatID}); return }

		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		res, _ := tx.Exec(`INSERT INTO chats(kind,name,created_at) VALUES('dm','',?)`, time.Now().Unix())
		chatID, _ = res.LastInsertId()
		_, _ = tx.Exec(`INSERT INTO chat_members(chat_id,user_id) VALUES(?,?)`, chatID, uid)
		_, _ = tx.Exec(`INSERT INTO chat_members(chat_id,user_id) VALUES(?,?)`, chatID, body.UserID)
		_ = tx.Commit()
		ok(w, map[string]any{"id": chatID})
	}
}

func CreateGroupChat(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		var body struct {
			Name    string  `json:"name"`
			Members []int64 `json:"members"`
		}
		if err := decode(r, &body); err != nil || body.Name == "" {
			errJSON(w, 400, "name required"); return
		}
		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		res, _ := tx.Exec(`INSERT INTO chats(kind,name,created_at) VALUES('group',?,?)`, body.Name, time.Now().Unix())
		chatID, _ := res.LastInsertId()
		_, _ = tx.Exec(`INSERT INTO chat_members(chat_id,user_id) VALUES(?,?)`, chatID, uid)
		for _, m := range body.Members {
			if m != uid && areFriends(st, uid, m) {
				_, _ = tx.Exec(`INSERT OR IGNORE INTO chat_members(chat_id,user_id) VALUES(?,?)`, chatID, m)
			}
		}
		_ = tx.Commit()
		ok(w, map[string]any{"id": chatID})
	}
}

func InviteToGroupChat(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		cid, _ := pathInt(r, "id")
		var body struct{ UserID int64 `json:"user_id"` }
		if err := decode(r, &body); err != nil || body.UserID == 0 { errJSON(w, 400, "user_id required"); return }
		var kind string
		if err := st.DB.QueryRow(`SELECT kind FROM chats WHERE id=?`, cid).Scan(&kind); err != nil || kind != "group" {
			errJSON(w, 404, "group chat not found"); return
		}
		if !inChat(st, cid, uid) { errJSON(w, 403, "not a member of this chat"); return }
		if !areFriends(st, uid, body.UserID) { errJSON(w, 403, "you can only invite friends"); return }
		_, _ = st.DB.Exec(`INSERT OR IGNORE INTO chat_members(chat_id,user_id) VALUES(?,?)`, cid, body.UserID)
		ok(w, map[string]any{"invited": true})
	}
}

func ListMessages(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		cid, _ := pathInt(r, "id")
		if !inChat(st, cid, uid) { errJSON(w, 403, "not a chat member"); return }
		rows, _ := st.DB.Query(
			`SELECT id,sender_id,body,created_at FROM messages WHERE chat_id=? ORDER BY id ASC LIMIT 500`, cid)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, sid, at int64
			var body string
			_ = rows.Scan(&id, &sid, &body, &at)
			out = append(out, map[string]any{"id": id, "sender_id": sid, "body": body, "created_at": at})
		}
		ok(w, out)
	}
}

func SendMessage(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		cid, _ := pathInt(r, "id")
		if !inChat(st, cid, uid) { errJSON(w, 403, "not a chat member"); return }
		var body struct{ Body string `json:"body"` }
		if err := decode(r, &body); err != nil || body.Body == "" {
			errJSON(w, 400, "body required"); return
		}
		res, _ := st.DB.Exec(`INSERT INTO messages(chat_id,sender_id,body,created_at) VALUES(?,?,?,?)`,
			cid, uid, body.Body, time.Now().Unix())
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"id": id})
	}
}
EOF_GO

########################################################################
# internal/handlers/economy.go
########################################################################
cat > "$ROOT/internal/handlers/economy.go" <<'EOF_GO'
package handlers

import (
	"net/http"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func GetWallet(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		var bricks int64
		err := st.DB.QueryRow(`SELECT bricks FROM wallets WHERE user_id=?`, uid).Scan(&bricks)
		if err != nil {
			_, _ = st.DB.Exec(`INSERT INTO wallets(user_id,bricks) VALUES(?,0)`, uid)
			bricks = 0
		}
		ok(w, map[string]any{"currency": "Bricks", "balance": bricks})
	}
}

func ListTransactions(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		rows, _ := st.DB.Query(
			`SELECT id,amount,kind,description,created_at FROM transactions WHERE user_id=? ORDER BY id DESC LIMIT 100`, uid)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, amt, at int64
			var k, d string
			_ = rows.Scan(&id, &amt, &k, &d, &at)
			out = append(out, map[string]any{"id": id, "amount": amt, "kind": k, "description": d, "created_at": at})
		}
		ok(w, out)
	}
}
EOF_GO

########################################################################
# internal/handlers/codes.go
########################################################################
cat > "$ROOT/internal/handlers/codes.go" <<'EOF_GO'
package handlers

import (
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func RedeemCode(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		var body struct{ Code string `json:"code"` }
		if err := decode(r, &body); err != nil || body.Code == "" {
			errJSON(w, 400, "code required"); return
		}
		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		var id, cid, maxUses, uses int64
		err := tx.QueryRow(
			`SELECT id,catalog_item_id,max_uses,uses FROM redemption_codes WHERE code=?`, body.Code).
			Scan(&id, &cid, &maxUses, &uses)
		if err != nil { errJSON(w, 404, "invalid code"); return }
		if uses >= maxUses { errJSON(w, 400, "code has been fully redeemed"); return }
		_, _ = tx.Exec(`UPDATE redemption_codes SET uses = uses + 1 WHERE id=?`, id)
		_, _ = tx.Exec(`INSERT INTO user_inventory(user_id,catalog_item_id,acquired_at) VALUES(?,?,?)`,
			uid, cid, time.Now().Unix())
		_, _ = tx.Exec(`INSERT INTO transactions(user_id,amount,kind,description,created_at) VALUES(?,0,'redemption',?,?)`,
			uid, "Code redemption for item #"+itoa(cid), time.Now().Unix())
		if err := tx.Commit(); err != nil { errJSON(w, 500, "redemption failed"); return }
		ok(w, map[string]any{"redeemed": true, "catalog_item_id": cid})
	}
}
EOF_GO

########################################################################
# internal/handlers/admin.go
########################################################################
cat > "$ROOT/internal/handlers/admin.go" <<'EOF_GO'
package handlers

import (
	"net/http"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func GetPlatformSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		if !isAdmin(st, uid) { errJSON(w, 403, "admin only"); return }
		rows, _ := st.DB.Query(`SELECT key,value FROM platform_settings`)
		defer rows.Close()
		out := map[string]string{}
		for rows.Next() {
			var k, v string
			_ = rows.Scan(&k, &v)
			out[k] = v
		}
		ok(w, out)
	}
}

func SetPlatformSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		if !isAdmin(st, uid) { errJSON(w, 403, "admin only"); return }
		var body map[string]string
		if err := decode(r, &body); err != nil { errJSON(w, 400, "invalid JSON body"); return }
		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		for k, v := range body {
			_, _ = tx.Exec(`INSERT INTO platform_settings(key,value) VALUES(?,?)
			                ON CONFLICT(key) DO UPDATE SET value=excluded.value`, k, v)
		}
		_ = tx.Commit()
		ok(w, map[string]any{"updated": len(body)})
	}
}
EOF_GO

########################################################################
# cmd/server/main.go
########################################################################
cat > "$ROOT/cmd/server/main.go" <<'EOF_GO'
package main

import (
	"log"
	"net/http"
	"os"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/config"
	"altoriaplay/internal/handlers"
	"altoriaplay/internal/store"
)

func main() {
	cfgPath := envOr("CONFIG_PATH", "./config.json")
	cfg, err := config.Load(cfgPath)
	if err != nil { log.Fatalf("config: %v", err) }

	secret := os.Getenv("TOKEN_SECRET")
	if secret == "" { log.Fatal("TOKEN_SECRET env var is required") }

	st, err := store.OpenWithConfig(store.DatabaseConfig{
		Driver:       cfg.Database.Driver,
		DSN:          cfg.Database.DSN,
		MaxOpenConns: cfg.Database.MaxOpenConns,
	})
	if err != nil { log.Fatalf("open store: %v", err) }
	defer st.Close()

	_ = st.SeedFromConfig(store.BrandConfig{
		BrandName:              cfg.AltoriaPlay.BrandName,
		RegistrationOpen:       cfg.AltoriaPlay.RegistrationOpen,
		MaxGamesPerUser:        cfg.AltoriaPlay.MaxGamesPerUser,
		CurrencyName:           cfg.AltoriaPlay.Economy.CurrencyName,
		EconomyEnabled:         cfg.AltoriaPlay.Economy.Enabled,
		StartingBalance:        cfg.AltoriaPlay.Economy.StartingBalance,
		CreatorRevenueSharePct: cfg.AltoriaPlay.Economy.CreatorRevenueSharePct,
	})

	authMgr := auth.New(secret, time.Duration(cfg.Auth.TokenTTLHours)*time.Hour)

	mux := http.NewServeMux()

	// ---- RoCRAFTERO AI Assistant (isolated from AltoriaPlay config) ----
	mux.HandleFunc("POST /ai-assistant-service/chat", handlers.AssistantChat(st, cfg.AIAssistant))
	mux.HandleFunc("GET  /ai-assistant-service/info", handlers.AssistantInfo(cfg.AIAssistant))

	// ---- AltoriaPlay: auth ----
	mux.HandleFunc("POST /altoriaplay-service/auth/register", handlers.Register(st, authMgr, int64(cfg.Auth.BcryptCost), cfg.AltoriaPlay.Economy.StartingBalance))
	mux.HandleFunc("POST /altoriaplay-service/auth/login", handlers.Login(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/auth/logout", handlers.Logout(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/auth/me", handlers.Me(st, authMgr))

	// ---- Users / profiles ----
	mux.HandleFunc("GET  /altoriaplay-service/users/{id}", handlers.GetUser(st, authMgr))
	mux.HandleFunc("PATCH /altoriaplay-service/users/me", handlers.UpdateMe(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/users/{id}/inventory", handlers.GetUserInventory(st, authMgr))

	// ---- Presence ----
	mux.HandleFunc("PUT  /altoriaplay-service/presence", handlers.SetPresence(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/presence", handlers.GetPresence(st, authMgr))

	// ---- Friends ----
	mux.HandleFunc("GET  /altoriaplay-service/friends", handlers.ListFriends(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/friend-requests", handlers.SendFriendRequest(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/friend-requests", handlers.ListFriendRequests(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/friend-requests/{id}/accept", handlers.AcceptFriendRequest(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/friend-requests/{id}/decline", handlers.DeclineFriendRequest(st, authMgr))

	// ---- Catalog + inventory + codes ----
	mux.HandleFunc("GET  /altoriaplay-service/catalog", handlers.ListCatalog(st))
	mux.HandleFunc("GET  /altoriaplay-service/catalog/{id}", handlers.GetCatalogItem(st))
	mux.HandleFunc("POST /altoriaplay-service/catalog", handlers.CreateCatalogItem(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/catalog/{id}/publish", handlers.PublishCatalogItem(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/catalog/{id}/purchase", handlers.PurchaseCatalogItem(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/codes/redeem", handlers.RedeemCode(st, authMgr))

	// ---- Games (.ATPF) ----
	mux.HandleFunc("GET  /altoriaplay-service/games", handlers.ListGames(st))
	mux.HandleFunc("POST /altoriaplay-service/games", handlers.CreateGame(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/games/{id}", handlers.GetGame(st, authMgr))
	mux.HandleFunc("PUT  /altoriaplay-service/games/{id}", handlers.UpdateGame(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/games/{id}/publish", handlers.PublishGame(st, authMgr, cfg.AltoriaPlay.MaxATPFUploadBytes))
	mux.HandleFunc("GET  /altoriaplay-service/games/{id}/download", handlers.DownloadGame(st))

	// ---- Forums ----
	mux.HandleFunc("GET  /altoriaplay-service/forums", handlers.ListForums(st))
	mux.HandleFunc("POST /altoriaplay-service/forums", handlers.CreateForum(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/forums/{id}/posts", handlers.ListPosts(st))
	mux.HandleFunc("POST /altoriaplay-service/forums/{id}/posts", handlers.CreatePost(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/posts/{id}/replies", handlers.CreateReply(st, authMgr))
	mux.HandleFunc("PATCH /altoriaplay-service/forums/{id}/settings", handlers.UpdateForumSettings(st, authMgr))

	// ---- Groups ----
	mux.HandleFunc("GET  /altoriaplay-service/groups", handlers.ListGroups(st))
	mux.HandleFunc("POST /altoriaplay-service/groups", handlers.CreateGroup(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/groups/{id}", handlers.GetGroup(st))
	mux.HandleFunc("PATCH /altoriaplay-service/groups/{id}/config", handlers.UpdateGroupConfig(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/groups/{id}/join", handlers.JoinGroup(st, authMgr))

	// ---- Chat ----
	mux.HandleFunc("GET  /altoriaplay-service/chats", handlers.ListChats(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/chats/dm", handlers.OpenDM(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/chats/group", handlers.CreateGroupChat(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/chats/{id}/invite", handlers.InviteToGroupChat(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/chats/{id}/messages", handlers.ListMessages(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/chats/{id}/messages", handlers.SendMessage(st, authMgr))

	// ---- Economy (Bricks) ----
	mux.HandleFunc("GET  /altoriaplay-service/economy/wallet", handlers.GetWallet(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/economy/transactions", handlers.ListTransactions(st, authMgr))

	// ---- Admin ----
	mux.HandleFunc("GET  /altoriaplay-service/admin/settings", handlers.GetPlatformSettings(st, authMgr))
	mux.HandleFunc("PUT  /altoriaplay-service/admin/settings", handlers.SetPlatformSettings(st, authMgr))

	srv := &http.Server{
		Addr:         cfg.Server.Listen,
		Handler:      withLogging(mux),
		ReadTimeout:  time.Duration(cfg.Server.ReadTimeoutSeconds) * time.Second,
		WriteTimeout: time.Duration(cfg.Server.WriteTimeoutSeconds) * time.Second,
	}
	log.Printf("listening on %s (driver=%s)", cfg.Server.Listen, cfg.Database.Driver)
	log.Fatal(srv.ListenAndServe())
}

func envOr(k, def string) string {
	if v := os.Getenv(k); v != "" { return v }
	return def
}

func withLogging(h http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		log.Printf("%s %s", r.Method, r.URL.Path)
		h.ServeHTTP(w, r)
	})
}
EOF_GO

########################################################################
# studio/CMakeLists.txt
########################################################################
cat > "$ROOT/studio/CMakeLists.txt" <<'EOF_CMAKE'
cmake_minimum_required(VERSION 3.24)
project(AltoriaStudio CXX C)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(ALTORIA_USE_VULKAN "Build Vulkan backend" ON)
option(ALTORIA_USE_OPENGL "Build OpenGL backend" ON)

find_package(Threads REQUIRED)
find_package(CURL REQUIRED)

add_executable(altoria-studio
    src/main.cpp
    src/tools/editor.cpp
    src/formats/atpf.cpp
    src/publish/publisher.cpp
)

if(ALTORIA_USE_VULKAN)
    find_package(Vulkan QUIET)
    if(Vulkan_FOUND)
        target_sources(altoria-studio PRIVATE src/render/vulkan_backend.cpp)
        target_compile_definitions(altoria-studio PRIVATE ALTORIA_HAS_VULKAN=1)
        target_link_libraries(altoria-studio PRIVATE Vulkan::Vulkan)
    endif()
endif()

if(ALTORIA_USE_OPENGL)
    find_package(OpenGL QUIET)
    find_package(glfw3 QUIET)
    if(OpenGL_FOUND)
        target_sources(altoria-studio PRIVATE src/render/opengl_backend.cpp)
        target_compile_definitions(altoria-studio PRIVATE ALTORIA_HAS_OPENGL=1)
        target_link_libraries(altoria-studio PRIVATE OpenGL::GL)
        if(TARGET glfw)
            target_link_libraries(altoria-studio PRIVATE glfw)
        endif()
    endif()
endif()

target_link_libraries(altoria-studio PRIVATE CURL::libcurl Threads::Threads)
target_include_directories(altoria-studio PRIVATE src)
EOF_CMAKE

########################################################################
# studio/src/render/renderer.hpp
########################################################################
cat > "$ROOT/studio/src/render/renderer.hpp" <<'EOF_HPP'
#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace altoria {

struct RendererConfig {
    uint32_t width  = 1600;
    uint32_t height = 900;
    std::string title = "Altoria Studio";
    bool vsync = true;
};

class Renderer {
public:
    virtual ~Renderer() = default;
    virtual bool init(const RendererConfig& cfg) = 0;
    virtual void begin_frame() = 0;
    virtual void end_frame()   = 0;
    virtual void resize(uint32_t w, uint32_t h) = 0;
    virtual void shutdown()    = 0;
    virtual const char* backend_name() const = 0;
};

std::unique_ptr<Renderer> create_renderer();
std::unique_ptr<Renderer> create_vulkan_renderer();
std::unique_ptr<Renderer> create_opengl_renderer();

} // namespace altoria
EOF_HPP

########################################################################
# studio/src/render/vulkan_backend.cpp
########################################################################
cat > "$ROOT/studio/src/render/vulkan_backend.cpp" <<'EOF_CPP'
#include "render/renderer.hpp"
#ifdef ALTORIA_HAS_VULKAN
#include <vulkan/vulkan.h>
#include <cstdio>
#include <vector>

namespace altoria {
class VulkanRenderer final : public Renderer {
public:
    bool init(const RendererConfig& cfg) override {
        cfg_ = cfg;
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "Altoria Studio";
        app.apiVersion = VK_API_VERSION_1_3;
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.pApplicationInfo = &app;
        if (vkCreateInstance(&ici, nullptr, &instance_) != VK_SUCCESS) return false;
        uint32_t n = 0;
        vkEnumeratePhysicalDevices(instance_, &n, nullptr);
        if (!n) return false;
        std::vector<VkPhysicalDevice> devs(n);
        vkEnumeratePhysicalDevices(instance_, &n, devs.data());
        physical_ = devs[0];
        for (auto d : devs) {
            VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(d, &p);
            if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) { physical_ = d; break; }
        }
        return true;
    }
    void begin_frame() override {}
    void end_frame() override {}
    void resize(uint32_t w, uint32_t h) override { cfg_.width = w; cfg_.height = h; }
    void shutdown() override { if (instance_) vkDestroyInstance(instance_, nullptr); }
    const char* backend_name() const override { return "Vulkan"; }
private:
    RendererConfig cfg_{};
    VkInstance instance_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_ = VK_NULL_HANDLE;
};
std::unique_ptr<Renderer> create_vulkan_renderer() {
    auto r = std::make_unique<VulkanRenderer>();
    RendererConfig probe;
    if (!r->init(probe)) return nullptr;
    r->shutdown();
    return std::make_unique<VulkanRenderer>();
}
} // namespace altoria
#else
namespace altoria { std::unique_ptr<Renderer> create_vulkan_renderer() { return nullptr; } }
#endif
EOF_CPP

########################################################################
# studio/src/render/opengl_backend.cpp
########################################################################
cat > "$ROOT/studio/src/render/opengl_backend.cpp" <<'EOF_CPP'
#include "render/renderer.hpp"
#ifdef ALTORIA_HAS_OPENGL
#include <cstdio>
#if __has_include(<GLFW/glfw3.h>)
#  define HAS_GLFW 1
#  include <GLFW/glfw3.h>
#endif

namespace altoria {
class OpenGLRenderer final : public Renderer {
public:
    bool init(const RendererConfig& cfg) override {
        cfg_ = cfg;
#ifdef HAS_GLFW
        if (!glfwInit()) return false;
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        win_ = glfwCreateWindow(cfg.width, cfg.height, cfg.title.c_str(), nullptr, nullptr);
        if (!win_) return false;
        glfwMakeContextCurrent(win_);
        if (cfg.vsync) glfwSwapInterval(1);
#else
        std::fprintf(stderr, "[opengl] GLFW not found - headless mode\n");
#endif
        return true;
    }
    void begin_frame() override {}
    void end_frame() override {
#ifdef HAS_GLFW
        glfwSwapBuffers(win_); glfwPollEvents();
#endif
    }
    void resize(uint32_t w, uint32_t h) override { cfg_.width = w; cfg_.height = h; }
    void shutdown() override {
#ifdef HAS_GLFW
        if (win_) glfwDestroyWindow(win_);
        glfwTerminate();
#endif
    }
    const char* backend_name() const override { return "OpenGL"; }
private:
    RendererConfig cfg_{};
#ifdef HAS_GLFW
    GLFWwindow* win_ = nullptr;
#endif
};
std::unique_ptr<Renderer> create_opengl_renderer() {
    auto r = std::make_unique<OpenGLRenderer>();
    RendererConfig probe;
    if (!r->init(probe)) return nullptr;
    return r;
}
} // namespace altoria
#else
namespace altoria { std::unique_ptr<Renderer> create_opengl_renderer() { return nullptr; } }
#endif
EOF_CPP

########################################################################
# studio/src/formats/atpf.hpp
########################################################################
cat > "$ROOT/studio/src/formats/atpf.hpp" <<'EOF_HPP'
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <map>

namespace altoria {

struct Instance {
    std::string class_name;
    std::string name;
    float transform[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    std::map<std::string,std::string> properties;
};

struct ATDocument {
    std::string name;
    std::string engine_version = "altoria-1.0";
    std::vector<Instance> instances;
    std::vector<uint8_t> binary_tail;
};

bool write_atpf(const std::string& path, const ATDocument& doc, std::string& err);
bool read_atpf (const std::string& path, ATDocument& doc, std::string& err);
bool write_atpm(const std::string& path, const ATDocument& doc, std::string& err);
bool read_atpm (const std::string& path, ATDocument& doc, std::string& err);

} // namespace altoria
EOF_HPP

########################################################################
# studio/src/formats/atpf.cpp
########################################################################
cat > "$ROOT/studio/src/formats/atpf.cpp" <<'EOF_CPP'
#include "formats/atpf.hpp"
#include <fstream>
#include <sstream>
#include <cstring>

namespace altoria {

static constexpr char kMagicATPF[4] = {'A','T','P','F'};
static constexpr char kMagicATPM[4] = {'A','T','P','M'};
static constexpr uint32_t kVersion = 1;

static std::string doc_to_json(const ATDocument& d) {
    std::ostringstream o;
    o << "{";
    o << "\"name\":\"" << d.name << "\",";
    o << "\"engine_version\":\"" << d.engine_version << "\",";
    o << "\"instances\":[";
    for (size_t i = 0; i < d.instances.size(); ++i) {
        if (i) o << ",";
        const auto& it = d.instances[i];
        o << "{\"class\":\"" << it.class_name << "\",\"name\":\"" << it.name << "\",\"transform\":[";
        for (int k = 0; k < 16; ++k) { if (k) o << ","; o << it.transform[k]; }
        o << "]}";
    }
    o << "]}";
    return o.str();
}

bool write_atpf(const std::string& path, const ATDocument& doc, std::string& err) {
    std::string json = doc_to_json(doc);
    std::ofstream f(path, std::ios::binary);
    if (!f) { err = "cannot open " + path; return false; }
    f.write(kMagicATPF, 4);
    uint32_t v = kVersion; f.write(reinterpret_cast<char*>(&v), 4);
    uint32_t jl = (uint32_t)json.size(); f.write(reinterpret_cast<char*>(&jl), 4);
    f.write(json.data(), (std::streamsize)json.size());
    if (!doc.binary_tail.empty())
        f.write(reinterpret_cast<const char*>(doc.binary_tail.data()), (std::streamsize)doc.binary_tail.size());
    return true;
}

bool read_atpf(const std::string& path, ATDocument& doc, std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { err = "cannot open " + path; return false; }
    char m[4]; f.read(m, 4);
    if (std::memcmp(m, kMagicATPF, 4) != 0) { err = "not an ATPF file"; return false; }
    uint32_t v = 0, jl = 0;
    f.read(reinterpret_cast<char*>(&v), 4);
    f.read(reinterpret_cast<char*>(&jl), 4);
    if (v != kVersion) { err = "unsupported version"; return false; }
    std::string j(jl, '\0');
    f.read(j.data(), jl);
    // NOTE: For brevity only name + engine_version are parsed here. Extend with
    //       nlohmann::json::parse(j) to reconstruct full instances array.
    doc.name = "Untitled";
    doc.engine_version = "altoria-1.0";
    std::vector<char> tail((std::istreambuf_iterator<char>(f)), {});
    doc.binary_tail.assign(tail.begin(), tail.end());
    return true;
}

bool write_atpm(const std::string& path, const ATDocument& doc, std::string& err) {
    std::string json = doc_to_json(doc);
    std::ofstream f(path, std::ios::binary);
    if (!f) { err = "cannot open " + path; return false; }
    f.write(kMagicATPM, 4);
    uint32_t v = kVersion; f.write(reinterpret_cast<char*>(&v), 4);
    uint32_t jl = (uint32_t)json.size(); f.write(reinterpret_cast<char*>(&jl), 4);
    f.write(json.data(), (std::streamsize)json.size());
    return true;
}

bool read_atpm(const std::string& path, ATDocument&, std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { err = "cannot open " + path; return false; }
    char m[4]; f.read(m, 4);
    if (std::memcmp(m, kMagicATPM, 4) != 0) { err = "not an ATPM file"; return false; }
    return true;
}

} // namespace altoria
EOF_CPP

########################################################################
# studio/src/publish/publisher.hpp
########################################################################
cat > "$ROOT/studio/src/publish/publisher.hpp" <<'EOF_HPP'
#pragma once
#include <string>
#include "formats/atpf.hpp"

namespace altoria {

struct PublishConfig {
    std::string api_base = "https://api.rocrafterod.eu.org";
    std::string token;
    int64_t game_id = 0;
};

struct PublishResult {
    bool ok = false;
    int http_status = 0;
    std::string body;
};

PublishResult publish_game(const PublishConfig& cfg, const ATDocument& doc);
PublishResult publish_game_from_file(const PublishConfig& cfg, const std::string& atpf_path);

} // namespace altoria
EOF_HPP

########################################################################
# studio/src/publish/publisher.cpp
########################################################################
cat > "$ROOT/studio/src/publish/publisher.cpp" <<'EOF_CPP'
#include "publish/publisher.hpp"
#include <curl/curl.h>
#include <fstream>
#include <sstream>

namespace altoria {

static size_t curl_write(char* ptr, size_t sz, size_t n, void* userdata) {
    auto* s = static_cast<std::string*>(userdata);
    s->append(ptr, sz * n);
    return sz * n;
}

static std::string read_file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream o; o << f.rdbuf(); return o.str();
}

PublishResult publish_game_from_file(const PublishConfig& cfg, const std::string& atpf_path) {
    PublishResult r;
    CURL* c = curl_easy_init();
    if (!c) return r;
    std::string url = cfg.api_base + "/altoriaplay-service/games/" + std::to_string(cfg.game_id) + "/publish";
    std::string body = read_file(atpf_path);
    struct curl_slist* hdr = nullptr;
    hdr = curl_slist_append(hdr, ("Authorization: Bearer " + cfg.token).c_str());
    hdr = curl_slist_append(hdr, "Content-Type: application/atpf");
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_POST, 1L);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdr);
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.data());
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)body.size());
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_write);
    std::string resp;
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &resp);
    CURLcode rc = curl_easy_perform(c);
    if (rc == CURLE_OK) {
        long code = 0; curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        r.http_status = (int)code;
        r.ok = (code >= 200 && code < 300);
        r.body = resp;
    } else {
        r.body = curl_easy_strerror(rc);
    }
    curl_slist_free_all(hdr);
    curl_easy_cleanup(c);
    return r;
}

PublishResult publish_game(const PublishConfig& cfg, const ATDocument& doc) {
    std::string tmp = "/tmp/altoria-publish.atpf";
    std::string err;
    if (!write_atpf(tmp, doc, err)) return PublishResult{false, 0, err};
    return publish_game_from_file(cfg, tmp);
}

} // namespace altoria
EOF_CPP

########################################################################
# studio/src/tools/editor.hpp + editor.cpp
########################################################################
cat > "$ROOT/studio/src/tools/editor.hpp" <<'EOF_HPP'
#pragma once
#include "formats/atpf.hpp"
#include <string>

namespace altoria {

enum class Tool { Select, Move, Rotate, Scale, AddPart };

class Editor {
public:
    void set_tool(Tool t) { tool_ = t; }
    void add_part(ATDocument& doc, float x, float y, float z);
    void translate(ATDocument& doc, size_t index, float dx, float dy, float dz);
    Tool tool() const { return tool_; }
private:
    Tool tool_ = Tool::Select;
};

} // namespace altoria
EOF_HPP

cat > "$ROOT/studio/src/tools/editor.cpp" <<'EOF_CPP'
#include "tools/editor.hpp"

namespace altoria {

void Editor::add_part(ATDocument& doc, float x, float y, float z) {
    Instance inst;
    inst.class_name = "Part";
    inst.name = "Part" + std::to_string(doc.instances.size() + 1);
    inst.transform[12] = x; inst.transform[13] = y; inst.transform[14] = z;
    inst.properties["size"] = "4,1,2";
    inst.properties["anchored"] = "true";
    doc.instances.push_back(std::move(inst));
}

void Editor::translate(ATDocument& doc, size_t index, float dx, float dy, float dz) {
    if (index >= doc.instances.size()) return;
    auto& t = doc.instances[index].transform;
    t[12] += dx; t[13] += dy; t[14] += dz;
}

} // namespace altoria
EOF_CPP

########################################################################
# studio/src/main.cpp
########################################################################
cat > "$ROOT/studio/src/main.cpp" <<'EOF_CPP'
#include "render/renderer.hpp"
#include "formats/atpf.hpp"
#include "publish/publisher.hpp"
#include "tools/editor.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace altoria;

static void usage() {
    std::printf(
        "Altoria Studio\n"
        "  --open <file.atpf|.atpm>        Open a place/model file\n"
        "  --new <name>                    Create a new place\n"
        "  --save <file.atpf>              Save current place\n"
        "  --publish <game_id> <token>     Publish to AltoriaPlay\n"
        "  --api <url>                     Override API base URL\n"
        "  --backend vulkan|opengl|auto    Renderer backend (default auto)\n"
        "  --headless                      Run without a renderer (CI/publishing)\n");
}

int main(int argc, char** argv) {
    RendererConfig cfg{};
    ATDocument doc;
    Editor editor;
    std::string backend = "auto";
    bool headless = false;
    PublishConfig pc{};

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--headless") headless = true;
        else if (a == "--backend" && i+1 < argc) backend = argv[++i];
        else if (a == "--api" && i+1 < argc)     pc.api_base = argv[++i];
        else if (a == "--open" && i+1 < argc) {
            std::string err, path = argv[++i];
            bool is_atpf = path.size() > 5 && path.substr(path.size()-5) == ".atpf";
            bool okk = is_atpf ? read_atpf(path, doc, err) : read_atpm(path, doc, err);
            if (!okk) { std::fprintf(stderr, "open failed: %s\n", err.c_str()); return 1; }
            std::printf("Opened %s\n", path.c_str());
        }
        else if (a == "--new" && i+1 < argc) { doc.name = argv[++i]; }
        else if (a == "--save" && i+1 < argc) {
            std::string err, path = argv[++i];
            bool okk = (path.size() > 5 && path.substr(path.size()-5) == ".atpf")
                        ? write_atpf(path, doc, err) : write_atpm(path, doc, err);
            if (!okk) { std::fprintf(stderr, "save failed: %s\n", err.c_str()); return 1; }
            std::printf("Saved %s\n", path.c_str());
        }
        else if (a == "--publish" && i+2 < argc) {
            pc.game_id = std::atoll(argv[++i]);
            pc.token   = argv[++i];
            auto r = publish_game(pc, doc);
            std::printf("Publish status %d: %s\n", r.http_status, r.body.c_str());
            if (!r.ok) return 2;
        }
        else if (a == "--help" || a == "-h") { usage(); return 0; }
    }

    if (headless) { std::printf("Headless mode complete.\n"); return 0; }

    std::unique_ptr<Renderer> r;
    if      (backend == "vulkan") r = create_vulkan_renderer();
    else if (backend == "opengl") r = create_opengl_renderer();
    else {
        r = create_vulkan_renderer();
        if (!r) r = create_opengl_renderer();
    }
    if (!r) { std::fprintf(stderr, "No renderer available.\n"); return 3; }

    std::printf("Using %s backend.\n", r->backend_name());
    if (!r->init(cfg)) { std::fprintf(stderr, "Renderer init failed.\n"); return 3; }

    editor.add_part(doc, 0, 0, 0);
    for (int frame = 0; frame < 3; ++frame) {
        r->begin_frame();
        r->end_frame();
    }
    r->shutdown();
    return 0;
}
EOF_CPP

########################################################################
# README.md
########################################################################
cat > "$ROOT/README.md" <<'EOF_MD'
# AltoriaPlay + RoCRAFTERO AI Assistant

Two independent products in one Go HTTP API server:
- **RoCRAFTERO AI Assistant** — `/ai-assistant-service/*`, brand-owned by RoCRAFTERO Corp.
- **AltoriaPlay** — `/altoriaplay-service/*`, social + game-creation platform with Bricks economy.

The C++ Studio (`studio/`) is a native editor with Vulkan/OpenGL backends that produces
`.ATPF` files and publishes them to AltoriaPlay.

## Quick start (backend)

```bash
go mod tidy
TOKEN_SECRET=$(openssl rand -hex 32) go run ./cmd/server
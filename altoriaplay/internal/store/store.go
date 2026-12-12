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

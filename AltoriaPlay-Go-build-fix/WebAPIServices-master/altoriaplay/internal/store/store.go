package store

import (
	"database/sql"
	"fmt"
	_ "modernc.org/sqlite"
	"strings"
)

type Store struct{ DB *sql.DB }

// AdminSyncConfig describes administrator accounts that should be promoted
// from the application configuration during server startup.
// SyncAdmins only promotes accounts; it never removes administrator access.
type AdminSyncConfig struct {
	Usernames     []string
	UserIDs       []int64
	SyncOnStartup bool
}

type DatabaseConfig struct {
	Driver, DSN  string
	MaxOpenConns int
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

func OpenWithConfig(c DatabaseConfig) (*Store, error) {
	driver := c.Driver
	if driver == "" || driver == "sqlite3" {
		driver = "sqlite"
	}
	dsn := c.DSN
	if dsn == "" {
		dsn = "./altoria.db"
	}
	db, err := sql.Open(driver, dsn)
	if err != nil {
		return nil, err
	}
	if c.MaxOpenConns > 0 {
		db.SetMaxOpenConns(c.MaxOpenConns)
	}
	s := &Store{DB: db}
	if err = s.init(); err != nil {
		db.Close()
		return nil, err
	}
	return s, nil
}
func (s *Store) Close() error { return s.DB.Close() }

// CountUsers returns the total number of registered users.
func (s *Store) CountUsers() (int64, error) {
	if s == nil || s.DB == nil {
		return 0, fmt.Errorf("store database is not initialized")
	}

	var count int64
	if err := s.DB.QueryRow(`SELECT COUNT(*) FROM users`).Scan(&count); err != nil {
		return 0, fmt.Errorf("count users: %w", err)
	}
	return count, nil
}

// SyncAdmins promotes configured users when startup synchronization is
// enabled. It deliberately does not demote users omitted from the config.
func (s *Store) SyncAdmins(c AdminSyncConfig) error {
	if !c.SyncOnStartup {
		return nil
	}
	if s == nil || s.DB == nil {
		return fmt.Errorf("store database is not initialized")
	}

	tx, err := s.DB.Begin()
	if err != nil {
		return fmt.Errorf("begin admin synchronization: %w", err)
	}
	defer tx.Rollback()

	for _, id := range c.UserIDs {
		if id <= 0 {
			continue
		}
		if _, err := tx.Exec(`UPDATE users SET is_admin=1 WHERE id=?`, id); err != nil {
			return fmt.Errorf("promote configured admin user id %d: %w", id, err)
		}
	}

	for _, username := range c.Usernames {
		username = strings.TrimSpace(username)
		if username == "" {
			continue
		}
		if _, err := tx.Exec(`UPDATE users SET is_admin=1 WHERE username=? COLLATE NOCASE`, username); err != nil {
			return fmt.Errorf("promote configured admin username %q: %w", username, err)
		}
	}

	if err := tx.Commit(); err != nil {
		return fmt.Errorf("commit admin synchronization: %w", err)
	}
	return nil
}

func (s *Store) init() error {
	schema := []string{
		`CREATE TABLE IF NOT EXISTS users(id INTEGER PRIMARY KEY AUTOINCREMENT,username TEXT UNIQUE NOT NULL,email TEXT UNIQUE NOT NULL,password_hash TEXT NOT NULL,display_name TEXT,bio TEXT DEFAULT '',avatar_url TEXT DEFAULT '',presence INTEGER DEFAULT 0,is_admin INTEGER DEFAULT 0,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS sessions(token TEXT PRIMARY KEY,user_id INTEGER NOT NULL,expires_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS wallets(user_id INTEGER PRIMARY KEY,bricks INTEGER NOT NULL DEFAULT 0)`,
		`CREATE TABLE IF NOT EXISTS platform_settings(key TEXT PRIMARY KEY,value TEXT)`,
		`CREATE TABLE IF NOT EXISTS catalog_items(id INTEGER PRIMARY KEY AUTOINCREMENT,name TEXT,description TEXT,price_bricks INTEGER,asset_type TEXT,asset_blob BLOB,creator_id INTEGER,published INTEGER DEFAULT 0,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS user_inventory(id INTEGER PRIMARY KEY AUTOINCREMENT,user_id INTEGER,catalog_item_id INTEGER,acquired_at INTEGER,equipped INTEGER DEFAULT 0)`,
		`CREATE TABLE IF NOT EXISTS games(id INTEGER PRIMARY KEY AUTOINCREMENT,owner_id INTEGER,name TEXT,description TEXT,published INTEGER DEFAULT 0,atpf_blob BLOB,created_at INTEGER,updated_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS friend_requests(id INTEGER PRIMARY KEY AUTOINCREMENT,from_user_id INTEGER,to_user_id INTEGER,status TEXT,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS friends(user_id INTEGER,friend_id INTEGER,created_at INTEGER,PRIMARY KEY(user_id,friend_id))`,
		`CREATE TABLE IF NOT EXISTS chats(id INTEGER PRIMARY KEY AUTOINCREMENT,kind TEXT,name TEXT,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS chat_members(chat_id INTEGER,user_id INTEGER,PRIMARY KEY(chat_id,user_id))`,
		`CREATE TABLE IF NOT EXISTS messages(id INTEGER PRIMARY KEY AUTOINCREMENT,chat_id INTEGER,sender_id INTEGER,body TEXT,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS transactions(id INTEGER PRIMARY KEY AUTOINCREMENT,user_id INTEGER,amount INTEGER,kind TEXT,description TEXT,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS redemption_codes(id INTEGER PRIMARY KEY AUTOINCREMENT,code TEXT UNIQUE,catalog_item_id INTEGER,max_uses INTEGER,uses INTEGER DEFAULT 0)`,
		`CREATE TABLE IF NOT EXISTS forums(id INTEGER PRIMARY KEY AUTOINCREMENT,name TEXT,description TEXT,settings_json TEXT,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS forum_posts(id INTEGER PRIMARY KEY AUTOINCREMENT,forum_id INTEGER,author_id INTEGER,title TEXT,body TEXT,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS forum_replies(id INTEGER PRIMARY KEY AUTOINCREMENT,post_id INTEGER,author_id INTEGER,body TEXT,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS groups(id INTEGER PRIMARY KEY AUTOINCREMENT,name TEXT,description TEXT,owner_id INTEGER,config_json TEXT,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS group_members(group_id INTEGER,user_id INTEGER,role TEXT,PRIMARY KEY(group_id,user_id))`,
	}
	for _, q := range schema {
		if _, err := s.DB.Exec(q); err != nil {
			return err
		}
	}
	return nil
}
func (s *Store) SeedFromConfig(c BrandConfig) error {
	vals := map[string]string{"brand_name": c.BrandName, "registration_open": strings.ToLower(strconvBool(c.RegistrationOpen)), "max_games_per_user": strconvI(c.MaxGamesPerUser), "currency_name": c.CurrencyName, "economy_enabled": strconvBool(c.EconomyEnabled), "creator_revenue_share_pct": strconvI(c.CreatorRevenueSharePct)}
	for k, v := range vals {
		if _, err := s.DB.Exec(`INSERT INTO platform_settings(key,value) VALUES(?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value`, k, v); err != nil {
			return err
		}
	}
	return nil
}
func strconvBool(v bool) string {
	if v {
		return "true"
	}
	return "false"
}
func strconvI(v int) string { return fmt.Sprint(v) }

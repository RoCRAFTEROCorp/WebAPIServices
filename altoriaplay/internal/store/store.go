package store

import (
	"database/sql"
	"fmt"
	"strings"

	_ "modernc.org/sqlite"
)

type Store struct{ DB *sql.DB }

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
	MinPurchasePrice       int64
	CreatorRevenueSharePct int
}

func OpenWithConfig(c DatabaseConfig) (*Store, error) {
	driver := strings.TrimSpace(c.Driver)
	if driver == "" || driver == "sqlite3" {
		driver = "sqlite"
	}
	if driver != "sqlite" {
		return nil, fmt.Errorf("unsupported database driver %q; this build supports sqlite", driver)
	}
	dsn := strings.TrimSpace(c.DSN)
	if dsn == "" {
		dsn = "./altoria.db"
	}
	db, err := sql.Open(driver, dsn)
	if err != nil {
		return nil, fmt.Errorf("open database: %w", err)
	}
	if c.MaxOpenConns > 1 {
		_ = db.Close()
		return nil, fmt.Errorf("max_open_conns must be 1 for the current SQLite deployment")
	}
	// The platform currently targets one local SQLite database. A single
	// connection avoids writer races and prevents nested DB calls inside a
	// transaction from deadlocking the connection pool.
	db.SetMaxOpenConns(1)
	db.SetMaxIdleConns(1)

	s := &Store{DB: db}
	if err := db.Ping(); err != nil {
		_ = db.Close()
		return nil, fmt.Errorf("connect database: %w", err)
	}
	if err := s.init(); err != nil {
		_ = db.Close()
		return nil, fmt.Errorf("initialize database: %w", err)
	}
	return s, nil
}

func (s *Store) Close() error {
	if s == nil || s.DB == nil {
		return nil
	}
	return s.DB.Close()
}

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
	// PRAGMAs must be applied on the connection used for the schema work.
	for _, q := range []string{
		`PRAGMA busy_timeout=5000`,
		`PRAGMA foreign_keys=ON`,
		`PRAGMA journal_mode=WAL`,
		`PRAGMA synchronous=NORMAL`,
	} {
		if _, err := s.DB.Exec(q); err != nil {
			return fmt.Errorf("apply sqlite setting %q: %w", q, err)
		}
	}
	schema := []string{
		`CREATE TABLE IF NOT EXISTS users(id INTEGER PRIMARY KEY AUTOINCREMENT,username TEXT UNIQUE NOT NULL,email TEXT UNIQUE NOT NULL,password_hash TEXT NOT NULL,display_name TEXT,bio TEXT DEFAULT '',avatar_url TEXT DEFAULT '',presence INTEGER DEFAULT 0,is_admin INTEGER DEFAULT 0,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS sessions(token TEXT PRIMARY KEY,user_id INTEGER NOT NULL,expires_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS wallets(user_id INTEGER PRIMARY KEY,bricks INTEGER NOT NULL DEFAULT 0)`,
		`CREATE TABLE IF NOT EXISTS platform_settings(key TEXT PRIMARY KEY,value TEXT)`,
		`CREATE TABLE IF NOT EXISTS catalog_items(id INTEGER PRIMARY KEY AUTOINCREMENT,name TEXT,description TEXT,price_bricks INTEGER,asset_type TEXT,asset_blob BLOB,creator_id INTEGER,published INTEGER DEFAULT 0,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS user_inventory(id INTEGER PRIMARY KEY AUTOINCREMENT,user_id INTEGER,catalog_item_id INTEGER,acquired_at INTEGER,equipped INTEGER DEFAULT 0)`,
		`CREATE TABLE IF NOT EXISTS user_avatars(user_id INTEGER PRIMARY KEY,body_colors_json TEXT NOT NULL DEFAULT '{}',updated_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS user_avatar_items(user_id INTEGER NOT NULL,catalog_item_id INTEGER NOT NULL,equipped_at INTEGER NOT NULL,PRIMARY KEY(user_id,catalog_item_id))`,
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

	// Additive migrations keep existing SQLite installations compatible.
	for _, column := range []struct{ name, definition string }{
		{"icon_url", "TEXT NOT NULL DEFAULT ''"},
		{"cover_url", "TEXT NOT NULL DEFAULT ''"},
	} {
		rows, err := s.DB.Query(`PRAGMA table_info(groups)`)
		if err != nil {
			return fmt.Errorf("inspect groups schema: %w", err)
		}
		found := false
		for rows.Next() {
			var cid, notnull, pk int
			var name, typ string
			var defaultValue any
			if err := rows.Scan(&cid, &name, &typ, &notnull, &defaultValue, &pk); err != nil {
				rows.Close()
				return fmt.Errorf("read groups schema: %w", err)
			}
			if name == column.name {
				found = true
			}
		}
		if err := rows.Err(); err != nil {
			rows.Close()
			return err
		}
		rows.Close()
		if !found {
			if _, err := s.DB.Exec(`ALTER TABLE groups ADD COLUMN ` + column.name + ` ` + column.definition); err != nil {
				return fmt.Errorf("migrate groups.%s: %w", column.name, err)
			}
		}
	}
	indexes := []string{
		`CREATE INDEX IF NOT EXISTS idx_sessions_user ON sessions(user_id)`,
		`CREATE INDEX IF NOT EXISTS idx_sessions_expiry ON sessions(expires_at)`,
		`CREATE INDEX IF NOT EXISTS idx_inventory_user ON user_inventory(user_id, acquired_at DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_avatar_items_user ON user_avatar_items(user_id,equipped_at DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_avatar_items_catalog ON user_avatar_items(catalog_item_id)`,
		`CREATE INDEX IF NOT EXISTS idx_games_published ON games(published, updated_at DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_friend_requests_to_status ON friend_requests(to_user_id,status)`,
		`CREATE INDEX IF NOT EXISTS idx_friend_requests_pair ON friend_requests(from_user_id,to_user_id,status)`,
		`CREATE INDEX IF NOT EXISTS idx_chat_members_user ON chat_members(user_id,chat_id)`,
		`CREATE INDEX IF NOT EXISTS idx_messages_chat_id ON messages(chat_id,id)`,
		`CREATE INDEX IF NOT EXISTS idx_transactions_user ON transactions(user_id,id DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_catalog_published ON catalog_items(published,id DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_catalog_creator ON catalog_items(creator_id,published,id DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_games_owner ON games(owner_id,updated_at DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_friends_reverse ON friends(friend_id,user_id)`,
		`CREATE INDEX IF NOT EXISTS idx_forum_posts_forum ON forum_posts(forum_id,created_at DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_forum_replies_post ON forum_replies(post_id,created_at,id)`,
		`CREATE INDEX IF NOT EXISTS idx_group_members_user ON group_members(user_id,group_id)`,
		`CREATE INDEX IF NOT EXISTS idx_groups_owner ON groups(owner_id,created_at DESC)`,
	}
	for _, q := range indexes {
		if _, err := s.DB.Exec(q); err != nil {
			return fmt.Errorf("create database index: %w", err)
		}
	}
	return nil
}

func (s *Store) SeedFromConfig(c BrandConfig) error {
	if s == nil || s.DB == nil {
		return fmt.Errorf("store database is not initialized")
	}
	if c.StartingBalance < 0 {
		return fmt.Errorf("starting_balance cannot be negative")
	}
	vals := map[string]string{
		"brand_name":                c.BrandName,
		"registration_open":         strconvBool(c.RegistrationOpen),
		"max_games_per_user":        strconvI(c.MaxGamesPerUser),
		"currency_name":             c.CurrencyName,
		"economy_enabled":           strconvBool(c.EconomyEnabled),
		"starting_balance":          strconvI64(c.StartingBalance),
		"min_purchase_price":        strconvI64(c.MinPurchasePrice),
		"creator_revenue_share_pct": strconvI(c.CreatorRevenueSharePct),
	}
	tx, err := s.DB.Begin()
	if err != nil {
		return err
	}
	defer tx.Rollback()
	for k, v := range vals {
		if _, err := tx.Exec(`INSERT OR IGNORE INTO platform_settings(key,value) VALUES(?,?)`, k, v); err != nil {
			return fmt.Errorf("seed platform setting %s: %w", k, err)
		}
	}
	return tx.Commit()
}

func strconvBool(v bool) string {
	if v {
		return "true"
	}
	return "false"
}
func strconvI(v int) string     { return fmt.Sprint(v) }
func strconvI64(v int64) string { return fmt.Sprint(v) }

package store

import (
	"database/sql"
	"fmt"
	"strconv"
	"strings"
)

type Store struct{ DB *DB }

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
	db, err := openDB(c)
	if err != nil {
		return nil, fmt.Errorf("open database: %w", err)
	}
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
	if s.DB.dialect == "sqlite" {
		for _, q := range []string{`PRAGMA busy_timeout=5000`, `PRAGMA foreign_keys=ON`, `PRAGMA journal_mode=WAL`, `PRAGMA synchronous=NORMAL`} {
			if _, err := s.DB.Exec(q); err != nil {
				return fmt.Errorf("apply sqlite setting %q: %w", q, err)
			}
		}
	}
	schema := []string{
		`CREATE TABLE IF NOT EXISTS users(id INTEGER PRIMARY KEY AUTOINCREMENT,username TEXT UNIQUE NOT NULL,email TEXT UNIQUE NOT NULL,password_hash TEXT NOT NULL,display_name TEXT,bio TEXT DEFAULT '',avatar_url TEXT DEFAULT '',profile_banner_url TEXT NOT NULL DEFAULT '',website TEXT NOT NULL DEFAULT '',presence INTEGER DEFAULT 0,is_admin INTEGER DEFAULT 0,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS account_restrictions(user_id INTEGER PRIMARY KEY,status TEXT NOT NULL CHECK(status IN ('active','suspended','banned')),reason TEXT NOT NULL DEFAULT '',updated_at INTEGER NOT NULL DEFAULT 0,FOREIGN KEY(user_id) REFERENCES users(id) ON DELETE CASCADE)`,
		`CREATE TABLE IF NOT EXISTS sessions(token TEXT PRIMARY KEY,user_id INTEGER NOT NULL,expires_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS presence_sessions(session_id VARCHAR(64) PRIMARY KEY,user_id BIGINT NOT NULL,auth_token_hash VARCHAR(64) NOT NULL,session_type VARCHAR(16) NOT NULL,game_id BIGINT NOT NULL DEFAULT 0,last_seen_at BIGINT NOT NULL,expires_at BIGINT NOT NULL,created_at BIGINT NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS wallets(user_id INTEGER PRIMARY KEY,bricks INTEGER NOT NULL DEFAULT 0)`,
		`CREATE TABLE IF NOT EXISTS platform_settings(key TEXT PRIMARY KEY,value TEXT)`,
		`CREATE TABLE IF NOT EXISTS catalog_items(id INTEGER PRIMARY KEY AUTOINCREMENT,name TEXT,description TEXT,price_bricks INTEGER,asset_type TEXT,asset_blob BLOB,creator_id INTEGER,published INTEGER DEFAULT 0,created_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS user_inventory(id INTEGER PRIMARY KEY AUTOINCREMENT,user_id INTEGER,catalog_item_id INTEGER,acquired_at INTEGER,equipped INTEGER DEFAULT 0)`,
		`CREATE TABLE IF NOT EXISTS user_avatars(user_id INTEGER PRIMARY KEY,body_colors_json TEXT NOT NULL DEFAULT '{}',updated_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS user_settings(user_id INTEGER PRIMARY KEY,settings_json TEXT NOT NULL DEFAULT '{}',updated_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS user_avatar_items(user_id INTEGER NOT NULL,catalog_item_id INTEGER NOT NULL,equipped_at INTEGER NOT NULL,PRIMARY KEY(user_id,catalog_item_id))`,
		`CREATE TABLE IF NOT EXISTS games(id INTEGER PRIMARY KEY AUTOINCREMENT,owner_id INTEGER,name TEXT,description TEXT,published INTEGER DEFAULT 0,atpf_blob BLOB,created_at INTEGER,updated_at INTEGER)`,
		`CREATE TABLE IF NOT EXISTS game_versions(id INTEGER PRIMARY KEY AUTOINCREMENT,game_id BIGINT NOT NULL,owner_id BIGINT NOT NULL,version_number BIGINT NOT NULL,atpf_blob BLOB NOT NULL,sha256 CHAR(64) NOT NULL,created_at BIGINT NOT NULL,UNIQUE(game_id,version_number),FOREIGN KEY(game_id) REFERENCES games(id) ON DELETE CASCADE)`,
		`CREATE TABLE IF NOT EXISTS game_servers(server_id VARCHAR(64) PRIMARY KEY,game_id BIGINT NOT NULL,game_version BIGINT NOT NULL DEFAULT 0,host VARCHAR(253) NOT NULL,port BIGINT NOT NULL,transport VARCHAR(16) NOT NULL,max_players BIGINT NOT NULL,player_count BIGINT NOT NULL DEFAULT 0,reserved_players BIGINT NOT NULL DEFAULT 0,status VARCHAR(16) NOT NULL,last_heartbeat BIGINT NOT NULL,created_at BIGINT NOT NULL,updated_at BIGINT NOT NULL,FOREIGN KEY(game_id) REFERENCES games(id) ON DELETE CASCADE)`,
		`CREATE TABLE IF NOT EXISTS game_join_tickets(ticket_hash CHAR(64) PRIMARY KEY,user_id BIGINT NOT NULL,game_id BIGINT NOT NULL,server_id VARCHAR(64) NOT NULL,expires_at BIGINT NOT NULL,created_at BIGINT NOT NULL,redeemed_at BIGINT NOT NULL DEFAULT 0,FOREIGN KEY(game_id) REFERENCES games(id) ON DELETE CASCADE)`,
		`CREATE TABLE IF NOT EXISTS development_assets(id INTEGER PRIMARY KEY AUTOINCREMENT,owner_id INTEGER NOT NULL,name VARCHAR(128) NOT NULL,description VARCHAR(4000) NOT NULL DEFAULT '',asset_type VARCHAR(64) NOT NULL,format VARCHAR(16) NOT NULL,asset_blob BLOB NOT NULL,sha256 CHAR(64) NOT NULL,visibility VARCHAR(16) NOT NULL DEFAULT 'private',created_at INTEGER NOT NULL,updated_at INTEGER NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS development_asset_versions(id INTEGER PRIMARY KEY AUTOINCREMENT,asset_id BIGINT NOT NULL,owner_id BIGINT NOT NULL,version_number BIGINT NOT NULL,asset_blob BLOB NOT NULL,sha256 CHAR(64) NOT NULL,comment VARCHAR(1000) NOT NULL DEFAULT '',created_at BIGINT NOT NULL,UNIQUE(asset_id,version_number),FOREIGN KEY(asset_id) REFERENCES development_assets(id) ON DELETE CASCADE)`,
		`CREATE TABLE IF NOT EXISTS asset_upload_sessions(upload_id VARCHAR(64) PRIMARY KEY,asset_id BIGINT NOT NULL DEFAULT 0,owner_id BIGINT NOT NULL,name VARCHAR(128) NOT NULL,description VARCHAR(4000) NOT NULL DEFAULT '',asset_type VARCHAR(64) NOT NULL,format VARCHAR(16) NOT NULL,visibility VARCHAR(16) NOT NULL,total_bytes BIGINT NOT NULL,chunk_size BIGINT NOT NULL,expected_sha256 CHAR(64) NOT NULL,created_at BIGINT NOT NULL,expires_at BIGINT NOT NULL)`,
		`CREATE TABLE IF NOT EXISTS asset_upload_chunks(upload_id VARCHAR(64) NOT NULL,chunk_index BIGINT NOT NULL,chunk_blob BLOB NOT NULL,sha256 CHAR(64) NOT NULL,created_at BIGINT NOT NULL,PRIMARY KEY(upload_id,chunk_index),FOREIGN KEY(upload_id) REFERENCES asset_upload_sessions(upload_id) ON DELETE CASCADE)`,
		`CREATE TABLE IF NOT EXISTS game_assets(game_id BIGINT NOT NULL,asset_id BIGINT NOT NULL,required INTEGER NOT NULL DEFAULT 1,created_at INTEGER NOT NULL,PRIMARY KEY(game_id,asset_id),FOREIGN KEY(game_id) REFERENCES games(id) ON DELETE CASCADE,FOREIGN KEY(asset_id) REFERENCES development_assets(id) ON DELETE RESTRICT)`,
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
		`CREATE TABLE IF NOT EXISTS group_roles(group_id INTEGER NOT NULL,name TEXT NOT NULL,permissions_json TEXT NOT NULL,position INTEGER NOT NULL DEFAULT 0,created_at INTEGER NOT NULL,PRIMARY KEY(group_id,name))`,
		`CREATE TABLE IF NOT EXISTS group_invites(id INTEGER PRIMARY KEY AUTOINCREMENT,group_id INTEGER NOT NULL,invited_user_id INTEGER NOT NULL,invited_by INTEGER NOT NULL,created_at INTEGER NOT NULL,UNIQUE(group_id,invited_user_id))`,
		`CREATE TABLE IF NOT EXISTS group_bans(group_id INTEGER NOT NULL,user_id INTEGER NOT NULL,banned_by INTEGER NOT NULL,reason TEXT NOT NULL DEFAULT '',created_at INTEGER NOT NULL,PRIMARY KEY(group_id,user_id))`,
		`CREATE TABLE IF NOT EXISTS group_wall_posts(id INTEGER PRIMARY KEY AUTOINCREMENT,group_id BIGINT NOT NULL,author_id BIGINT NOT NULL,body TEXT NOT NULL,created_at BIGINT NOT NULL,FOREIGN KEY(group_id) REFERENCES groups(id) ON DELETE CASCADE,FOREIGN KEY(author_id) REFERENCES users(id) ON DELETE CASCADE)`,
		`CREATE TABLE IF NOT EXISTS group_announcements(id INTEGER PRIMARY KEY AUTOINCREMENT,group_id BIGINT NOT NULL,author_id BIGINT NOT NULL,title VARCHAR(120) NOT NULL,body TEXT NOT NULL,created_at BIGINT NOT NULL,updated_at BIGINT NOT NULL,FOREIGN KEY(group_id) REFERENCES groups(id) ON DELETE CASCADE,FOREIGN KEY(author_id) REFERENCES users(id) ON DELETE CASCADE)`,
	}
	for _, q := range schema {
		if _, err := s.DB.Exec(q); err != nil {
			return err
		}
	}

	// Older versions allowed repeated inventory rows for the same account and
	// catalog item. Collapse legacy duplicates before adding the uniqueness
	// constraint; the oldest acquisition row is retained.
	if _, err := s.DB.Exec(`DELETE FROM user_inventory WHERE id NOT IN (SELECT keep_id FROM (SELECT MIN(id) AS keep_id FROM user_inventory GROUP BY user_id,catalog_item_id) AS unique_inventory_rows)`); err != nil {
		return fmt.Errorf("deduplicate legacy user inventory: %w", err)
	}

	// Additive migrations keep existing SQLite installations compatible.
	for _, tableColumn := range []struct{ table, name, definition string }{
		{"groups", "icon_url", "TEXT NOT NULL DEFAULT ''"},
		{"groups", "cover_url", "TEXT NOT NULL DEFAULT ''"},
		{"users", "profile_banner_url", "TEXT NOT NULL DEFAULT ''"},
		{"users", "website", "TEXT NOT NULL DEFAULT ''"},
		{"asset_upload_sessions", "asset_id", "BIGINT NOT NULL DEFAULT 0"},
		{"game_servers", "reserved_players", "BIGINT NOT NULL DEFAULT 0"},
		{"game_servers", "game_version", "BIGINT NOT NULL DEFAULT 0"},
	} {
		var exists int
		var check string
		switch s.DB.dialect {
		case "postgres":
			check = `SELECT COUNT(*) FROM information_schema.columns WHERE table_schema=current_schema() AND table_name=? AND column_name=?`
		case "mysql":
			check = `SELECT COUNT(*) FROM information_schema.columns WHERE table_schema=DATABASE() AND table_name=? AND column_name=?`
		default:
			check = `SELECT COUNT(*) FROM pragma_table_info(?) WHERE name=?`
		}
		if err := s.DB.QueryRow(check, tableColumn.table, tableColumn.name).Scan(&exists); err != nil {
			return fmt.Errorf("inspect %s schema: %w", tableColumn.table, err)
		}
		if exists == 0 {
			if _, err := s.DB.Exec(`ALTER TABLE ` + tableColumn.table + ` ADD COLUMN ` + tableColumn.name + ` ` + tableColumn.definition); err != nil {
				return fmt.Errorf("migrate %s.%s: %w", tableColumn.table, tableColumn.name, err)
			}
		}
	}
	indexes := []string{
		`CREATE INDEX IF NOT EXISTS idx_sessions_user ON sessions(user_id)`,
		`CREATE INDEX IF NOT EXISTS idx_sessions_expiry ON sessions(expires_at)`,
		`CREATE INDEX IF NOT EXISTS idx_presence_sessions_user_expiry ON presence_sessions(user_id,expires_at)`,
		`CREATE INDEX IF NOT EXISTS idx_presence_sessions_auth_token ON presence_sessions(auth_token_hash)`,
		`CREATE INDEX IF NOT EXISTS idx_inventory_user ON user_inventory(user_id, acquired_at DESC)`,
		`CREATE UNIQUE INDEX IF NOT EXISTS ux_user_inventory_owner_item ON user_inventory(user_id,catalog_item_id)`,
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
		`CREATE INDEX IF NOT EXISTS idx_game_versions_game ON game_versions(game_id,version_number DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_game_servers_matchmaking ON game_servers(game_id,status,last_heartbeat,player_count)`,
		`CREATE INDEX IF NOT EXISTS idx_game_servers_matchmaking_version ON game_servers(game_id,game_version,status,last_heartbeat,player_count)`,
		`CREATE INDEX IF NOT EXISTS idx_game_join_tickets_expiry ON game_join_tickets(expires_at)`,
		`CREATE INDEX IF NOT EXISTS idx_game_join_tickets_server ON game_join_tickets(server_id,expires_at)`,
		`CREATE INDEX IF NOT EXISTS idx_development_assets_owner ON development_assets(owner_id,updated_at DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_development_asset_versions_asset ON development_asset_versions(asset_id,version_number DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_asset_upload_sessions_expiry ON asset_upload_sessions(expires_at)`,
		`CREATE INDEX IF NOT EXISTS idx_asset_upload_sessions_owner ON asset_upload_sessions(owner_id,created_at DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_game_assets_asset ON game_assets(asset_id,game_id)`,
		`CREATE INDEX IF NOT EXISTS idx_friends_reverse ON friends(friend_id,user_id)`,
		`CREATE INDEX IF NOT EXISTS idx_forum_posts_forum ON forum_posts(forum_id,created_at DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_forum_replies_post ON forum_replies(post_id,created_at,id)`,
		`CREATE INDEX IF NOT EXISTS idx_group_members_user ON group_members(user_id,group_id)`,
		`CREATE INDEX IF NOT EXISTS idx_groups_owner ON groups(owner_id,created_at DESC)`,
	}
	indexes = append(indexes,
		`CREATE INDEX IF NOT EXISTS idx_group_roles_group ON group_roles(group_id,position,name)`,
		`CREATE INDEX IF NOT EXISTS idx_group_invites_user ON group_invites(invited_user_id,group_id)`,
		`CREATE INDEX IF NOT EXISTS idx_group_bans_user ON group_bans(user_id,group_id)`,
		`CREATE INDEX IF NOT EXISTS idx_group_wall_posts_group_created ON group_wall_posts(group_id,created_at DESC,id DESC)`,
		`CREATE INDEX IF NOT EXISTS idx_group_announcements_group_created ON group_announcements(group_id,created_at DESC,id DESC)`,
	)
	for _, q := range indexes {
		if _, err := s.DB.Exec(q); err != nil {
			if s.DB.dialect == "mysql" && (strings.Contains(strings.ToLower(err.Error()), "duplicate key name") || strings.Contains(strings.ToLower(err.Error()), "already exists")) {
				continue
			}
			return fmt.Errorf("create database index: %w", err)
		}
	}

	// Older catalog purchase flows could write the purchase ledger without
	// creating the corresponding user_inventory row. Reconcile those durable
	// purchase records on every startup; the unique owner/item index makes this
	// migration idempotent and prevents duplicate ownership rows.
	if err := s.backfillInventoryFromPurchaseTransactions(); err != nil {
		return fmt.Errorf("backfill catalog purchases into inventory: %w", err)
	}

	// Populate the standard role set for both new and pre-existing groups.
	defaultRoles := []struct {
		name, permissions string
		position          int
	}{
		{"owner", `{"manage_group":true,"manage_roles":true,"manage_members":true,"kick_members":true,"ban_members":true,"invite_members":true,"manage_messages":true}`, 0},
		{"admin", `{"manage_group":true,"manage_roles":false,"manage_members":true,"kick_members":true,"ban_members":true,"invite_members":true,"manage_messages":true}`, 1},
		{"moderator", `{"manage_group":false,"manage_roles":false,"manage_members":false,"kick_members":true,"ban_members":false,"invite_members":true,"manage_messages":true}`, 2},
		{"member", `{"manage_group":false,"manage_roles":false,"manage_members":false,"kick_members":false,"ban_members":false,"invite_members":false,"manage_messages":false}`, 3},
	}
	for _, role := range defaultRoles {
		if _, err := s.DB.Exec(`INSERT OR IGNORE INTO group_roles(group_id,name,permissions_json,position,created_at) SELECT id,?,?,?,strftime('%s','now') FROM groups`, role.name, role.permissions, role.position); err != nil {
			return fmt.Errorf("seed group role %s: %w", role.name, err)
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

// BackfillUserInventoryFromPurchaseTransactions restores missing ownership
// rows for one account from the durable catalog purchase ledger. It only
// accepts the exact description format written by PurchaseCatalogItem
// ("Catalog purchase #<id>"); unrelated economy transactions are ignored.
// This is also called by inventory reads so purchases made by an older server
// process are repaired without requiring another restart.
func (s *Store) BackfillUserInventoryFromPurchaseTransactions(userID int64) error {
	if s == nil || s.DB == nil || userID <= 0 {
		return fmt.Errorf("store and a positive user id are required")
	}
	rows, err := s.DB.Query(`SELECT description,created_at FROM transactions WHERE user_id=? AND kind=?`, userID, "purchase")
	if err != nil {
		return err
	}
	type purchaseRecord struct {
		catalogItemID int64
		acquiredAt    int64
	}
	const descriptionPrefix = "Catalog purchase #"
	records := make([]purchaseRecord, 0)
	for rows.Next() {
		var createdAt sql.NullInt64
		var description sql.NullString
		if err := rows.Scan(&description, &createdAt); err != nil {
			_ = rows.Close()
			return err
		}
		if !description.Valid {
			continue
		}
		descriptionText := strings.TrimSpace(description.String)
		if !strings.HasPrefix(descriptionText, descriptionPrefix) {
			continue
		}
		catalogItemID, parseErr := strconv.ParseInt(strings.TrimSpace(strings.TrimPrefix(descriptionText, descriptionPrefix)), 10, 64)
		if parseErr != nil || catalogItemID <= 0 {
			continue
		}
		acquiredAt := int64(0)
		if createdAt.Valid {
			acquiredAt = createdAt.Int64
		}
		records = append(records, purchaseRecord{catalogItemID: catalogItemID, acquiredAt: acquiredAt})
	}
	if err := rows.Err(); err != nil {
		_ = rows.Close()
		return err
	}
	if err := rows.Close(); err != nil {
		return err
	}
	for _, record := range records {
		if _, err := s.DB.Exec(
			`INSERT OR IGNORE INTO user_inventory(user_id,catalog_item_id,acquired_at) VALUES(?,?,?)`,
			userID, record.catalogItemID, record.acquiredAt,
		); err != nil {
			return fmt.Errorf("restore user %d catalog item %d: %w", userID, record.catalogItemID, err)
		}
	}
	return nil
}

// backfillInventoryFromPurchaseTransactions restores legacy catalog ownership
// rows from the purchase ledger at startup. The user-specific version above is
// also used by inventory reads to repair purchases added while this process is
// running. Re-running either migration is safe because user_inventory has a
// unique index on (user_id,catalog_item_id).
func (s *Store) backfillInventoryFromPurchaseTransactions() error {
	rows, err := s.DB.Query(`SELECT user_id,description,created_at FROM transactions WHERE kind=?`, "purchase")
	if err != nil {
		return err
	}

	type purchaseRecord struct {
		userID        int64
		catalogItemID int64
		acquiredAt    int64
	}
	const descriptionPrefix = "Catalog purchase #"
	records := make([]purchaseRecord, 0)
	for rows.Next() {
		var userID, createdAt sql.NullInt64
		var description sql.NullString
		if err := rows.Scan(&userID, &description, &createdAt); err != nil {
			_ = rows.Close()
			return err
		}
		if !userID.Valid || !description.Valid || userID.Int64 <= 0 {
			continue
		}
		descriptionText := strings.TrimSpace(description.String)
		if !strings.HasPrefix(descriptionText, descriptionPrefix) {
			continue
		}
		catalogItemID, parseErr := strconv.ParseInt(strings.TrimSpace(strings.TrimPrefix(descriptionText, descriptionPrefix)), 10, 64)
		if parseErr != nil || catalogItemID <= 0 {
			continue
		}
		acquiredAt := int64(0)
		if createdAt.Valid {
			acquiredAt = createdAt.Int64
		}
		records = append(records, purchaseRecord{userID: userID.Int64, catalogItemID: catalogItemID, acquiredAt: acquiredAt})
	}
	if err := rows.Err(); err != nil {
		_ = rows.Close()
		return err
	}
	if err := rows.Close(); err != nil {
		return err
	}

	for _, record := range records {
		if _, err := s.DB.Exec(
			`INSERT OR IGNORE INTO user_inventory(user_id,catalog_item_id,acquired_at) VALUES(?,?,?)`,
			record.userID, record.catalogItemID, record.acquiredAt,
		); err != nil {
			return fmt.Errorf("restore user %d catalog item %d: %w", record.userID, record.catalogItemID, err)
		}
	}
	return nil
}

package store

import (
	"strings"
	"testing"
)

func TestPostgresSQLAdaptation(t *testing.T) {
	db := &DB{dialect: "postgres"}
	got := db.adapt(`SELECT id FROM groups WHERE owner_id=? AND name=? COLLATE NOCASE`)
	for _, want := range []string{`FROM "groups"`, `owner_id=$1`, `LOWER(name)=LOWER($2)`} {
		if !strings.Contains(got, want) {
			t.Fatalf("adapted query %q does not contain %q", got, want)
		}
	}
}
func TestPostgresIgnoreInsertAdaptation(t *testing.T) {
	db := &DB{dialect: "postgres"}
	got := db.adapt(`INSERT OR IGNORE INTO friends(user_id,friend_id) VALUES(?,?)`)
	if !strings.Contains(got, `ON CONFLICT DO NOTHING`) || !strings.Contains(got, `$1`) {
		t.Fatalf("unexpected PostgreSQL ignore insert: %q", got)
	}
}
func TestMySQLSQLAdaptation(t *testing.T) {
	db := &DB{dialect: "mysql"}
	got := db.adapt(`INSERT OR IGNORE INTO groups(name) VALUES(?)`)
	if !strings.Contains(got, "INSERT IGNORE INTO `groups`") {
		t.Fatalf("unexpected MySQL insert: %q", got)
	}
	upsert := db.adapt(`INSERT INTO user_settings(user_id,settings_json) VALUES(?,?) ON CONFLICT(user_id) DO UPDATE SET settings_json=excluded.settings_json`)
	if !strings.Contains(upsert, "ON DUPLICATE KEY UPDATE") || !strings.Contains(upsert, "VALUES(settings_json)") {
		t.Fatalf("unexpected MySQL upsert: %q", upsert)
	}
	ddl := db.adapt(`CREATE TABLE IF NOT EXISTS groups(id INTEGER PRIMARY KEY AUTOINCREMENT)`)
	if !strings.Contains(ddl, "CREATE TABLE IF NOT EXISTS `groups`") {
		t.Fatalf("reserved table name was not quoted in DDL: %q", ddl)
	}
	keyQuery := db.adapt(`SELECT key,value FROM platform_settings WHERE key=? ORDER BY key`)
	if !strings.Contains(keyQuery, "`key`") {
		t.Fatalf("MySQL reserved key identifier was not quoted: %q", keyQuery)
	}
	indexedDDL := db.adapt(`CREATE TABLE IF NOT EXISTS sessions(token TEXT PRIMARY KEY,user_id INTEGER);`)
	if !strings.Contains(indexedDDL, "token VARCHAR(191) PRIMARY KEY") {
		t.Fatalf("MySQL text primary key was not converted: %q", indexedDDL)
	}
	roleDDL := db.adapt(`CREATE TABLE IF NOT EXISTS group_roles(group_id INTEGER,name TEXT NOT NULL,permissions_json TEXT,PRIMARY KEY(group_id,name))`)
	if !strings.Contains(roleDDL, "name VARCHAR(191) NOT NULL") {
		t.Fatalf("MySQL composite text key was not converted: %q", roleDDL)
	}
}
func TestPostgresGeneratedIDDetection(t *testing.T) {
	for _, query := range []string{`INSERT INTO users(username) VALUES($1)`, `INSERT INTO "groups"(name) VALUES($1)`} {
		if !isInsert(query) {
			t.Fatalf("expected generated ID support for %q", query)
		}
	}
}

func TestPostgresGroupContentInsertReturnsGeneratedIDs(t *testing.T) {
	for _, query := range []string{
		`INSERT INTO group_wall_posts(group_id,author_id,body,created_at) VALUES($1,$2,$3,$4)`,
		`INSERT INTO group_announcements(group_id,author_id,title,body,created_at,updated_at) VALUES($1,$2,$3,$4,$5,$6)`,
	} {
		if !isInsert(query) {
			t.Fatalf("expected generated ID support for %q", query)
		}
	}
}

func TestMySQLGroupContentForeignKeysQuoteGroupsTable(t *testing.T) {
	db := &DB{dialect: "mysql"}
	got := db.adapt(`CREATE TABLE IF NOT EXISTS group_wall_posts(id INTEGER PRIMARY KEY AUTOINCREMENT,group_id BIGINT NOT NULL,FOREIGN KEY(group_id) REFERENCES groups(id) ON DELETE CASCADE)`)
	if !strings.Contains(got, "REFERENCES `groups`(id)") {
		t.Fatalf("MySQL group foreign key did not quote reserved groups table: %q", got)
	}
}

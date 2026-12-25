package store

import (
	"database/sql"
	"database/sql/driver"
	"fmt"
	"regexp"
	"strings"

	_ "github.com/go-sql-driver/mysql"
	_ "github.com/jackc/pgx/v5/stdlib"
	_ "modernc.org/sqlite"
)

// DB centralizes SQL dialect adaptation so every /altoriaplay-service handler
// uses the same parameter and SQL compatibility rules.
type DB struct {
	raw     *sql.DB
	dialect string
}
type Tx struct {
	raw *sql.Tx
	db  *DB
}
type insertResult struct {
	id   int64
	rows int64
	err  error
}

func (r insertResult) LastInsertId() (int64, error) { return r.id, r.err }
func (r insertResult) RowsAffected() (int64, error) { return r.rows, r.err }

func openDB(c DatabaseConfig) (*DB, error) {
	d := strings.ToLower(strings.TrimSpace(c.Driver))
	if d == "" || d == "sqlite3" {
		d = "sqlite"
	}
	driverName := d
	switch d {
	case "sqlite":
		driverName = "sqlite"
	case "postgres", "postgresql":
		d = "postgres"
		driverName = "pgx"
	case "mysql":
	default:
		return nil, fmt.Errorf("unsupported database driver %q (use sqlite, postgres, or mysql)", c.Driver)
	}
	raw, err := sql.Open(driverName, c.DSN)
	if err != nil {
		return nil, err
	}
	max := c.MaxOpenConns
	if max <= 0 {
		if d == "sqlite" {
			max = 1
		} else {
			max = 10
		}
	}
	raw.SetMaxOpenConns(max)
	raw.SetMaxIdleConns(max)
	if d == "sqlite" {
		raw.SetMaxOpenConns(1)
		raw.SetMaxIdleConns(1)
	}
	return &DB{raw: raw, dialect: d}, nil
}
func (d *DB) Close() error { return d.raw.Close() }
func (d *DB) Ping() error  { return d.raw.Ping() }
func (d *DB) Begin() (*Tx, error) {
	t, e := d.raw.Begin()
	if e != nil {
		return nil, e
	}
	return &Tx{raw: t, db: d}, nil
}
func (d *DB) Exec(q string, args ...any) (sql.Result, error) {
	q = d.adapt(q)
	if d.dialect == "postgres" && isInsert(q) && !strings.Contains(strings.ToUpper(q), " RETURNING ") {
		var id int64
		e := d.raw.QueryRow(q+" RETURNING id", args...).Scan(&id)
		if e == nil {
			return insertResult{id: id, rows: 1}, nil
		}
		if e == sql.ErrNoRows {
			return insertResult{rows: 0}, nil
		}
		return nil, e
	}
	return d.raw.Exec(q, args...)
}
func (d *DB) Query(q string, args ...any) (*sql.Rows, error) { return d.raw.Query(d.adapt(q), args...) }
func (d *DB) QueryRow(q string, args ...any) *sql.Row        { return d.raw.QueryRow(d.adapt(q), args...) }
func (t *Tx) Exec(q string, args ...any) (sql.Result, error) {
	q = t.db.adapt(q)
	if t.db.dialect == "postgres" && isInsert(q) && !strings.Contains(strings.ToUpper(q), " RETURNING ") {
		var id int64
		e := t.raw.QueryRow(q+" RETURNING id", args...).Scan(&id)
		if e == nil {
			return insertResult{id: id, rows: 1}, nil
		}
		if e == sql.ErrNoRows {
			return insertResult{rows: 0}, nil
		}
		return nil, e
	}
	return t.raw.Exec(q, args...)
}
func (t *Tx) Query(q string, args ...any) (*sql.Rows, error) {
	return t.raw.Query(t.db.adapt(q), args...)
}
func (t *Tx) QueryRow(q string, args ...any) *sql.Row { return t.raw.QueryRow(t.db.adapt(q), args...) }
func (t *Tx) Commit() error                           { return t.raw.Commit() }
func (t *Tx) Rollback() error                         { return t.raw.Rollback() }

func isInsert(q string) bool {
	u := strings.ToUpper(strings.TrimSpace(q))
	if !strings.HasPrefix(u, "INSERT INTO ") {
		return false
	}
	for _, table := range []string{"USERS", "CATALOG_ITEMS", "USER_INVENTORY", "GAMES", "FRIEND_REQUESTS", "CHATS", "MESSAGES", "TRANSACTIONS", "FORUMS", "FORUM_POSTS", "FORUM_REPLIES", "GROUPS", "GROUP_WALL_POSTS", "GROUP_ANNOUNCEMENTS", "DEVELOPMENT_ASSETS", "DEVELOPMENT_ASSET_VERSIONS"} {
		if strings.HasPrefix(u, "INSERT INTO "+table+"(") || strings.HasPrefix(u, "INSERT INTO "+table+" (") ||
			strings.HasPrefix(u, "INSERT INTO \""+table+"\"(") || strings.HasPrefix(u, "INSERT INTO \""+table+"\" (") {
			return true
		}
	}
	return false
}

var groupsIdentifier = regexp.MustCompile(`(?i)\b(FROM|JOIN|UPDATE|INTO|TABLE(?:\s+IF\s+NOT\s+EXISTS)?|ON|REFERENCES)\s+groups\b`)
var mysqlIndexedText = regexp.MustCompile(`(?i)(\b[a-z_][a-z0-9_]*\s+)TEXT(\s+(?:UNIQUE|PRIMARY KEY))`)
var mysqlKeyIdentifier = regexp.MustCompile(`(?i)\bkey\b`)
var mysqlValueIdentifier = regexp.MustCompile(`(?i)\bvalue\b`)
var mysqlUpsert = regexp.MustCompile(`(?i)ON CONFLICT\s*\([^)]*\)\s*DO UPDATE SET`)
var excludedColumn = regexp.MustCompile(`(?i)excluded\.([a-z_][a-z0-9_]*)`)
var noCaseParam = regexp.MustCompile(`(?i)([a-z_][a-z0-9_.]*)\s*=\s*\?\s+COLLATE\s+NOCASE`)

func (d *DB) adapt(q string) string {
	u := strings.ToUpper(strings.TrimSpace(q))
	if d.dialect == "sqlite" {
		return q
	}
	if strings.HasPrefix(u, "PRAGMA ") {
		return ""
	}
	q = noCaseParam.ReplaceAllString(q, "LOWER($1)=LOWER(?)")
	q = strings.ReplaceAll(q, " COLLATE NOCASE", "")
	quotedGroups := `"groups"`
	if d.dialect == "mysql" {
		quotedGroups = "`groups`"
	}
	q = groupsIdentifier.ReplaceAllString(q, "${1} "+quotedGroups)
	if d.dialect == "postgres" {
		ignoreInsert := strings.Contains(strings.ToUpper(q), "INSERT OR IGNORE INTO")
		q = strings.ReplaceAll(q, "INSERT OR IGNORE INTO", "INSERT INTO")
		if ignoreInsert && !strings.Contains(strings.ToUpper(q), " ON CONFLICT ") {
			q += " ON CONFLICT DO NOTHING"
		}
		q = strings.ReplaceAll(q, "strftime('%s','now')", "CAST(EXTRACT(EPOCH FROM CURRENT_TIMESTAMP) AS BIGINT)")
		q = strings.ReplaceAll(q, " BLOB", " BYTEA")
	} else {
		q = strings.ReplaceAll(q, "INSERT OR IGNORE INTO", "INSERT IGNORE INTO")
		// Convert TEXT columns used in keys before quoting the reserved KEY
		// identifier; otherwise PRIMARY KEY is corrupted into PRIMARY `key`.
		q = mysqlIndexedText.ReplaceAllString(q, "${1}VARCHAR(191)${2}")
		q = strings.ReplaceAll(q, "name TEXT NOT NULL,permissions_json", "name VARCHAR(191) NOT NULL,permissions_json")
		// Quote the reserved column name `key` without corrupting SQL
		// constraint keywords such as PRIMARY KEY and FOREIGN KEY.
		q = regexp.MustCompile(`(?i)\bPRIMARY\s+KEY\b`).ReplaceAllString(q, "PRIMARY __ALTORIA_PRIMARY_KEY__")
		q = regexp.MustCompile(`(?i)\bFOREIGN\s+KEY\b`).ReplaceAllString(q, "FOREIGN __ALTORIA_FOREIGN_KEY__")
		q = mysqlKeyIdentifier.ReplaceAllString(q, "`key`")
		q = strings.ReplaceAll(q, "PRIMARY __ALTORIA_PRIMARY_KEY__", "PRIMARY KEY")
		q = strings.ReplaceAll(q, "FOREIGN __ALTORIA_FOREIGN_KEY__", "FOREIGN KEY")
		q = mysqlValueIdentifier.ReplaceAllString(q, "`value`")
		q = mysqlUpsert.ReplaceAllString(q, "ON DUPLICATE KEY UPDATE")
		q = excludedColumn.ReplaceAllString(q, "VALUES($1)")
		q = strings.ReplaceAll(q, "strftime('%s','now')", "UNIX_TIMESTAMP()")
		q = strings.ReplaceAll(q, "CREATE UNIQUE INDEX IF NOT EXISTS", "CREATE UNIQUE INDEX")
		q = strings.ReplaceAll(q, "CREATE INDEX IF NOT EXISTS", "CREATE INDEX")
		q = strings.ReplaceAll(q, " BLOB", " LONGBLOB")
	}
	if strings.Contains(strings.ToUpper(q), "INTEGER PRIMARY KEY AUTOINCREMENT") {
		if d.dialect == "postgres" {
			q = strings.ReplaceAll(q, "INTEGER PRIMARY KEY AUTOINCREMENT", "BIGSERIAL PRIMARY KEY")
		} else {
			q = strings.ReplaceAll(q, "INTEGER PRIMARY KEY AUTOINCREMENT", "BIGINT AUTO_INCREMENT PRIMARY KEY")
		}
	}
	if d.dialect == "postgres" {
		var b strings.Builder
		n := 0
		for _, r := range q {
			if r == '?' {
				n++
				fmt.Fprintf(&b, "$%d", n)
			} else {
				b.WriteRune(r)
			}
		}
		q = b.String()
	} else {
		// MySQL uses '?' placeholders, as does SQLite.
	}
	return q
}

// Keep database/sql's driver.Result contract explicit for dialect-generated IDs.
var _ driver.Result = insertResult{}

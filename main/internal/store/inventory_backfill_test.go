package store

import (
	"path/filepath"
	"testing"
)

func TestBackfillInventoryFromPurchaseTransactions(t *testing.T) {
	st, err := OpenWithConfig(DatabaseConfig{
		Driver: "sqlite", DSN: filepath.Join(t.TempDir(), "inventory-backfill.db"), MaxOpenConns: 1,
	})
	if err != nil {
		t.Fatalf("open test store: %v", err)
	}
	defer st.Close()

	if _, err := st.DB.Exec(
		`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`,
		"legacy-buyer", "legacy-buyer@example.test", "unused", 0, 100,
	); err != nil {
		t.Fatalf("insert buyer: %v", err)
	}
	if _, err := st.DB.Exec(
		`INSERT INTO transactions(user_id,amount,kind,description,created_at) VALUES(?,?,?,?,?)`,
		1, -25, "purchase", "Catalog purchase #42", 123456,
	); err != nil {
		t.Fatalf("insert legacy purchase ledger row: %v", err)
	}
	if _, err := st.DB.Exec(
		`INSERT INTO transactions(user_id,amount,kind,description,created_at) VALUES(?,?,?,?,?)`,
		1, -5, "purchase", "Unrelated purchase record", 123457,
	); err != nil {
		t.Fatalf("insert unrelated purchase ledger row: %v", err)
	}

	if err := st.backfillInventoryFromPurchaseTransactions(); err != nil {
		t.Fatalf("backfill inventory: %v", err)
	}
	// Re-running the migration must not duplicate ownership.
	if err := st.backfillInventoryFromPurchaseTransactions(); err != nil {
		t.Fatalf("repeat backfill inventory: %v", err)
	}

	var count int
	var acquiredAt int64
	if err := st.DB.QueryRow(
		`SELECT COUNT(*),COALESCE(MAX(acquired_at),0) FROM user_inventory WHERE user_id=? AND catalog_item_id=?`,
		1, 42,
	).Scan(&count, &acquiredAt); err != nil {
		t.Fatalf("read restored inventory row: %v", err)
	}
	if count != 1 || acquiredAt != 123456 {
		t.Fatalf("restored inventory = count %d acquired_at %d; want count 1 acquired_at 123456", count, acquiredAt)
	}

	if err := st.DB.QueryRow(
		`SELECT COUNT(*) FROM user_inventory WHERE user_id=? AND catalog_item_id=?`,
		1, 5,
	).Scan(&count); err != nil {
		t.Fatalf("check unrelated purchase was ignored: %v", err)
	}
	if count != 0 {
		t.Fatalf("unrelated purchase description created %d inventory rows", count)
	}
}

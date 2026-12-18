package handlers

import (
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"strconv"
	"testing"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func TestPurchaseCatalogItemCannotChargeTwice(t *testing.T) {
	st, err := store.OpenWithConfig(store.DatabaseConfig{
		Driver: "sqlite", DSN: filepath.Join(t.TempDir(), "catalog-purchase.db"), MaxOpenConns: 1,
	})
	if err != nil {
		t.Fatalf("open test store: %v", err)
	}
	defer st.Close()

	now := time.Now().Unix()
	for _, user := range []struct {
		username string
		email    string
	}{
		{username: "buyer", email: "buyer@example.test"},
		{username: "creator", email: "creator@example.test"},
	} {
		if _, err := st.DB.Exec(
			`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`,
			user.username, user.email, "unused", 0, now,
		); err != nil {
			t.Fatalf("insert %s: %v", user.username, err)
		}
	}
	if _, err := st.DB.Exec(`INSERT INTO wallets(user_id,bricks) VALUES(1,100)`); err != nil {
		t.Fatalf("create buyer wallet: %v", err)
	}
	itemResult, err := st.DB.Exec(
		`INSERT INTO catalog_items(name,description,price_bricks,asset_type,asset_blob,creator_id,published,created_at) VALUES(?,?,?,?,?,?,1,?)`,
		"Test Hat", "Purchase regression item", 10, "Hat", []byte("test asset"), 2, now,
	)
	if err != nil {
		t.Fatalf("create catalog item: %v", err)
	}
	itemID, err := itemResult.LastInsertId()
	if err != nil {
		t.Fatalf("read catalog item id: %v", err)
	}

	manager := auth.New(time.Hour)
	token, err := manager.Issue(st, 1)
	if err != nil {
		t.Fatalf("issue buyer session: %v", err)
	}

	purchase := func() *httptest.ResponseRecorder {
		req := httptest.NewRequest(http.MethodPost, "/catalog/"+strconv.FormatInt(itemID, 10)+"/purchase", nil)
		req.Header.Set("Authorization", "Bearer "+token)
		req.SetPathValue("id", strconv.FormatInt(itemID, 10))
		rec := httptest.NewRecorder()
		PurchaseCatalogItem(st, manager).ServeHTTP(rec, req)
		return rec
	}

	first := purchase()
	if first.Code != http.StatusOK {
		t.Fatalf("first purchase should succeed, got %d: %s", first.Code, first.Body.String())
	}

	second := purchase()
	if second.Code != http.StatusConflict {
		t.Fatalf("second purchase should be rejected with 409, got %d: %s", second.Code, second.Body.String())
	}

	var buyerBalance, creatorBalance int64
	if err := st.DB.QueryRow(`SELECT bricks FROM wallets WHERE user_id=1`).Scan(&buyerBalance); err != nil {
		t.Fatalf("read buyer wallet: %v", err)
	}
	if err := st.DB.QueryRow(`SELECT bricks FROM wallets WHERE user_id=2`).Scan(&creatorBalance); err != nil {
		t.Fatalf("read creator wallet: %v", err)
	}
	if buyerBalance != 90 {
		t.Fatalf("buyer should be charged exactly once: balance=%d, want 90", buyerBalance)
	}
	if creatorBalance != 7 {
		t.Fatalf("creator should receive exactly one payout: balance=%d, want 7", creatorBalance)
	}

	var inventoryCount, purchaseTransactionCount int
	if err := st.DB.QueryRow(`SELECT COUNT(*) FROM user_inventory WHERE user_id=1 AND catalog_item_id=?`, itemID).Scan(&inventoryCount); err != nil {
		t.Fatalf("count inventory rows: %v", err)
	}
	if err := st.DB.QueryRow(`SELECT COUNT(*) FROM transactions WHERE user_id=1 AND kind='purchase' AND description=?`, "Catalog purchase #"+strconv.FormatInt(itemID, 10)).Scan(&purchaseTransactionCount); err != nil {
		t.Fatalf("count purchase transactions: %v", err)
	}
	if inventoryCount != 1 || purchaseTransactionCount != 1 {
		t.Fatalf("purchase duplicated: inventory rows=%d, purchase transactions=%d", inventoryCount, purchaseTransactionCount)
	}
}

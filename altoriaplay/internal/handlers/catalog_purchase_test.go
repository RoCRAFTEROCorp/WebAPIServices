package handlers

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"strconv"
	"testing"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/config"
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

	var purchaseResponse struct {
		OK   bool `json:"ok"`
		Data struct {
			CatalogItemID int64 `json:"catalog_item_id"`
			InventoryID   int64 `json:"inventory_id"`
		} `json:"data"`
	}
	if err := json.Unmarshal(first.Body.Bytes(), &purchaseResponse); err != nil {
		t.Fatalf("decode purchase response: %v", err)
	}
	if !purchaseResponse.OK || purchaseResponse.Data.CatalogItemID != itemID || purchaseResponse.Data.InventoryID <= 0 {
		t.Fatalf("purchase response did not confirm inventory ownership: %#v", purchaseResponse)
	}

	readInventory := func(path, pathID, token string) []map[string]any {
		t.Helper()
		request := httptest.NewRequest(http.MethodGet, path, nil)
		request.Header.Set("Authorization", "Bearer "+token)
		if pathID != "" {
			request.SetPathValue("id", pathID)
		}
		recorder := httptest.NewRecorder()
		if path == "/users/me/inventory" {
			GetMyInventoryWithCategories(st, manager, config.DefaultAvatarCategories()).ServeHTTP(recorder, request)
		} else {
			GetUserInventoryWithCategories(st, manager, config.DefaultAvatarCategories()).ServeHTTP(recorder, request)
		}
		if recorder.Code != http.StatusOK {
			t.Fatalf("GET %s returned %d: %s", path, recorder.Code, recorder.Body.String())
		}
		var response struct {
			OK   bool `json:"ok"`
			Data struct {
				Items     []map[string]any `json:"items"`
				Inventory []map[string]any `json:"inventory"`
				Count     int              `json:"count"`
			} `json:"data"`
		}
		if err := json.Unmarshal(recorder.Body.Bytes(), &response); err != nil {
			t.Fatalf("decode GET %s response: %v", path, err)
		}
		if !response.OK || response.Data.Count != len(response.Data.Items) ||
			len(response.Data.Items) != len(response.Data.Inventory) {
			t.Fatalf("GET %s returned inconsistent inventory envelope: %#v", path, response)
		}
		return response.Data.Items
	}

	selfItems := readInventory("/users/me/inventory", "", token)
	if len(selfItems) != 1 || selfItems[0]["catalog_item_id"] != float64(itemID) ||
		selfItems[0]["name"] != "Test Hat" {
		t.Fatalf("buyer's /users/me/inventory did not contain the purchased catalog item: %#v", selfItems)
	}

	creatorToken, err := manager.Issue(st, 2)
	if err != nil {
		t.Fatalf("issue creator session: %v", err)
	}
	otherUserItems := readInventory("/users/1/inventory", "1", creatorToken)
	if len(otherUserItems) != 1 || otherUserItems[0]["catalog_item_id"] != float64(itemID) {
		t.Fatalf("another user's public inventory did not contain the purchased catalog item: %#v", otherUserItems)
	}

	second := purchase()
	if second.Code != http.StatusOK {
		t.Fatalf("repeat purchase should be an idempotent success, got %d: %s", second.Code, second.Body.String())
	}
	var repeatResponse struct {
		Data struct {
			AlreadyOwned bool  `json:"already_owned"`
			Charged      int64 `json:"charged"`
		} `json:"data"`
	}
	if err := json.Unmarshal(second.Body.Bytes(), &repeatResponse); err != nil {
		t.Fatalf("decode repeat purchase response: %v", err)
	}
	if !repeatResponse.Data.AlreadyOwned || repeatResponse.Data.Charged != 0 {
		t.Fatalf("repeat purchase must report existing ownership without charging: %#v", repeatResponse.Data)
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

func TestPurchaseCatalogItemRecoversLegacyLedgerWithoutChargingAgain(t *testing.T) {
	st, err := store.OpenWithConfig(store.DatabaseConfig{Driver: "sqlite", DSN: filepath.Join(t.TempDir(), "catalog-recovery.db"), MaxOpenConns: 1})
	if err != nil {
		t.Fatalf("open test store: %v", err)
	}
	defer st.Close()
	now := time.Now().Unix()
	for _, user := range []struct{ username, email string }{{"legacy-buyer", "legacy-buyer@example.test"}, {"legacy-creator", "legacy-creator@example.test"}} {
		if _, err := st.DB.Exec(`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`, user.username, user.email, "unused", 0, now); err != nil {
			t.Fatal(err)
		}
	}
	if _, err := st.DB.Exec(`INSERT INTO wallets(user_id,bricks) VALUES(1,40)`); err != nil {
		t.Fatal(err)
	}
	itemResult, err := st.DB.Exec(`INSERT INTO catalog_items(name,description,price_bricks,asset_type,asset_blob,creator_id,published,created_at) VALUES(?,?,?,?,?,?,1,?)`, "Legacy Cap", "Previously charged", 10, "Hat", []byte("asset"), 2, now)
	if err != nil {
		t.Fatal(err)
	}
	itemID, err := itemResult.LastInsertId()
	if err != nil {
		t.Fatal(err)
	}
	// Simulate the old bug: the debit/ledger was committed but inventory was not.
	if _, err := st.DB.Exec(`INSERT INTO transactions(user_id,amount,kind,description,created_at) VALUES(?,?,?,?,?)`, 1, -10, "purchase", "Catalog purchase #"+itoa(itemID), now); err != nil {
		t.Fatal(err)
	}
	manager := auth.New(time.Hour)
	token, err := manager.Issue(st, 1)
	if err != nil {
		t.Fatal(err)
	}
	req := httptest.NewRequest(http.MethodPost, "/catalog/"+strconv.FormatInt(itemID, 10)+"/purchase", nil)
	req.Header.Set("Authorization", "Bearer "+token)
	req.SetPathValue("id", strconv.FormatInt(itemID, 10))
	rec := httptest.NewRecorder()
	PurchaseCatalogItem(st, manager).ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("legacy purchase recovery returned %d: %s", rec.Code, rec.Body.String())
	}
	var response struct {
		Data struct {
			Recovered bool  `json:"inventory_recovered"`
			Charged   int64 `json:"charged"`
		} `json:"data"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &response); err != nil {
		t.Fatal(err)
	}
	if !response.Data.Recovered || response.Data.Charged != 0 {
		t.Fatalf("unexpected recovery response: %#v", response.Data)
	}
	var count, balance int64
	if err := st.DB.QueryRow(`SELECT COUNT(*) FROM user_inventory WHERE user_id=1 AND catalog_item_id=?`, itemID).Scan(&count); err != nil {
		t.Fatal(err)
	}
	if err := st.DB.QueryRow(`SELECT bricks FROM wallets WHERE user_id=1`).Scan(&balance); err != nil {
		t.Fatal(err)
	}
	if count != 1 || balance != 40 {
		t.Fatalf("recovery should restore one inventory row without another debit: rows=%d balance=%d", count, balance)
	}
}

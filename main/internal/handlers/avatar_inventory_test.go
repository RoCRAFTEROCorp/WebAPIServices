package handlers

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"testing"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/config"
	"altoriaplay/internal/store"
)

func TestInventoryCategoryFilterMatchesParentAndLeafTypes(t *testing.T) {
	categories := config.DefaultAvatarCategories()

	tests := []struct {
		assetType string
		filter    string
		want      bool
	}{
		// Root categoryType sent by the avatar editor.
		{assetType: "TShirt", filter: "ClassicClothing", want: true},
		{assetType: "Pants", filter: "ClassicClothing", want: true},
		{assetType: "BodyParts", filter: "Bundle", want: true},
		{assetType: "Hat", filter: "Accessories", want: true},
		// Category names and display names remain valid API filters.
		{assetType: "TShirt", filter: "Classic Clothing", want: true},
		{assetType: "TShirt", filter: "Classic Shirts", want: false},
		// The leaf categoryType remains a valid subcategory filter.
		{assetType: "TShirt", filter: "TShirt", want: true},
		{assetType: "TShirt", filter: "Classic T-shirts", want: true},
		{assetType: "Hat", filter: "ClassicClothing", want: false},
	}

	for _, tt := range tests {
		t.Run(tt.assetType+"/"+tt.filter, func(t *testing.T) {
			meta := inventoryCategoryForAsset(tt.assetType, categories)
			if got := meta.matches(tt.filter); got != tt.want {
				t.Fatalf("matches(%q) for asset type %q = %v, want %v (metadata: %+v)", tt.filter, tt.assetType, got, tt.want, meta)
			}
		})
	}
}

func TestGetUserInventoryWithCategoriesReturnsOwnedItemsForRootAndLeafFilters(t *testing.T) {
	st, err := store.OpenWithConfig(store.DatabaseConfig{
		Driver: "sqlite", DSN: filepath.Join(t.TempDir(), "avatar-inventory.db"), MaxOpenConns: 1,
	})
	if err != nil {
		t.Fatalf("open test store: %v", err)
	}
	defer st.Close()

	now := time.Now().Unix()
	if _, err := st.DB.Exec(
		`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`,
		"inventory-owner", "inventory-owner@example.test", "unused", 0, now,
	); err != nil {
		t.Fatalf("insert user: %v", err)
	}

	items := []struct {
		name      string
		assetType string
	}{
		{name: "Classic tee", assetType: "TShirt"},
		{name: "Classic pants", assetType: "Pants"},
		{name: "Top hat", assetType: "Hat"},
		{name: "Body package", assetType: "BodyParts"},
	}
	for _, item := range items {
		result, err := st.DB.Exec(
			`INSERT INTO catalog_items(name,description,price_bricks,asset_type,asset_blob,creator_id,published,created_at) VALUES(?,?,?,?,?,?,1,?)`,
			item.name, "", 0, item.assetType, []byte("asset"), 1, now,
		)
		if err != nil {
			t.Fatalf("insert catalog item %q: %v", item.name, err)
		}
		itemID, err := result.LastInsertId()
		if err != nil {
			t.Fatalf("get catalog id for %q: %v", item.name, err)
		}
		if _, err := st.DB.Exec(
			`INSERT INTO user_inventory(user_id,catalog_item_id,acquired_at) VALUES(?,?,?)`,
			1, itemID, now,
		); err != nil {
			t.Fatalf("insert inventory item %q: %v", item.name, err)
		}
	}

	// Legacy inventory records can outlive a catalog metadata row because the
	// schema does not enforce a foreign key. They must not disappear silently.
	if _, err := st.DB.Exec(
		`INSERT INTO user_inventory(user_id,catalog_item_id,acquired_at) VALUES(?,?,?)`,
		1, 99999, now,
	); err != nil {
		t.Fatalf("insert legacy inventory row: %v", err)
	}

	manager := auth.New(time.Hour)
	handler := GetUserInventoryWithCategories(st, manager, config.DefaultAvatarCategories())

	request := func(category string) []map[string]any {
		t.Helper()
		url := "/altoriaplay-service/users/1/inventory"
		if category != "" {
			url += "?category=" + category
		}
		req := httptest.NewRequest(http.MethodGet, url, nil)
		req.SetPathValue("id", "1")
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusOK {
			t.Fatalf("inventory request category=%q returned %d: %s", category, rec.Code, rec.Body.String())
		}
		var response struct {
			OK   bool `json:"ok"`
			Data struct {
				Items     []map[string]any `json:"items"`
				Inventory []map[string]any `json:"inventory"`
				Count     int              `json:"count"`
			} `json:"data"`
		}
		if err := json.Unmarshal(rec.Body.Bytes(), &response); err != nil {
			t.Fatalf("decode inventory response: %v", err)
		}
		if !response.OK {
			t.Fatalf("inventory response category=%q was not marked successful", category)
		}
		if response.Data.Count != len(response.Data.Items) ||
			len(response.Data.Inventory) != len(response.Data.Items) {
			t.Fatalf("inventory aliases/count do not agree: count=%d items=%d inventory=%d",
				response.Data.Count, len(response.Data.Items), len(response.Data.Inventory))
		}
		return response.Data.Items
	}

	all := request("")
	if len(all) != len(items)+1 {
		t.Fatalf("unfiltered inventory returned %d items, want %d including the legacy row", len(all), len(items)+1)
	}
	legacyFound := false
	for _, item := range all {
		if item["catalog_item_id"] == float64(99999) {
			legacyFound = true
			if item["catalog_item_available"] != false || item["name"] != "Artículo #99999" {
				t.Fatalf("legacy inventory row was not exposed safely: %#v", item)
			}
		}
	}
	if !legacyFound {
		t.Fatal("legacy inventory row was omitted from the API response")
	}

	classic := request("ClassicClothing")
	if len(classic) != 2 {
		t.Fatalf("ClassicClothing filter returned %d items, want 2", len(classic))
	}
	for _, item := range classic {
		if item["category_type"] != "TShirt" && item["category_type"] != "Pants" {
			t.Errorf("unexpected item in ClassicClothing filter: %#v", item)
		}
	}

	bundles := request("Bundle")
	if len(bundles) != 1 || bundles[0]["asset_type"] != "BodyParts" {
		t.Fatalf("Bundle filter returned unexpected items: %#v", bundles)
	}

	hats := request("Hat")
	if len(hats) != 1 || hats[0]["asset_type"] != "Hat" {
		t.Fatalf("Hat filter returned unexpected items: %#v", hats)
	}
}

func TestInventoryReadRepairsPurchaseLedgerWrittenAfterStartup(t *testing.T) {
	st, err := store.OpenWithConfig(store.DatabaseConfig{
		Driver: "sqlite", DSN: filepath.Join(t.TempDir(), "avatar-inventory-ledger-repair.db"), MaxOpenConns: 1,
	})
	if err != nil {
		t.Fatalf("open test store: %v", err)
	}
	defer st.Close()

	now := time.Now().Unix()
	if _, err := st.DB.Exec(
		`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`,
		"ledger-buyer", "ledger-buyer@example.test", "unused", 0, now,
	); err != nil {
		t.Fatalf("insert buyer: %v", err)
	}
	itemResult, err := st.DB.Exec(
		`INSERT INTO catalog_items(name,description,price_bricks,asset_type,asset_blob,creator_id,published,created_at) VALUES(?,?,?,?,?,?,1,?)`,
		"Ledger Hat", "Recovered from purchase history", 15, "Hat", []byte("asset"), 2, now,
	)
	if err != nil {
		t.Fatalf("insert catalog item: %v", err)
	}
	itemID, err := itemResult.LastInsertId()
	if err != nil {
		t.Fatalf("read catalog item id: %v", err)
	}

	// Simulate a purchase ledger row committed by an older server process
	// after this process completed its startup migration.
	acquiredAt := now - 60
	if _, err := st.DB.Exec(
		`INSERT INTO transactions(user_id,amount,kind,description,created_at) VALUES(?,?,?,?,?)`,
		1, -15, "purchase", "Catalog purchase #"+itoa(itemID), acquiredAt,
	); err != nil {
		t.Fatalf("insert historical purchase ledger row: %v", err)
	}

	handler := GetUserInventoryWithCategories(st, auth.New(time.Hour), config.DefaultAvatarCategories())
	request := func() []map[string]any {
		t.Helper()
		req := httptest.NewRequest(http.MethodGet, "/altoriaplay-service/users/1/inventory", nil)
		req.SetPathValue("id", "1")
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusOK {
			t.Fatalf("inventory read returned %d: %s", rec.Code, rec.Body.String())
		}
		var response struct {
			OK   bool `json:"ok"`
			Data struct {
				Items []map[string]any `json:"items"`
				Count int              `json:"count"`
			} `json:"data"`
		}
		if err := json.Unmarshal(rec.Body.Bytes(), &response); err != nil {
			t.Fatalf("decode inventory response: %v", err)
		}
		if !response.OK || response.Data.Count != len(response.Data.Items) {
			t.Fatalf("invalid inventory response: %#v", response)
		}
		return response.Data.Items
	}

	items := request()
	if len(items) != 1 || items[0]["catalog_item_id"] != float64(itemID) || items[0]["name"] != "Ledger Hat" {
		t.Fatalf("inventory read did not recover the purchase: %#v", items)
	}
	if items[0]["acquired_at"] != float64(acquiredAt) {
		t.Fatalf("recovered acquired_at = %v, want %d", items[0]["acquired_at"], acquiredAt)
	}

	// Repeated reads must not duplicate ownership.
	_ = request()
	var count int
	if err := st.DB.QueryRow(`SELECT COUNT(*) FROM user_inventory WHERE user_id=? AND catalog_item_id=?`, 1, itemID).Scan(&count); err != nil {
		t.Fatalf("count restored inventory rows: %v", err)
	}
	if count != 1 {
		t.Fatalf("inventory reconciliation created %d rows, want exactly 1", count)
	}
}

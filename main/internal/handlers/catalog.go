package handlers

import (
	"database/sql"
	"encoding/base64"
	"net/http"
	"strconv"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/formats"
	"altoriaplay/internal/store"
)

func ListCatalog(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, err := st.DB.Query(`SELECT id,name,description,price_bricks,asset_type,creator_id,created_at FROM catalog_items WHERE published=1 ORDER BY id DESC LIMIT 200`)
		if err != nil {
			errJSON(w, 500, "catalog lookup failed")
			return
		}
		defer rows.Close()
		out := []store.CatalogItem{}
		for rows.Next() {
			var item store.CatalogItem
			if err := rows.Scan(&item.ID, &item.Name, &item.Description, &item.PriceBricks, &item.AssetType, &item.CreatorID, &item.CreatedAt); err != nil {
				errJSON(w, 500, "catalog data could not be read")
				return
			}
			item.Published = true
			out = append(out, item)
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "catalog data could not be read")
			return
		}
		ok(w, out)
	}
}

// ListOwnedCatalogItems exposes the authenticated creator's published and
// unpublished catalog drafts for the Studio asset manager.
func ListOwnedCatalogItems(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		rows, err := st.DB.Query(`SELECT id,name,description,price_bricks,asset_type,creator_id,published,created_at FROM catalog_items WHERE creator_id=? ORDER BY created_at DESC LIMIT 500`, uid)
		if err != nil {
			errJSON(w, 500, "owned catalog items lookup failed")
			return
		}
		defer rows.Close()
		out := make([]store.CatalogItem, 0)
		for rows.Next() {
			var item store.CatalogItem
			if err := rows.Scan(&item.ID, &item.Name, &item.Description, &item.PriceBricks, &item.AssetType, &item.CreatorID, &item.Published, &item.CreatedAt); err != nil {
				errJSON(w, 500, "owned catalog item data could not be read")
				return
			}
			out = append(out, item)
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "owned catalog item data could not be read")
			return
		}
		ok(w, out)
	}
}

func GetCatalogItem(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid catalog item id")
			return
		}
		var item store.CatalogItem
		err = st.DB.QueryRow(`SELECT id,name,description,price_bricks,asset_type,creator_id,published,created_at FROM catalog_items WHERE id=?`, id).
			Scan(&item.ID, &item.Name, &item.Description, &item.PriceBricks, &item.AssetType, &item.CreatorID, &item.Published, &item.CreatedAt)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "catalog item not found")
			return
		}
		if err != nil {
			errJSON(w, 500, "lookup failed")
			return
		}
		if !item.Published {
			uid, authenticated := requireAuth(st, am, w, r)
			if !authenticated {
				return
			}
			if uid != item.CreatorID {
				admin, adminErr := isAdmin(st, uid)
				if adminErr != nil {
					errJSON(w, 500, "permission check failed")
					return
				}
				if !admin {
					errJSON(w, 404, "catalog item not found")
					return
				}
			}
		}
		ok(w, item)
	}
}

func CreateCatalogItem(st *store.Store, am *auth.Manager, maxBytes int64, allowedTypes []string) http.HandlerFunc {
	assetLimit := maxBytes
	if assetLimit <= 0 {
		assetLimit = 50 << 20
	}
	allowed := make(map[string]bool, len(allowedTypes))
	if len(allowedTypes) == 0 {
		allowedTypes = []string{"model", "mesh", "glb", "xml", "game", "atpf", "atpm", "atml", "atxm"}
	}
	for _, kind := range allowedTypes {
		allowed[strings.ToLower(strings.TrimSpace(kind))] = true
	}
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			Name        string `json:"name"`
			Description string `json:"description"`
			PriceBricks int64  `json:"price_bricks"`
			AssetType   string `json:"asset_type"`
			AssetData   string `json:"asset_data_b64"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		body.Name = strings.TrimSpace(body.Name)
		body.AssetType = strings.TrimSpace(body.AssetType)
		switch strings.ToLower(body.AssetType) {
		case "model":
			body.AssetType = "model"
		case "atpm":
			body.AssetType = "atpm"
		case "atml":
			body.AssetType = "atml"
		case "mesh":
			body.AssetType = "mesh"
		case "glb":
			body.AssetType = "glb"
		case "xml":
			body.AssetType = "xml"
		case "atxm":
			body.AssetType = "atxm"
		case "game":
			body.AssetType = "game"
		case "atpf":
			body.AssetType = "atpf"
		}
		if body.Name == "" || len(body.Name) > 100 || len(body.Description) > 4000 || body.PriceBricks < 0 {
			errJSON(w, 400, "name (1-100 chars), description (max 4000 chars), and non-negative price are required")
			return
		}
		if !allowed[strings.ToLower(body.AssetType)] {
			errJSON(w, 400, "asset_type is not allowed by the catalog configuration")
			return
		}
		if int64(base64.StdEncoding.DecodedLen(len(body.AssetData))) > assetLimit {
			errJSON(w, http.StatusRequestEntityTooLarge, "asset exceeds allowed size")
			return
		}
		blob, err := formats.ValidateAsset(body.AssetType, body.AssetData)
		if err != nil || len(blob) == 0 {
			errJSON(w, 400, "invalid or missing asset data")
			return
		}
		if int64(len(blob)) > assetLimit {
			errJSON(w, 413, "asset exceeds allowed size")
			return
		}
		// Catalog creation and creator ownership must be atomic. Inventory is
		// the canonical ownership source used by the avatar editor.
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 500, "could not start item creation")
			return
		}
		defer tx.Rollback()

		res, err := tx.Exec(`INSERT INTO catalog_items(name,description,price_bricks,asset_type,asset_blob,creator_id,published,created_at) VALUES(?,?,?,?,?,?,0,?)`,
			body.Name, body.Description, body.PriceBricks, body.AssetType, blob, uid, time.Now().Unix())
		if err != nil {
			errJSON(w, 500, "could not create item")
			return
		}
		id, err := res.LastInsertId()
		if err != nil {
			errJSON(w, 500, "could not read created item identifier")
			return
		}
		if _, err := tx.Exec(`INSERT INTO user_inventory(user_id,catalog_item_id,acquired_at) VALUES(?,?,?)`,
			uid, id, time.Now().Unix()); err != nil {
			errJSON(w, 500, "could not add created item to owner inventory")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "could not commit item creation")
			return
		}
		ok(w, map[string]any{"id": id, "inventory_added": true})
	}
}

func PublishCatalogItem(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid catalog item id")
			return
		}
		res, err := st.DB.Exec(`UPDATE catalog_items SET published=1 WHERE id=? AND creator_id=?`, id, uid)
		if err != nil {
			errJSON(w, 500, "failed to publish catalog item")
			return
		}
		n, err := res.RowsAffected()
		if err != nil {
			errJSON(w, 500, "could not verify publication")
			return
		}
		if n == 0 {
			errJSON(w, 404, "not found or not owned by you")
			return
		}
		ok(w, map[string]any{"published": true})
	}
}

func PurchaseCatalogItem(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid catalog item id")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "purchase temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var economySetting string
		if err := tx.QueryRow(`SELECT value FROM platform_settings WHERE key='economy_enabled'`).Scan(&economySetting); err != nil && err != sql.ErrNoRows {
			errJSON(w, 500, "economy settings lookup failed")
			return
		}
		if economySetting == "false" {
			errJSON(w, 503, "economy service is disabled")
			return
		}
		if economySetting != "" && economySetting != "true" {
			errJSON(w, 500, "economy setting is invalid")
			return
		}
		var price, creatorID int64
		var published bool
		err = tx.QueryRow(`SELECT price_bricks,creator_id,published FROM catalog_items WHERE id=?`, id).Scan(&price, &creatorID, &published)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "item not available")
			return
		}
		if err != nil {
			errJSON(w, 500, "could not load item")
			return
		}
		// Treat ownership as an idempotent success, not as a failed purchase.
		// This also repairs legacy installations where the purchase ledger was
		// committed by an older release but its inventory row was not written.
		var inventoryID int64
		ownershipErr := tx.QueryRow(`SELECT id FROM user_inventory WHERE user_id=? AND catalog_item_id=? LIMIT 1`, uid, id).Scan(&inventoryID)
		if ownershipErr == nil {
			if err := tx.Commit(); err != nil {
				errJSON(w, 500, "could not confirm existing item ownership")
				return
			}
			ok(w, map[string]any{"purchased": id, "catalog_item_id": id, "inventory_id": inventoryID, "already_owned": true, "charged": 0, "creator_earned": 0})
			return
		}
		if ownershipErr != sql.ErrNoRows {
			errJSON(w, 500, "could not verify item ownership")
			return
		}
		// A previous version could have recorded the debit without creating the
		// inventory row. Recover from that durable ledger record without charging
		// the buyer again. The exact description is the canonical purchase key.
		var priorPurchase int
		ledgerErr := tx.QueryRow(`SELECT 1 FROM transactions WHERE user_id=? AND kind='purchase' AND description=? LIMIT 1`, uid, "Catalog purchase #"+itoa(id)).Scan(&priorPurchase)
		if ledgerErr == nil {
			if _, err := tx.Exec(`INSERT INTO user_inventory(user_id,catalog_item_id,acquired_at) VALUES(?,?,?)`, uid, id, time.Now().Unix()); err != nil {
				errJSON(w, 500, "could not restore purchased item to inventory")
				return
			}
			if err := tx.QueryRow(`SELECT id FROM user_inventory WHERE user_id=? AND catalog_item_id=?`, uid, id).Scan(&inventoryID); err != nil {
				errJSON(w, 500, "restored item could not be verified in inventory")
				return
			}
			if err := tx.Commit(); err != nil {
				errJSON(w, 500, "could not commit inventory recovery")
				return
			}
			ok(w, map[string]any{"purchased": id, "catalog_item_id": id, "inventory_id": inventoryID, "already_owned": true, "inventory_recovered": true, "charged": 0, "creator_earned": 0})
			return
		}
		if ledgerErr != sql.ErrNoRows {
			errJSON(w, 500, "could not verify purchase history")
			return
		}
		if !published {
			errJSON(w, 404, "item not available")
			return
		}
		if price < 0 {
			errJSON(w, 500, "catalog item has an invalid price")
			return
		}
		var minPriceValue, shareValue string
		if err := tx.QueryRow(`SELECT value FROM platform_settings WHERE key='min_purchase_price'`).Scan(&minPriceValue); err != nil && err != sql.ErrNoRows {
			errJSON(w, 500, "could not load economy settings")
			return
		}
		if err := tx.QueryRow(`SELECT value FROM platform_settings WHERE key='creator_revenue_share_pct'`).Scan(&shareValue); err != nil && err != sql.ErrNoRows {
			errJSON(w, 500, "could not load economy settings")
			return
		}
		minPrice := int64(0)
		if minPriceValue != "" {
			parsed, parseErr := strconv.ParseInt(minPriceValue, 10, 64)
			if parseErr != nil || parsed < 0 {
				errJSON(w, 500, "minimum purchase price setting is invalid")
				return
			}
			minPrice = parsed
		}
		sharePct := int64(70)
		if shareValue != "" {
			parsed, parseErr := strconv.ParseInt(shareValue, 10, 64)
			if parseErr != nil || parsed < 0 || parsed > 100 {
				errJSON(w, 500, "creator revenue share setting is invalid")
				return
			}
			sharePct = parsed
		}
		if price < minPrice {
			errJSON(w, 400, "item price is below the platform minimum purchase price")
			return
		}
		if creatorID == uid {
			errJSON(w, 400, "you cannot purchase your own item")
			return
		}
		if _, err := tx.Exec(`INSERT OR IGNORE INTO wallets(user_id,bricks) VALUES(?,0)`, uid); err != nil {
			errJSON(w, 500, "wallet initialization failed")
			return
		}
		res, err := tx.Exec(`UPDATE wallets SET bricks=bricks-? WHERE user_id=? AND bricks>=?`, price, uid, price)
		if err != nil {
			errJSON(w, 500, "wallet update failed")
			return
		}
		n, err := res.RowsAffected()
		if err != nil || n != 1 {
			errJSON(w, 400, "insufficient Bricks")
			return
		}
		now := time.Now().Unix()
		if _, err := tx.Exec(`INSERT INTO user_inventory(user_id,catalog_item_id,acquired_at) VALUES(?,?,?)`, uid, id, now); err != nil {
			// The unique index is the final guard against concurrent purchase
			// requests. Returning here rolls back the wallet debit in this tx.
			if isUniqueConstraintViolation(err) {
				errJSON(w, http.StatusConflict, "item already owned")
			} else {
				errJSON(w, 500, "could not add item to inventory")
			}
			return
		}
		if err := tx.QueryRow(`SELECT id FROM user_inventory WHERE user_id=? AND catalog_item_id=?`, uid, id).Scan(&inventoryID); err != nil {
			errJSON(w, 500, "purchased item could not be verified in inventory")
			return
		}
		if _, err := tx.Exec(`INSERT INTO transactions(user_id,amount,kind,description,created_at) VALUES(?,?,?,?,?)`, uid, -price, "purchase", "Catalog purchase #"+itoa(id), now); err != nil {
			errJSON(w, 500, "could not record purchase")
			return
		}
		// Pay the creator the configured share, within the same transaction so
		// a failed wallet update cannot leave a partially completed purchase.
		payout := (price/100)*sharePct + ((price%100)*sharePct)/100
		if payout > 0 {
			if _, err := tx.Exec(`INSERT OR IGNORE INTO wallets(user_id,bricks) VALUES(?,0)`, creatorID); err != nil {
				errJSON(w, 500, "creator wallet initialization failed")
				return
			}
			maxInt64 := int64(^uint64(0) >> 1)
			credit, err := tx.Exec(`UPDATE wallets SET bricks=bricks+? WHERE user_id=? AND bricks<=?`, payout, creatorID, maxInt64-payout)
			if err != nil {
				errJSON(w, 500, "creator wallet credit failed")
				return
			}
			credited, err := credit.RowsAffected()
			if err != nil || credited != 1 {
				errJSON(w, 409, "creator wallet balance would overflow")
				return
			}
			if _, err := tx.Exec(`INSERT INTO transactions(user_id,amount,kind,description,created_at) VALUES(?,?,?,?,?)`, creatorID, payout, "sale", "Sale of catalog item #"+itoa(id), now); err != nil {
				errJSON(w, 500, "could not record creator revenue")
				return
			}
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "purchase failed")
			return
		}
		ok(w, map[string]any{
			"purchased": id, "catalog_item_id": id, "inventory_id": inventoryID, "already_owned": false,
			"charged": price, "creator_earned": (price/100)*sharePct + ((price%100)*sharePct)/100,
		})
	}
}

// isUniqueConstraintViolation normalizes duplicate-key errors from the supported SQL drivers.
func isUniqueConstraintViolation(err error) bool {
	if err == nil {
		return false
	}
	message := strings.ToLower(err.Error())
	return strings.Contains(message, "unique constraint") ||
		strings.Contains(message, "duplicate entry") ||
		strings.Contains(message, "duplicate key value") ||
		strings.Contains(message, "violates unique constraint")
}

// UpdateCatalogItem lets the owner edit the descriptive metadata and price of a catalog entry.
func UpdateCatalogItem(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid catalog item id")
			return
		}
		var body struct {
			Name        string `json:"name"`
			Description string `json:"description"`
			PriceBricks *int64 `json:"price_bricks"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		body.Name = strings.TrimSpace(body.Name)
		if len(body.Name) > 100 || len(body.Description) > 4000 || (body.PriceBricks != nil && *body.PriceBricks < 0) {
			errJSON(w, 400, "invalid catalog metadata or price")
			return
		}
		var price any
		if body.PriceBricks != nil {
			price = *body.PriceBricks
		}
		result, err := st.DB.Exec(`UPDATE catalog_items SET name=COALESCE(NULLIF(?,''),name),description=COALESCE(NULLIF(?,''),description),price_bricks=COALESCE(?,price_bricks) WHERE id=? AND creator_id=?`, body.Name, body.Description, price, id, uid)
		if err != nil {
			errJSON(w, 500, "catalog item update failed")
			return
		}
		count, _ := result.RowsAffected()
		if count == 0 {
			errJSON(w, 404, "catalog item not found or not owned")
			return
		}
		ok(w, map[string]any{"updated": true, "item_id": id})
	}
}

// DeleteCatalogItem removes an owned catalog item only when it has no inventory or avatar references.
func DeleteCatalogItem(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid catalog item id")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "catalog item deletion temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var inventoryRefs, avatarRefs int
		if err := tx.QueryRow(`SELECT COUNT(*) FROM user_inventory WHERE catalog_item_id=?`, id).Scan(&inventoryRefs); err != nil {
			errJSON(w, 500, "catalog dependency lookup failed")
			return
		}
		if err := tx.QueryRow(`SELECT COUNT(*) FROM user_avatar_items WHERE catalog_item_id=?`, id).Scan(&avatarRefs); err != nil {
			errJSON(w, 500, "catalog dependency lookup failed")
			return
		}
		if inventoryRefs > 0 || avatarRefs > 0 {
			errJSON(w, 409, "catalog item is referenced by inventory or avatar items and cannot be deleted")
			return
		}
		result, err := tx.Exec(`DELETE FROM catalog_items WHERE id=? AND creator_id=?`, id, uid)
		if err != nil {
			errJSON(w, 500, "catalog item deletion failed")
			return
		}
		count, err := result.RowsAffected()
		if err != nil {
			errJSON(w, 500, "catalog item deletion result could not be verified")
			return
		}
		if count == 0 {
			errJSON(w, 404, "catalog item not found or not owned")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "catalog item deletion could not be committed")
			return
		}
		ok(w, map[string]any{"deleted": true, "item_id": id})
	}
}

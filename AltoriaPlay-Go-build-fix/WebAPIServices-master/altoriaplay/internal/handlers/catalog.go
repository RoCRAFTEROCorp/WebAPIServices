package handlers

import (
	"database/sql"
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/formats"
	"altoriaplay/internal/store"
)

func ListCatalog(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, err := st.DB.Query(
			`SELECT id,name,description,price_bricks,asset_type,creator_id,created_at
			 FROM catalog_items WHERE published=1 ORDER BY id DESC LIMIT 200`)
		if err != nil {
			errJSON(w, 500, "catalog lookup failed")
			return
		}
		defer rows.Close()
		out := []store.CatalogItem{}
		for rows.Next() {
			var c store.CatalogItem
			_ = rows.Scan(&c.ID, &c.Name, &c.Description, &c.PriceBricks, &c.AssetType, &c.CreatorID, &c.CreatedAt)
			c.Published = true
			out = append(out, c)
		}
		ok(w, out)
	}
}

func GetCatalogItem(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, _ := pathInt(r, "id")
		var c store.CatalogItem
		err := st.DB.QueryRow(
			`SELECT id,name,description,price_bricks,asset_type,creator_id,published,created_at
			 FROM catalog_items WHERE id=?`, id).
			Scan(&c.ID, &c.Name, &c.Description, &c.PriceBricks, &c.AssetType, &c.CreatorID, &c.Published, &c.CreatedAt)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "catalog item not found")
			return
		}
		if err != nil {
			errJSON(w, 500, "lookup failed")
			return
		}
		ok(w, c)
	}
}

func CreateCatalogItem(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		var body struct {
			Name        string `json:"name"`
			Description string `json:"description"`
			PriceBricks int64  `json:"price_bricks"`
			AssetType   string `json:"asset_type"`
			AssetData   string `json:"asset_data_b64"`
		}
		if err := decode(r, &body); err != nil || body.Name == "" {
			errJSON(w, 400, "name required")
			return
		}
		switch body.AssetType {
		case "model", "mesh", "xml", "game":
		default:
			errJSON(w, 400, "asset_type must be model|mesh|xml|game")
			return
		}
		blob, err := formats.ValidateAsset(body.AssetType, body.AssetData)
		if err != nil {
			errJSON(w, 400, "invalid asset: "+err.Error())
			return
		}
		res, err := st.DB.Exec(
			`INSERT INTO catalog_items(name,description,price_bricks,asset_type,asset_blob,creator_id,published,created_at)
			 VALUES(?,?,?,?,?,?,0,?)`,
			body.Name, body.Description, body.PriceBricks, body.AssetType, blob, uid, time.Now().Unix())
		if err != nil {
			errJSON(w, 500, "could not create item")
			return
		}
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"id": id})
	}
}

func PublishCatalogItem(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		id, _ := pathInt(r, "id")
		res, err := st.DB.Exec(`UPDATE catalog_items SET published=1 WHERE id=? AND creator_id=?`, id, uid)
		if err != nil {
			errJSON(w, 500, "failed")
			return
		}
		n, _ := res.RowsAffected()
		if n == 0 {
			errJSON(w, 404, "not found or not owned by you")
			return
		}
		ok(w, map[string]any{"published": true})
	}
}

func PurchaseCatalogItem(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		id, _ := pathInt(r, "id")
		var price int64
		var published bool
		err := st.DB.QueryRow(`SELECT price_bricks,published FROM catalog_items WHERE id=?`, id).Scan(&price, &published)
		if err != nil || !published {
			errJSON(w, 404, "item not available")
			return
		}

		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		var bal int64
		if err := tx.QueryRow(`SELECT bricks FROM wallets WHERE user_id=?`, uid).Scan(&bal); err != nil {
			_, _ = tx.Exec(`INSERT INTO wallets(user_id,bricks) VALUES(?,0)`, uid)
			bal = 0
		}
		if bal < price {
			errJSON(w, 400, "insufficient Bricks")
			return
		}
		now := time.Now().Unix()
		_, _ = tx.Exec(`UPDATE wallets SET bricks = bricks - ? WHERE user_id=?`, price, uid)
		_, _ = tx.Exec(`INSERT INTO user_inventory(user_id,catalog_item_id,acquired_at) VALUES(?,?,?)`, uid, id, now)
		_, _ = tx.Exec(`INSERT INTO transactions(user_id,amount,kind,description,created_at) VALUES(?,?,?,?,?)`,
			uid, -price, "purchase", "Catalog purchase #"+itoa(id), now)
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "purchase failed")
			return
		}
		ok(w, map[string]any{"purchased": id, "charged": price})
	}
}

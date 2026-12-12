package handlers

import (
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func RedeemCode(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		var body struct {
			Code string `json:"code"`
		}
		if err := decode(r, &body); err != nil || body.Code == "" {
			errJSON(w, 400, "code required")
			return
		}
		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		var id, cid, maxUses, uses int64
		err := tx.QueryRow(
			`SELECT id,catalog_item_id,max_uses,uses FROM redemption_codes WHERE code=?`, body.Code).
			Scan(&id, &cid, &maxUses, &uses)
		if err != nil {
			errJSON(w, 404, "invalid code")
			return
		}
		if uses >= maxUses {
			errJSON(w, 400, "code has been fully redeemed")
			return
		}
		_, _ = tx.Exec(`UPDATE redemption_codes SET uses = uses + 1 WHERE id=?`, id)
		_, _ = tx.Exec(`INSERT INTO user_inventory(user_id,catalog_item_id,acquired_at) VALUES(?,?,?)`,
			uid, cid, time.Now().Unix())
		_, _ = tx.Exec(`INSERT INTO transactions(user_id,amount,kind,description,created_at) VALUES(?,0,'redemption',?,?)`,
			uid, "Code redemption for item #"+itoa(cid), time.Now().Unix())
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "redemption failed")
			return
		}
		ok(w, map[string]any{"redeemed": true, "catalog_item_id": cid})
	}
}

package handlers

import (
	"database/sql"
	"net/http"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func RedeemCode(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			Code string `json:"code"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		body.Code = strings.TrimSpace(body.Code)
		if body.Code == "" || len(body.Code) > 128 {
			errJSON(w, 400, "valid code required")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "redemption service temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var codeID, catalogItemID, maxUses int64
		err = tx.QueryRow(`SELECT id,catalog_item_id,max_uses FROM redemption_codes WHERE code=?`, body.Code).Scan(&codeID, &catalogItemID, &maxUses)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "invalid code")
			return
		}
		if err != nil {
			errJSON(w, 500, "code lookup failed")
			return
		}
		if maxUses <= 0 {
			errJSON(w, 400, "code is not configured for redemption")
			return
		}
		res, err := tx.Exec(`UPDATE redemption_codes SET uses=uses+1 WHERE id=? AND uses<?`, codeID, maxUses)
		if err != nil {
			errJSON(w, 500, "could not redeem code")
			return
		}
		n, err := res.RowsAffected()
		if err != nil {
			errJSON(w, 500, "could not verify code usage")
			return
		}
		if n != 1 {
			errJSON(w, 409, "code has been fully redeemed")
			return
		}
		var itemExists int
		if err := tx.QueryRow(`SELECT 1 FROM catalog_items WHERE id=?`, catalogItemID).Scan(&itemExists); err == sql.ErrNoRows {
			errJSON(w, 409, "the code's catalog item is unavailable")
			return
		} else if err != nil {
			errJSON(w, 500, "catalog item lookup failed")
			return
		}
		now := time.Now().Unix()
		if _, err := tx.Exec(`INSERT INTO user_inventory(user_id,catalog_item_id,acquired_at) VALUES(?,?,?)`, uid, catalogItemID, now); err != nil {
			errJSON(w, 500, "could not add item to inventory")
			return
		}
		if _, err := tx.Exec(`INSERT INTO transactions(user_id,amount,kind,description,created_at) VALUES(?,0,'redemption',?,?)`, uid, "Code redemption for item #"+itoa(catalogItemID), now); err != nil {
			errJSON(w, 500, "could not record redemption")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "redemption failed")
			return
		}
		ok(w, map[string]any{"redeemed": true, "catalog_item_id": catalogItemID})
	}
}

package handlers

import (
	"net/http"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func GetWallet(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		var bricks int64
		err := st.DB.QueryRow(`SELECT bricks FROM wallets WHERE user_id=?`, uid).Scan(&bricks)
		if err != nil {
			_, _ = st.DB.Exec(`INSERT INTO wallets(user_id,bricks) VALUES(?,0)`, uid)
			bricks = 0
		}
		ok(w, map[string]any{"currency": "Bricks", "balance": bricks})
	}
}

func ListTransactions(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		rows, _ := st.DB.Query(
			`SELECT id,amount,kind,description,created_at FROM transactions WHERE user_id=? ORDER BY id DESC LIMIT 100`, uid)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, amt, at int64
			var k, d string
			_ = rows.Scan(&id, &amt, &k, &d, &at)
			out = append(out, map[string]any{"id": id, "amount": amt, "kind": k, "description": d, "created_at": at})
		}
		ok(w, out)
	}
}

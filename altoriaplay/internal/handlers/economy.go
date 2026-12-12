package handlers

import (
	"database/sql"
	"net/http"
	"strings"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func GetWallet(st *store.Store, am *auth.Manager, currencyName string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		resolvedCurrency := strings.TrimSpace(currencyName)
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		enabled, err := economyEnabled(st)
		if err != nil {
			errJSON(w, 500, "economy settings lookup failed")
			return
		}
		if !enabled {
			errJSON(w, 503, "economy service is disabled")
			return
		}
		var balance int64
		err = st.DB.QueryRow(`SELECT bricks FROM wallets WHERE user_id=?`, uid).Scan(&balance)
		if err == sql.ErrNoRows {
			if _, err := st.DB.Exec(`INSERT OR IGNORE INTO wallets(user_id,bricks) VALUES(?,0)`, uid); err != nil {
				errJSON(w, 500, "wallet initialization failed")
				return
			}
			balance = 0
		} else if err != nil {
			errJSON(w, 500, "wallet lookup failed")
			return
		}
		var configuredCurrency string
		if err := st.DB.QueryRow(`SELECT value FROM platform_settings WHERE key='currency_name'`).Scan(&configuredCurrency); err == nil && configuredCurrency != "" {
			resolvedCurrency = configuredCurrency
		} else if err != nil && err != sql.ErrNoRows {
			errJSON(w, 500, "currency settings lookup failed")
			return
		}
		if resolvedCurrency == "" {
			resolvedCurrency = "Bricks"
		}
		ok(w, map[string]any{"currency": resolvedCurrency, "balance": balance})
	}
}

func ListTransactions(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		enabled, err := economyEnabled(st)
		if err != nil {
			errJSON(w, 500, "economy settings lookup failed")
			return
		}
		if !enabled {
			errJSON(w, 503, "economy service is disabled")
			return
		}
		rows, err := st.DB.Query(`SELECT id,amount,kind,description,created_at FROM transactions WHERE user_id=? ORDER BY id DESC LIMIT 100`, uid)
		if err != nil {
			errJSON(w, 500, "transactions lookup failed")
			return
		}
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, amount, createdAt int64
			var kind, description string
			if err := rows.Scan(&id, &amount, &kind, &description, &createdAt); err != nil {
				errJSON(w, 500, "transaction data could not be read")
				return
			}
			out = append(out, map[string]any{"id": id, "amount": amount, "kind": kind, "description": description, "created_at": createdAt})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "transaction data could not be read")
			return
		}
		ok(w, out)
	}
}

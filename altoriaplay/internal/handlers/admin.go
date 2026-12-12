package handlers

import (
	"net/http"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func GetPlatformSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		if !isAdmin(st, uid) { errJSON(w, 403, "admin only"); return }
		rows, _ := st.DB.Query(`SELECT key,value FROM platform_settings`)
		defer rows.Close()
		out := map[string]string{}
		for rows.Next() {
			var k, v string
			_ = rows.Scan(&k, &v)
			out[k] = v
		}
		ok(w, out)
	}
}

func SetPlatformSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 { return }
		if !isAdmin(st, uid) { errJSON(w, 403, "admin only"); return }
		var body map[string]string
		if err := decode(r, &body); err != nil { errJSON(w, 400, "invalid JSON body"); return }
		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		for k, v := range body {
			_, _ = tx.Exec(`INSERT INTO platform_settings(key,value) VALUES(?,?)
			                ON CONFLICT(key) DO UPDATE SET value=excluded.value`, k, v)
		}
		_ = tx.Commit()
		ok(w, map[string]any{"updated": len(body)})
	}
}

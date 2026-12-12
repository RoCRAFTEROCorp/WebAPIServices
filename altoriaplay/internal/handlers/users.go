package handlers

import (
	"database/sql"
	"net/http"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func GetUser(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid user id")
			return
		}
		u, err := scanUser(st, id)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "user not found")
			return
		}
		if err != nil {
			errJSON(w, 500, "lookup failed")
			return
		}
		ok(w, u)
	}
}

func UpdateMe(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		var body struct {
			DisplayName string `json:"display_name"`
			Bio         string `json:"bio"`
			AvatarURL   string `json:"avatar_url"`
		}
		if err := decode(r, &body); err != nil {
			errJSON(w, 400, "invalid JSON body")
			return
		}
		_, err := st.DB.Exec(
			`UPDATE users SET display_name=COALESCE(NULLIF(?,''),display_name),
			                  bio=COALESCE(NULLIF(?,''),bio),
			                  avatar_url=COALESCE(NULLIF(?,''),avatar_url)
			 WHERE id=?`, body.DisplayName, body.Bio, body.AvatarURL, uid)
		if err != nil {
			errJSON(w, 500, "update failed")
			return
		}
		u, _ := scanUser(st, uid)
		ok(w, u)
	}
}

func GetUserInventory(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid user id")
			return
		}
		rows, err := st.DB.Query(
			`SELECT ui.id, ui.catalog_item_id, ui.acquired_at, ui.equipped,
			        c.name, c.description, c.asset_type
			 FROM user_inventory ui JOIN catalog_items c ON c.id = ui.catalog_item_id
			 WHERE ui.user_id=? ORDER BY ui.acquired_at DESC`, id)
		if err != nil {
			errJSON(w, 500, "inventory lookup failed")
			return
		}
		defer rows.Close()
		items := []map[string]any{}
		for rows.Next() {
			var iid, cid, at int64
			var eq int
			var name, desc, atype string
			_ = rows.Scan(&iid, &cid, &at, &eq, &name, &desc, &atype)
			items = append(items, map[string]any{
				"inventory_id": iid, "catalog_item_id": cid, "acquired_at": at,
				"equipped": eq == 1, "name": name, "description": desc, "asset_type": atype,
			})
		}
		ok(w, items)
	}
}

func SetPresence(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		var body struct {
			Status int `json:"status"`
		}
		if err := decode(r, &body); err != nil || body.Status < 1 || body.Status > 3 {
			errJSON(w, 400, "status must be 1 (Online), 2 (In Studio), or 3 (In Game)")
			return
		}
		_, _ = st.DB.Exec(`UPDATE users SET presence=? WHERE id=?`, body.Status, uid)
		ok(w, map[string]any{"status": body.Status})
	}
}

func GetPresence(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, err := st.DB.Query(`SELECT id,username,presence FROM users`)
		if err != nil {
			errJSON(w, 500, "presence lookup failed")
			return
		}
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id int64
			var un string
			var pr int
			_ = rows.Scan(&id, &un, &pr)
			out = append(out, map[string]any{"user_id": id, "username": un, "presence": pr})
		}
		ok(w, out)
	}
}

package handlers

import (
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func ListGroups(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, _ := st.DB.Query(`SELECT id,name,description,owner_id,config_json,created_at FROM groups LIMIT 200`)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, owner, at int64
			var n, d, cfg string
			_ = rows.Scan(&id, &n, &d, &owner, &cfg, &at)
			out = append(out, map[string]any{"id": id, "name": n, "description": d, "owner_id": owner, "config": cfg})
		}
		ok(w, out)
	}
}

func CreateGroup(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		var body struct{ Name, Description string }
		if err := decode(r, &body); err != nil || body.Name == "" {
			errJSON(w, 400, "name required")
			return
		}
		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		res, _ := tx.Exec(`INSERT INTO groups(name,description,owner_id,config_json,created_at) VALUES(?,?,?,'{}',?)`,
			body.Name, body.Description, uid, time.Now().Unix())
		id, _ := res.LastInsertId()
		_, _ = tx.Exec(`INSERT INTO group_members(group_id,user_id,role) VALUES(?,?,'owner')`, id, uid)
		_ = tx.Commit()
		ok(w, map[string]any{"id": id})
	}
}

func GetGroup(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, _ := pathInt(r, "id")
		var gid, owner, at int64
		var n, d, cfg string
		err := st.DB.QueryRow(`SELECT id,name,description,owner_id,config_json,created_at FROM groups WHERE id=?`, id).
			Scan(&gid, &n, &d, &owner, &cfg, &at)
		if err != nil {
			errJSON(w, 404, "group not found")
			return
		}
		rows, _ := st.DB.Query(`SELECT user_id,role FROM group_members WHERE group_id=?`, id)
		defer rows.Close()
		members := []map[string]any{}
		for rows.Next() {
			var u int64
			var r string
			_ = rows.Scan(&u, &r)
			members = append(members, map[string]any{"user_id": u, "role": r})
		}
		ok(w, map[string]any{"id": gid, "name": n, "description": d, "owner_id": owner,
			"config": cfg, "created_at": at, "members": members})
	}
}

func UpdateGroupConfig(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		id, _ := pathInt(r, "id")
		var body struct {
			ConfigJSON string `json:"config_json"`
		}
		if err := decode(r, &body); err != nil || body.ConfigJSON == "" {
			errJSON(w, 400, "config_json required")
			return
		}
		res, err := st.DB.Exec(`UPDATE groups SET config_json=? WHERE id=? AND owner_id=?`, body.ConfigJSON, id, uid)
		if err != nil {
			errJSON(w, 500, "failed")
			return
		}
		n, _ := res.RowsAffected()
		if n == 0 {
			errJSON(w, 404, "not found or not owned")
			return
		}
		ok(w, map[string]any{"updated": true})
	}
}

func JoinGroup(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		id, _ := pathInt(r, "id")
		_, err := st.DB.Exec(`INSERT OR IGNORE INTO group_members(group_id,user_id,role) VALUES(?,?,'member')`, id, uid)
		if err != nil {
			errJSON(w, 500, "join failed")
			return
		}
		ok(w, map[string]any{"joined": true})
	}
}

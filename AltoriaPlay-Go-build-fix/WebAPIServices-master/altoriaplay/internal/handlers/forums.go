package handlers

import (
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func ListForums(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, _ := st.DB.Query(`SELECT id,name,description,settings_json,created_at FROM forums`)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, at int64
			var n, d, s string
			_ = rows.Scan(&id, &n, &d, &s, &at)
			out = append(out, map[string]any{"id": id, "name": n, "description": d, "settings": s, "created_at": at})
		}
		ok(w, out)
	}
}

func CreateForum(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		if !isAdmin(st, uid) {
			errJSON(w, 403, "admin only")
			return
		}
		var body struct{ Name, Description string }
		if err := decode(r, &body); err != nil || body.Name == "" {
			errJSON(w, 400, "name required")
			return
		}
		res, _ := st.DB.Exec(`INSERT INTO forums(name,description,settings_json,created_at) VALUES(?,?,'{}',?)`,
			body.Name, body.Description, time.Now().Unix())
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"id": id})
	}
}

func ListPosts(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		fid, _ := pathInt(r, "id")
		rows, _ := st.DB.Query(
			`SELECT p.id,p.author_id,u.username,p.title,p.body,p.created_at
			 FROM forum_posts p JOIN users u ON u.id=p.author_id
			 WHERE p.forum_id=? ORDER BY p.created_at DESC LIMIT 200`, fid)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, aid, at int64
			var un, t, b string
			_ = rows.Scan(&id, &aid, &un, &t, &b, &at)
			out = append(out, map[string]any{"id": id, "author_id": aid, "author": un, "title": t, "body": b, "created_at": at})
		}
		ok(w, out)
	}
}

func CreatePost(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		fid, _ := pathInt(r, "id")
		var body struct{ Title, Body string }
		if err := decode(r, &body); err != nil || body.Title == "" || body.Body == "" {
			errJSON(w, 400, "title and body required")
			return
		}
		res, _ := st.DB.Exec(`INSERT INTO forum_posts(forum_id,author_id,title,body,created_at) VALUES(?,?,?,?,?)`,
			fid, uid, body.Title, body.Body, time.Now().Unix())
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"id": id})
	}
}

func CreateReply(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		pid, _ := pathInt(r, "id")
		var body struct {
			Body string `json:"body"`
		}
		if err := decode(r, &body); err != nil || body.Body == "" {
			errJSON(w, 400, "body required")
			return
		}
		res, _ := st.DB.Exec(`INSERT INTO forum_replies(post_id,author_id,body,created_at) VALUES(?,?,?,?)`,
			pid, uid, body.Body, time.Now().Unix())
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"id": id})
	}
}

func UpdateForumSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		if !isAdmin(st, uid) {
			errJSON(w, 403, "admin only")
			return
		}
		fid, _ := pathInt(r, "id")
		var body struct {
			SettingsJSON string `json:"settings_json"`
		}
		if err := decode(r, &body); err != nil || body.SettingsJSON == "" {
			errJSON(w, 400, "settings_json required")
			return
		}
		_, _ = st.DB.Exec(`UPDATE forums SET settings_json=? WHERE id=?`, body.SettingsJSON, fid)
		ok(w, map[string]any{"updated": true})
	}
}

package handlers

import (
	"database/sql"
	"net/http"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func GroupWall(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, http.StatusBadRequest, "invalid group id")
			return
		}
		if r.Method == http.MethodPost {
			uid, authenticated := requireAuth(st, am, w, r)
			if !authenticated {
				return
			}
			var member int
			if err := st.DB.QueryRow(`SELECT 1 FROM group_members WHERE group_id=? AND user_id=?`, groupID, uid).Scan(&member); err == sql.ErrNoRows {
				errJSON(w, http.StatusForbidden, "you must be a group member to post on the wall")
				return
			} else if err != nil {
				errJSON(w, http.StatusInternalServerError, "group membership lookup failed")
				return
			}
			var body struct {
				Body string `json:"body"`
			}
			if err := decode(r, &body); err != nil {
				decodeFailure(w, err, "invalid JSON body")
				return
			}
			body.Body = strings.TrimSpace(body.Body)
			if body.Body == "" || len(body.Body) > 10000 {
				errJSON(w, http.StatusBadRequest, "wall post body must contain 1-10000 characters")
				return
			}
			res, err := st.DB.Exec(`INSERT INTO group_wall_posts(group_id,author_id,body,created_at) VALUES(?,?,?,?)`, groupID, uid, body.Body, time.Now().Unix())
			if err != nil {
				errJSON(w, 500, "could not create group wall post")
				return
			}
			id, err := res.LastInsertId()
			if err != nil {
				errJSON(w, 500, "could not read wall post id")
				return
			}
			ok(w, map[string]any{"id": id})
			return
		}
		var exists int
		if err := st.DB.QueryRow(`SELECT 1 FROM groups WHERE id=?`, groupID).Scan(&exists); err == sql.ErrNoRows {
			errJSON(w, 404, "group not found")
			return
		} else if err != nil {
			errJSON(w, 500, "group lookup failed")
			return
		}
		rows, err := st.DB.Query(`SELECT p.id,p.author_id,u.username,COALESCE(u.display_name,''),COALESCE(u.avatar_url,''),p.body,p.created_at FROM group_wall_posts p JOIN users u ON u.id=p.author_id WHERE p.group_id=? ORDER BY p.created_at DESC,p.id DESC LIMIT 500`, groupID)
		if err != nil {
			errJSON(w, 500, "group wall lookup failed")
			return
		}
		defer rows.Close()
		out := make([]map[string]any, 0)
		for rows.Next() {
			var id, authorID, createdAt int64
			var username, displayName, avatarURL, body string
			if err := rows.Scan(&id, &authorID, &username, &displayName, &avatarURL, &body, &createdAt); err != nil {
				errJSON(w, 500, "group wall data could not be read")
				return
			}
			out = append(out, map[string]any{"id": id, "author_id": authorID, "author": map[string]any{"username": username, "display_name": displayName, "avatar_url": avatarURL}, "body": body, "created_at": createdAt})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "group wall data could not be read")
			return
		}
		ok(w, out)
	}
}

func GroupAnnouncements(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid group id")
			return
		}
		if r.Method == http.MethodPost {
			uid, authenticated := requireAuth(st, am, w, r)
			if !authenticated {
				return
			}
			if !requireGroupPermission(st, groupID, uid, "manage_messages", w) {
				return
			}
			var body struct {
				Title string `json:"title"`
				Body  string `json:"body"`
			}
			if err := decode(r, &body); err != nil {
				decodeFailure(w, err, "invalid JSON body")
				return
			}
			body.Title, body.Body = strings.TrimSpace(body.Title), strings.TrimSpace(body.Body)
			if body.Title == "" || len(body.Title) > 120 || body.Body == "" || len(body.Body) > 20000 {
				errJSON(w, 400, "announcement title (1-120 chars) and body (1-20000 chars) are required")
				return
			}
			now := time.Now().Unix()
			res, err := st.DB.Exec(`INSERT INTO group_announcements(group_id,author_id,title,body,created_at,updated_at) VALUES(?,?,?,?,?,?)`, groupID, uid, body.Title, body.Body, now, now)
			if err != nil {
				errJSON(w, 500, "could not create group announcement")
				return
			}
			id, err := res.LastInsertId()
			if err != nil {
				errJSON(w, 500, "could not read announcement id")
				return
			}
			ok(w, map[string]any{"id": id})
			return
		}
		var exists int
		if err := st.DB.QueryRow(`SELECT 1 FROM groups WHERE id=?`, groupID).Scan(&exists); err == sql.ErrNoRows {
			errJSON(w, 404, "group not found")
			return
		} else if err != nil {
			errJSON(w, 500, "group lookup failed")
			return
		}
		rows, err := st.DB.Query(`SELECT a.id,a.author_id,u.username,COALESCE(u.display_name,''),a.title,a.body,a.created_at,a.updated_at FROM group_announcements a JOIN users u ON u.id=a.author_id WHERE a.group_id=? ORDER BY a.created_at DESC,a.id DESC LIMIT 500`, groupID)
		if err != nil {
			errJSON(w, 500, "group announcements lookup failed")
			return
		}
		defer rows.Close()
		out := make([]map[string]any, 0)
		for rows.Next() {
			var id, authorID, createdAt, updatedAt int64
			var username, displayName, title, body string
			if err := rows.Scan(&id, &authorID, &username, &displayName, &title, &body, &createdAt, &updatedAt); err != nil {
				errJSON(w, 500, "group announcement data could not be read")
				return
			}
			out = append(out, map[string]any{"id": id, "author_id": authorID, "author": map[string]any{"username": username, "display_name": displayName}, "title": title, "body": body, "created_at": createdAt, "updated_at": updatedAt})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "group announcement data could not be read")
			return
		}
		ok(w, out)
	}
}

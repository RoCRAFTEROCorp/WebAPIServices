package handlers

import (
	"database/sql"
	"encoding/json"
	"net/http"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func ListForums(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, err := st.DB.Query(`SELECT id,name,description,settings_json,created_at FROM forums ORDER BY id DESC LIMIT 200`)
		if err != nil {
			errJSON(w, 500, "forums lookup failed")
			return
		}
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, createdAt int64
			var name, description, settingsJSON string
			if err := rows.Scan(&id, &name, &description, &settingsJSON, &createdAt); err != nil {
				errJSON(w, 500, "forum data could not be read")
				return
			}
			var settings any
			if json.Unmarshal([]byte(settingsJSON), &settings) != nil {
				settings = map[string]any{}
			}
			out = append(out, map[string]any{"id": id, "name": name, "description": description, "settings": settings, "created_at": createdAt})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "forum data could not be read")
			return
		}
		ok(w, out)
	}
}

func CreateForum(st *store.Store, am *auth.Manager, defaultSettings map[string]any) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		if !requireAdmin(st, uid, w) {
			return
		}
		var body struct {
			Name        string `json:"name"`
			Description string `json:"description"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		body.Name = strings.TrimSpace(body.Name)
		if body.Name == "" || len(body.Name) > 80 || len(body.Description) > 2000 {
			errJSON(w, 400, "name (1-80 chars) and description (max 2000 chars) required")
			return
		}
		settings := defaultSettings
		if settings == nil {
			settings = map[string]any{"locked": false, "allow_replies": true}
		}
		settingsBytes, err := json.Marshal(settings)
		if err != nil {
			errJSON(w, 500, "default forum settings are invalid")
			return
		}
		res, err := st.DB.Exec(`INSERT INTO forums(name,description,settings_json,created_at) VALUES(?,?,?,?)`, body.Name, body.Description, string(settingsBytes), time.Now().Unix())
		if err != nil {
			errJSON(w, 500, "could not create forum")
			return
		}
		id, err := res.LastInsertId()
		if err != nil {
			errJSON(w, 500, "could not read forum id")
			return
		}
		ok(w, map[string]any{"id": id})
	}
}

func ListPosts(st *store.Store, managers ...*auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var am *auth.Manager
		if len(managers) > 0 {
			am = managers[0]
		}
		forumID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid forum id")
			return
		}
		var exists int
		if err := st.DB.QueryRow(`SELECT 1 FROM forums WHERE id=?`, forumID).Scan(&exists); err == sql.ErrNoRows {
			errJSON(w, 404, "forum not found")
			return
		} else if err != nil {
			errJSON(w, 500, "forum lookup failed")
			return
		}
		rows, err := st.DB.Query(`SELECT p.id,p.author_id,u.username,p.title,p.body,p.created_at FROM forum_posts p JOIN users u ON u.id=p.author_id WHERE p.forum_id=? ORDER BY p.created_at DESC,p.id DESC LIMIT 500`, forumID)
		if err != nil {
			errJSON(w, 500, "forum posts lookup failed")
			return
		}
		type postRow struct {
			id, authorID, createdAt int64
			username, title, body   string
		}
		posts := make([]postRow, 0)
		for rows.Next() {
			var p postRow
			if err := rows.Scan(&p.id, &p.authorID, &p.username, &p.title, &p.body, &p.createdAt); err != nil {
				rows.Close()
				errJSON(w, 500, "forum post data could not be read")
				return
			}
			posts = append(posts, p)
		}
		if err := rows.Err(); err != nil {
			rows.Close()
			errJSON(w, 500, "forum post data could not be read")
			return
		}
		rows.Close()
		out := make([]map[string]any, 0, len(posts))
		for _, p := range posts {
			visible, visibilityErr := userFeatureVisible(st, am, r, p.authorID, "forums_visibility")
			if visibilityErr != nil {
				errJSON(w, 500, "forum privacy settings could not be read")
				return
			}
			if visible {
				out = append(out, map[string]any{"id": p.id, "author_id": p.authorID, "author": p.username, "title": p.title, "body": p.body, "created_at": p.createdAt})
			}
		}
		ok(w, out)
	}
}

func CreatePost(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		forumID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid forum id")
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
			errJSON(w, 400, "title (max 120 chars) and body (max 20000 chars) required")
			return
		}
		var settingsJSON string
		if err := st.DB.QueryRow(`SELECT settings_json FROM forums WHERE id=?`, forumID).Scan(&settingsJSON); err == sql.ErrNoRows {
			errJSON(w, 404, "forum not found")
			return
		} else if err != nil {
			errJSON(w, 500, "forum lookup failed")
			return
		}
		var settings struct {
			Locked bool `json:"locked"`
		}
		if err := json.Unmarshal([]byte(settingsJSON), &settings); err != nil {
			errJSON(w, 500, "forum settings are invalid")
			return
		}
		if settings.Locked {
			admin, adminErr := isAdmin(st, uid)
			if adminErr != nil {
				errJSON(w, http.StatusInternalServerError, "permission check failed")
				return
			}
			if !admin {
				errJSON(w, http.StatusForbidden, "this forum is locked")
				return
			}
		}
		res, err := st.DB.Exec(`INSERT INTO forum_posts(forum_id,author_id,title,body,created_at) VALUES(?,?,?,?,?)`, forumID, uid, body.Title, body.Body, time.Now().Unix())
		if err != nil {
			errJSON(w, 500, "could not create forum post")
			return
		}
		id, err := res.LastInsertId()
		if err != nil {
			errJSON(w, 500, "could not read post id")
			return
		}
		ok(w, map[string]any{"id": id})
	}
}

func CreateReply(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		postID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid post id")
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
		if body.Body == "" || len(body.Body) > 20000 {
			errJSON(w, 400, "reply body must contain 1-20000 characters")
			return
		}
		var settingsJSON string
		err = st.DB.QueryRow(`SELECT f.settings_json FROM forum_posts p JOIN forums f ON f.id=p.forum_id WHERE p.id=?`, postID).Scan(&settingsJSON)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "forum post not found")
			return
		}
		if err != nil {
			errJSON(w, 500, "forum post lookup failed")
			return
		}
		var settings struct {
			Locked       bool  `json:"locked"`
			AllowReplies *bool `json:"allow_replies"`
		}
		if err := json.Unmarshal([]byte(settingsJSON), &settings); err != nil {
			errJSON(w, 500, "forum settings are invalid")
			return
		}
		repliesDisabled := settings.Locked || (settings.AllowReplies != nil && !*settings.AllowReplies)
		if repliesDisabled {
			admin, adminErr := isAdmin(st, uid)
			if adminErr != nil {
				errJSON(w, http.StatusInternalServerError, "permission check failed")
				return
			}
			if !admin {
				errJSON(w, http.StatusForbidden, "replies are disabled for this forum")
				return
			}
		}
		res, err := st.DB.Exec(`INSERT INTO forum_replies(post_id,author_id,body,created_at) VALUES(?,?,?,?)`, postID, uid, body.Body, time.Now().Unix())
		if err != nil {
			errJSON(w, 500, "could not create reply")
			return
		}
		id, err := res.LastInsertId()
		if err != nil {
			errJSON(w, 500, "could not read reply id")
			return
		}
		ok(w, map[string]any{"id": id})
	}
}

func UpdateForumSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		if !requireAdmin(st, uid, w) {
			return
		}
		forumID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid forum id")
			return
		}
		var body struct {
			SettingsJSON json.RawMessage `json:"settings_json"`
		}
		if err := decode(r, &body); err != nil || len(body.SettingsJSON) == 0 || !json.Valid(body.SettingsJSON) || len(body.SettingsJSON) > 16<<10 || !isJSONObject(body.SettingsJSON) {
			decodeFailure(w, err, "settings_json must be a JSON object no larger than 16 KiB")
			return
		}
		var settings map[string]json.RawMessage
		if err := json.Unmarshal(body.SettingsJSON, &settings); err != nil || len(settings) == 0 {
			errJSON(w, 400, "settings_json must contain locked and/or allow_replies boolean values")
			return
		}
		for key, raw := range settings {
			if strings.TrimSpace(string(raw)) == "null" {
				errJSON(w, 400, "forum settings must not be null")
				return
			}
			if key != "locked" && key != "allow_replies" {
				errJSON(w, 400, "unsupported forum setting: "+key)
				return
			}
			var value bool
			if err := json.Unmarshal(raw, &value); err != nil {
				errJSON(w, 400, "forum settings must be boolean values")
				return
			}
		}
		res, err := st.DB.Exec(`UPDATE forums SET settings_json=? WHERE id=?`, string(body.SettingsJSON), forumID)
		if err != nil {
			errJSON(w, 500, "forum settings update failed")
			return
		}
		n, err := res.RowsAffected()
		if err != nil {
			errJSON(w, 500, "could not verify forum update")
			return
		}
		if n == 0 {
			errJSON(w, 404, "forum not found")
			return
		}
		ok(w, map[string]any{"updated": true})
	}
}

func isJSONObject(raw []byte) bool {
	var value map[string]json.RawMessage
	return json.Unmarshal(raw, &value) == nil && value != nil
}

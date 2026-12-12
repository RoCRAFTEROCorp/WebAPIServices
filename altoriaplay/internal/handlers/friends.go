package handlers

import (
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func ListFriends(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		rows, err := st.DB.Query(
			`SELECT u.id,u.username,u.display_name,u.presence FROM friends f
			 JOIN users u ON u.id = f.friend_id WHERE f.user_id=?`, uid)
		if err != nil {
			errJSON(w, 500, "friends lookup failed")
			return
		}
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id int64
			var un, dn string
			var pr int
			_ = rows.Scan(&id, &un, &dn, &pr)
			out = append(out, map[string]any{"id": id, "username": un, "display_name": dn, "presence": pr})
		}
		ok(w, out)
	}
}

func SendFriendRequest(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		var body struct {
			ToUserID int64 `json:"to_user_id"`
		}
		if err := decode(r, &body); err != nil || body.ToUserID == 0 || body.ToUserID == uid {
			errJSON(w, 400, "valid to_user_id required")
			return
		}
		if !userExists(st, body.ToUserID) {
			errJSON(w, 404, "target user not found")
			return
		}
		res, err := st.DB.Exec(
			`INSERT INTO friend_requests(from_user_id,to_user_id,status,created_at) VALUES(?,?,'pending',?)`,
			uid, body.ToUserID, time.Now().Unix())
		if err != nil {
			errJSON(w, 500, "could not create request")
			return
		}
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"request_id": id})
	}
}

func ListFriendRequests(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		rows, _ := st.DB.Query(
			`SELECT fr.id, fr.from_user_id, u.username, fr.status, fr.created_at
			 FROM friend_requests fr JOIN users u ON u.id=fr.from_user_id
			 WHERE fr.to_user_id=? AND fr.status='pending'`, uid)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, from, at int64
			var un, status string
			_ = rows.Scan(&id, &from, &un, &status, &at)
			out = append(out, map[string]any{
				"id": id, "from_user_id": from, "from_username": un, "status": status, "created_at": at,
			})
		}
		ok(w, out)
	}
}

func AcceptFriendRequest(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		rid, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid request id")
			return
		}
		var fromID, toID int64
		var status string
		err = st.DB.QueryRow(`SELECT from_user_id,to_user_id,status FROM friend_requests WHERE id=?`, rid).
			Scan(&fromID, &toID, &status)
		if err != nil || toID != uid || status != "pending" {
			errJSON(w, 400, "request not pending or not addressed to you")
			return
		}
		tx, _ := st.DB.Begin()
		now := time.Now().Unix()
		_, _ = tx.Exec(`UPDATE friend_requests SET status='accepted' WHERE id=?`, rid)
		_, _ = tx.Exec(`INSERT OR IGNORE INTO friends(user_id,friend_id,created_at) VALUES(?,?,?)`, fromID, toID, now)
		_, _ = tx.Exec(`INSERT OR IGNORE INTO friends(user_id,friend_id,created_at) VALUES(?,?,?)`, toID, fromID, now)
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "transaction failed")
			return
		}
		ok(w, map[string]any{"accepted": true})
	}
}

func DeclineFriendRequest(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		rid, _ := pathInt(r, "id")
		res, err := st.DB.Exec(
			`UPDATE friend_requests SET status='declined' WHERE id=? AND to_user_id=? AND status='pending'`, rid, uid)
		if err != nil {
			errJSON(w, 500, "failed")
			return
		}
		n, _ := res.RowsAffected()
		if n == 0 {
			errJSON(w, 400, "request not pending or not yours")
			return
		}
		ok(w, map[string]any{"declined": true})
	}
}

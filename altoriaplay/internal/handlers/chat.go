package handlers

import (
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func ListChats(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		rows, _ := st.DB.Query(
			`SELECT c.id,c.kind,c.name FROM chats c JOIN chat_members m ON m.chat_id=c.id WHERE m.user_id=?`, uid)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id int64
			var kind, name string
			_ = rows.Scan(&id, &kind, &name)
			out = append(out, map[string]any{"id": id, "kind": kind, "name": name})
		}
		ok(w, out)
	}
}

func OpenDM(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		var body struct {
			UserID int64 `json:"user_id"`
		}
		if err := decode(r, &body); err != nil || body.UserID == 0 {
			errJSON(w, 400, "user_id required")
			return
		}
		if !areFriends(st, uid, body.UserID) {
			errJSON(w, 403, "you can only DM friends")
			return
		}

		var chatID int64
		err := st.DB.QueryRow(
			`SELECT c.id FROM chats c
			 JOIN chat_members a ON a.chat_id=c.id AND a.user_id=?
			 JOIN chat_members b ON b.chat_id=c.id AND b.user_id=?
			 WHERE c.kind='dm' LIMIT 1`, uid, body.UserID).Scan(&chatID)
		if err == nil {
			ok(w, map[string]any{"id": chatID})
			return
		}

		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		res, _ := tx.Exec(`INSERT INTO chats(kind,name,created_at) VALUES('dm','',?)`, time.Now().Unix())
		chatID, _ = res.LastInsertId()
		_, _ = tx.Exec(`INSERT INTO chat_members(chat_id,user_id) VALUES(?,?)`, chatID, uid)
		_, _ = tx.Exec(`INSERT INTO chat_members(chat_id,user_id) VALUES(?,?)`, chatID, body.UserID)
		_ = tx.Commit()
		ok(w, map[string]any{"id": chatID})
	}
}

func CreateGroupChat(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		var body struct {
			Name    string  `json:"name"`
			Members []int64 `json:"members"`
		}
		if err := decode(r, &body); err != nil || body.Name == "" {
			errJSON(w, 400, "name required")
			return
		}
		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		res, _ := tx.Exec(`INSERT INTO chats(kind,name,created_at) VALUES('group',?,?)`, body.Name, time.Now().Unix())
		chatID, _ := res.LastInsertId()
		_, _ = tx.Exec(`INSERT INTO chat_members(chat_id,user_id) VALUES(?,?)`, chatID, uid)
		for _, m := range body.Members {
			if m != uid && areFriends(st, uid, m) {
				_, _ = tx.Exec(`INSERT OR IGNORE INTO chat_members(chat_id,user_id) VALUES(?,?)`, chatID, m)
			}
		}
		_ = tx.Commit()
		ok(w, map[string]any{"id": chatID})
	}
}

func InviteToGroupChat(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		cid, _ := pathInt(r, "id")
		var body struct {
			UserID int64 `json:"user_id"`
		}
		if err := decode(r, &body); err != nil || body.UserID == 0 {
			errJSON(w, 400, "user_id required")
			return
		}
		var kind string
		if err := st.DB.QueryRow(`SELECT kind FROM chats WHERE id=?`, cid).Scan(&kind); err != nil || kind != "group" {
			errJSON(w, 404, "group chat not found")
			return
		}
		if !inChat(st, cid, uid) {
			errJSON(w, 403, "not a member of this chat")
			return
		}
		if !areFriends(st, uid, body.UserID) {
			errJSON(w, 403, "you can only invite friends")
			return
		}
		_, _ = st.DB.Exec(`INSERT OR IGNORE INTO chat_members(chat_id,user_id) VALUES(?,?)`, cid, body.UserID)
		ok(w, map[string]any{"invited": true})
	}
}

func ListMessages(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		cid, _ := pathInt(r, "id")
		if !inChat(st, cid, uid) {
			errJSON(w, 403, "not a chat member")
			return
		}
		rows, _ := st.DB.Query(
			`SELECT id,sender_id,body,created_at FROM messages WHERE chat_id=? ORDER BY id ASC LIMIT 500`, cid)
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, sid, at int64
			var body string
			_ = rows.Scan(&id, &sid, &body, &at)
			out = append(out, map[string]any{"id": id, "sender_id": sid, "body": body, "created_at": at})
		}
		ok(w, out)
	}
}

func SendMessage(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		cid, _ := pathInt(r, "id")
		if !inChat(st, cid, uid) {
			errJSON(w, 403, "not a chat member")
			return
		}
		var body struct {
			Body string `json:"body"`
		}
		if err := decode(r, &body); err != nil || body.Body == "" {
			errJSON(w, 400, "body required")
			return
		}
		res, _ := st.DB.Exec(`INSERT INTO messages(chat_id,sender_id,body,created_at) VALUES(?,?,?,?)`,
			cid, uid, body.Body, time.Now().Unix())
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"id": id})
	}
}

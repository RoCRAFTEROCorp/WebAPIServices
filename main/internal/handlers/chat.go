package handlers

import (
	"database/sql"
	"errors"
	"net/http"
	"strconv"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func ListChats(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		// Include the complete member list with usernames. The client needs this
		// to label direct messages with the other participant instead of falling
		// back to an anonymous "Chat #id" title.
		rows, err := st.DB.Query(`
			SELECT c.id,c.kind,COALESCE(c.name,''),cm.user_id,COALESCE(u.username,'')
			FROM chats c
			JOIN chat_members viewer ON viewer.chat_id=c.id AND viewer.user_id=?
			JOIN chat_members cm ON cm.chat_id=c.id
			LEFT JOIN users u ON u.id=cm.user_id
			WHERE c.id IN (
				SELECT my_chat.chat_id FROM chat_members my_chat
				WHERE my_chat.user_id=? ORDER BY my_chat.chat_id DESC LIMIT 200
			)
			ORDER BY c.id DESC,cm.user_id ASC`, uid, uid)
		if err != nil {
			errJSON(w, 500, "chats lookup failed")
			return
		}
		defer rows.Close()
		out := []map[string]any{}
		byID := make(map[int64]map[string]any)
		for rows.Next() {
			var id, memberID int64
			var kind, name, username string
			if err := rows.Scan(&id, &kind, &name, &memberID, &username); err != nil {
				errJSON(w, 500, "chat data could not be read")
				return
			}
			chat, exists := byID[id]
			if !exists {
				members := []map[string]any{}
				chat = map[string]any{"id": id, "kind": kind, "name": name, "members": members}
				byID[id] = chat
				out = append(out, chat)
			}
			members := chat["members"].([]map[string]any)
			members = append(members, map[string]any{
				"user_id":  memberID,
				"username": username,
				"is_self":  memberID == uid,
			})
			chat["members"] = members
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "chat data could not be read")
			return
		}
		ok(w, out)
	}
}

func OpenDM(st *store.Store, am *auth.Manager, requireFriendship bool) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			UserID int64 `json:"user_id"`
		}
		if err := decode(r, &body); err != nil || body.UserID <= 0 || body.UserID == uid {
			decodeFailure(w, err, "valid user_id other than yourself is required")
			return
		}
		if !requireUserExists(st, body.UserID, w, "user not found") {
			return
		}
		targetSettings, settingsErr := readUserSettings(st, body.UserID)
		if settingsErr != nil {
			errJSON(w, 500, "Could not read target user's messaging settings")
			return
		}
		messagePrivacy, _ := targetSettings["message_privacy"].(string)
		chatVisibility, _ := targetSettings["chat_visibility"].(string)
		if chatVisibility == "nobody" {
			errJSON(w, 403, "This user does not accept chats")
			return
		}
		if chatVisibility == "friends" && !requireFriends(st, uid, body.UserID, w, "this user only accepts chats from friends") {
			return
		}
		if messagePrivacy == "nobody" {
			errJSON(w, 403, "This user does not accept direct messages")
			return
		}
		if messagePrivacy == "friends" && !requireFriends(st, uid, body.UserID, w, "this user only accepts direct messages from friends") {
			return
		}
		if requireFriendship && !requireFriends(st, uid, body.UserID, w, "you can only DM friends") {
			return
		}

		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "chat service temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var chatID int64
		err = tx.QueryRow(`SELECT c.id FROM chats c JOIN chat_members a ON a.chat_id=c.id AND a.user_id=? JOIN chat_members b ON b.chat_id=c.id AND b.user_id=? WHERE c.kind='dm' LIMIT 1`, uid, body.UserID).Scan(&chatID)
		if err == nil {
			if err := tx.Commit(); err != nil {
				errJSON(w, 500, "could not complete chat lookup")
				return
			}
			ok(w, map[string]any{"id": chatID, "existing": true})
			return
		}
		if err != sql.ErrNoRows {
			errJSON(w, 500, "could not look up direct message")
			return
		}
		res, err := tx.Exec(`INSERT INTO chats(kind,name,created_at) VALUES('dm','',?)`, time.Now().Unix())
		if err != nil {
			errJSON(w, 500, "could not create direct message")
			return
		}
		chatID, err = res.LastInsertId()
		if err != nil {
			errJSON(w, 500, "could not read chat id")
			return
		}
		for _, memberID := range []int64{uid, body.UserID} {
			if _, err := tx.Exec(`INSERT INTO chat_members(chat_id,user_id) VALUES(?,?)`, chatID, memberID); err != nil {
				errJSON(w, 500, "could not initialize direct message")
				return
			}
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "could not complete direct message creation")
			return
		}
		ok(w, map[string]any{"id": chatID, "existing": false})
	}
}

func CreateGroupChat(st *store.Store, am *auth.Manager, requireFriendship bool) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			Name      string  `json:"name"`
			Members   []int64 `json:"members"`
			MemberIDs []int64 `json:"member_ids"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		// Accept both API spellings for compatibility with existing clients.
		if len(body.Members) > 0 && len(body.MemberIDs) > 0 {
			errJSON(w, 400, "provide either members or member_ids, not both")
			return
		}
		if len(body.MemberIDs) > 0 {
			body.Members = body.MemberIDs
		}
		body.Name = strings.TrimSpace(body.Name)
		if body.Name == "" || len(body.Name) > 80 || len(body.Members) == 0 || len(body.Members) > 50 {
			errJSON(w, 400, "name (1-80 chars) and between 1 and 50 members are required")
			return
		}
		var actorStatus string
		if err := st.DB.QueryRow(`SELECT COALESCE((SELECT status FROM account_restrictions WHERE user_id=?),'active')`, uid).Scan(&actorStatus); err != nil {
			errJSON(w, 500, "could not verify your account status")
			return
		}
		if actorStatus != "active" {
			errJSON(w, 403, "restricted accounts cannot create group chats")
			return
		}
		unique := map[int64]struct{}{uid: {}}
		for _, memberID := range body.Members {
			if memberID <= 0 {
				errJSON(w, 400, "member ids must be positive")
				return
			}
			if _, exists := unique[memberID]; exists {
				continue
			}
			unique[memberID] = struct{}{}
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "chat creation temporarily unavailable")
			return
		}
		defer tx.Rollback()
		for memberID := range unique {
			if memberID == uid {
				continue
			}
			var exists int
			if err := tx.QueryRow(`SELECT 1 FROM users WHERE id=?`, memberID).Scan(&exists); err != nil {
				if err == sql.ErrNoRows {
					errJSON(w, 404, "group chat member not found")
					return
				}
				errJSON(w, 500, "could not verify group chat member")
				return
			}
			var accountStatus string
			err := tx.QueryRow(`SELECT COALESCE((SELECT status FROM account_restrictions WHERE user_id=?),'active')`, memberID).Scan(&accountStatus)
			if err != nil {
				errJSON(w, 500, "could not verify group chat member account status")
				return
			}
			if accountStatus == "suspended" || accountStatus == "banned" {
				errJSON(w, 403, "group chat members cannot be suspended or banned accounts")
				return
			}
			if requireFriendship {
				if err := tx.QueryRow(`SELECT 1 FROM friends WHERE user_id=? AND friend_id=?`, uid, memberID).Scan(&exists); err != nil {
					if err == sql.ErrNoRows {
						errJSON(w, 403, "all group chat members must be your friends")
						return
					}
					errJSON(w, 500, "could not verify group chat friendship")
					return
				}
			}
		}
		res, err := tx.Exec(`INSERT INTO chats(kind,name,created_at) VALUES('group',?,?)`, body.Name, time.Now().Unix())
		if err != nil {
			errJSON(w, 500, "could not create group chat")
			return
		}
		chatID, err := res.LastInsertId()
		if err != nil {
			errJSON(w, 500, "could not read group chat id")
			return
		}
		for memberID := range unique {
			if _, err := tx.Exec(`INSERT INTO chat_members(chat_id,user_id) VALUES(?,?)`, chatID, memberID); err != nil {
				errJSON(w, 500, "could not initialize group chat members")
				return
			}
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "could not complete group chat creation")
			return
		}
		ok(w, map[string]any{"id": chatID})
	}
}

func InviteToGroupChat(st *store.Store, am *auth.Manager, requireFriendship bool) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		chatID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid chat id")
			return
		}
		var body struct {
			UserID int64 `json:"user_id"`
		}
		if err := decode(r, &body); err != nil || body.UserID <= 0 || body.UserID == uid {
			decodeFailure(w, err, "valid user_id other than yourself is required")
			return
		}
		var kind string
		if err := st.DB.QueryRow(`SELECT kind FROM chats WHERE id=?`, chatID).Scan(&kind); err == sql.ErrNoRows {
			errJSON(w, 404, "group chat not found")
			return
		} else if err != nil {
			errJSON(w, 500, "chat lookup failed")
			return
		}
		if kind != "group" {
			errJSON(w, 400, "invitations are only supported for group chats")
			return
		}
		if !requireChatMember(st, chatID, uid, w) {
			return
		}
		var inviterStatus string
		if err := st.DB.QueryRow(`SELECT COALESCE((SELECT status FROM account_restrictions WHERE user_id=?),'active')`, uid).Scan(&inviterStatus); err != nil {
			errJSON(w, 500, "could not verify your account status")
			return
		}
		if inviterStatus != "active" {
			errJSON(w, 403, "restricted accounts cannot invite group chat members")
			return
		}
		if !requireUserExists(st, body.UserID, w, "target user not found") {
			return
		}
		var accountStatus string
		if err := st.DB.QueryRow(`SELECT COALESCE((SELECT status FROM account_restrictions WHERE user_id=?),'active')`, body.UserID).Scan(&accountStatus); err != nil {
			errJSON(w, 500, "could not verify target account status")
			return
		}
		if accountStatus != "active" {
			errJSON(w, 403, "suspended or banned accounts cannot be invited to group chats")
			return
		}
		if requireFriendship && !requireFriends(st, uid, body.UserID, w, "you can only invite friends") {
			return
		}
		if _, err := st.DB.Exec(`INSERT OR IGNORE INTO chat_members(chat_id,user_id) VALUES(?,?)`, chatID, body.UserID); err != nil {
			errJSON(w, 500, "could not invite user")
			return
		}
		ok(w, map[string]any{"invited": true})
	}
}

func ListMessages(st *store.Store, am *auth.Manager, maxFetch int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		chatID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid chat id")
			return
		}
		if !requireChatMember(st, chatID, uid, w) {
			return
		}
		fetchLimit := maxFetch
		if fetchLimit <= 0 || fetchLimit > 1000 {
			fetchLimit = 500
		}
		beforeID := int64(0)
		if raw := r.URL.Query().Get("before_id"); raw != "" {
			beforeID, err = strconv.ParseInt(raw, 10, 64)
			if err != nil || beforeID <= 0 {
				errJSON(w, 400, "before_id must be a positive integer")
				return
			}
		}
		rows, err := st.DB.Query(`
			SELECT m.id,m.sender_id,COALESCE(u.username,''),m.body,m.created_at
			FROM (
				SELECT id,sender_id,body,created_at FROM messages
				WHERE chat_id=? AND (?=0 OR id<?)
				ORDER BY id DESC LIMIT ?
			) m
			LEFT JOIN users u ON u.id=m.sender_id
			ORDER BY m.id ASC`, chatID, beforeID, beforeID, fetchLimit)
		if err != nil {
			errJSON(w, 500, "messages lookup failed")
			return
		}
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, senderID, createdAt int64
			var senderUsername, body string
			if err := rows.Scan(&id, &senderID, &senderUsername, &body, &createdAt); err != nil {
				errJSON(w, 500, "message data could not be read")
				return
			}
			if strings.TrimSpace(senderUsername) == "" {
				senderUsername = "Usuario #" + strconv.FormatInt(senderID, 10)
			}
			out = append(out, map[string]any{
				"id":              id,
				"sender_id":       senderID,
				"sender_username": senderUsername,
				"sender":          senderUsername, // Backwards-compatible display field.
				"body":            body,
				"created_at":      createdAt,
			})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "message data could not be read")
			return
		}
		ok(w, out)
	}
}

func SendMessage(st *store.Store, am *auth.Manager, requireFriendship bool) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		chatID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid chat id")
			return
		}
		if !requireChatMember(st, chatID, uid, w) {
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
		if body.Body == "" || len(body.Body) > 4000 {
			errJSON(w, 400, "message body must contain 1-4000 characters")
			return
		}
		var kind string
		if err := st.DB.QueryRow(`SELECT kind FROM chats WHERE id=?`, chatID).Scan(&kind); err != nil {
			if errors.Is(err, sql.ErrNoRows) {
				errJSON(w, 404, "Chat not found")
			} else {
				errJSON(w, 500, "Could not verify chat type")
			}
			return
		}
		if kind == "dm" {
			var recipientID int64
			if err := st.DB.QueryRow(`SELECT user_id FROM chat_members WHERE chat_id=? AND user_id<>? LIMIT 1`, chatID, uid).Scan(&recipientID); err != nil {
				errJSON(w, 500, "Could not verify direct message recipient")
				return
			}
			settings, settingsErr := readUserSettings(st, recipientID)
			if settingsErr != nil {
				errJSON(w, 500, "Could not read recipient messaging settings")
				return
			}
			privacy, _ := settings["message_privacy"].(string)
			if privacy == "nobody" {
				errJSON(w, 403, "This user does not accept direct messages")
				return
			}
			if (privacy == "friends" || requireFriendship) && !requireFriends(st, uid, recipientID, w, "This direct message requires an active friendship") {
				return
			}
		}
		res, err := st.DB.Exec(`INSERT INTO messages(chat_id,sender_id,body,created_at) VALUES(?,?,?,?)`, chatID, uid, body.Body, time.Now().Unix())
		if err != nil {
			errJSON(w, 500, "could not send message")
			return
		}
		id, err := res.LastInsertId()
		if err != nil {
			errJSON(w, 500, "message sent but id could not be read")
			return
		}
		ok(w, map[string]any{"id": id})
	}
}

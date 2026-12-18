package handlers

import (
	"database/sql"
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func ListFriends(st *store.Store, am *auth.Manager, presenceCodes ...map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}

		// Reconcile only the friends of the current user. This avoids returning
		// the stale users.presence value while keeping the query cost bounded to
		// the caller's friend list.
		if len(presenceCodes) > 0 {
			idRows, err := st.DB.Query(`SELECT friend_id FROM friends WHERE user_id=? ORDER BY friend_id LIMIT 1000`, uid)
			if err != nil {
				errJSON(w, http.StatusInternalServerError, "friends lookup failed")
				return
			}
			friendIDs := make([]int64, 0)
			for idRows.Next() {
				var friendID int64
				if err := idRows.Scan(&friendID); err != nil {
					idRows.Close()
					errJSON(w, http.StatusInternalServerError, "friend data could not be read")
					return
				}
				friendIDs = append(friendIDs, friendID)
			}
			if err := idRows.Err(); err != nil {
				idRows.Close()
				errJSON(w, http.StatusInternalServerError, "friend data could not be read")
				return
			}
			if err := idRows.Close(); err != nil {
				errJSON(w, http.StatusInternalServerError, "friend data could not be read")
				return
			}
			if err := refreshPresenceForUsers(st, friendIDs, presenceCodes[0]); err != nil {
				errJSON(w, http.StatusInternalServerError, "friend presence could not be refreshed")
				return
			}
		}

		rows, err := st.DB.Query(`SELECT u.id,u.username,COALESCE(u.display_name,''),u.presence,COALESCE(s.settings_json,'{}') FROM friends f JOIN users u ON u.id=f.friend_id LEFT JOIN user_settings s ON s.user_id=u.id WHERE f.user_id=? ORDER BY u.username LIMIT 1000`, uid)
		if err != nil {
			errJSON(w, 500, "friends lookup failed")
			return
		}
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id int64
			var username, displayName string
			var presence int
			var settingsJSON string
			if err := rows.Scan(&id, &username, &displayName, &presence, &settingsJSON); err != nil {
				errJSON(w, 500, "friend data could not be read")
				return
			}
			settings, err := mergeUserSettingsJSON(settingsJSON)
			if err != nil {
				errJSON(w, 500, "Friend privacy settings could not be read")
				return
			}
			entry := map[string]any{"id": id, "username": username, "display_name": displayName}
			// Every entry in this endpoint is already a friend of the requester,
			// so presence_visibility="friends" permits the value.
			if presenceVisibleWithSettings(settings, uid, id, true) {
				entry["presence"] = presence
			}
			out = append(out, entry)
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "friend data could not be read")
			return
		}
		ok(w, out)
	}
}

func SendFriendRequest(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			ToUserID int64 `json:"to_user_id"`
		}
		if err := decode(r, &body); err != nil || body.ToUserID <= 0 || body.ToUserID == uid {
			decodeFailure(w, err, "valid to_user_id other than yourself is required")
			return
		}
		targetSettings, settingsErr := readUserSettings(st, body.ToUserID)
		if settingsErr != nil {
			errJSON(w, 500, "Could not read target user's friendship settings")
			return
		}
		privacy, _ := targetSettings["friend_request_privacy"].(string)
		if privacy == "nobody" {
			errJSON(w, 403, "This user does not accept friend requests")
			return
		}
		if privacy == "friends" {
			var mutual int
			if err := st.DB.QueryRow(`SELECT 1 FROM friends a JOIN friends b ON a.friend_id=b.friend_id WHERE a.user_id=? AND b.user_id=? LIMIT 1`, uid, body.ToUserID).Scan(&mutual); err == sql.ErrNoRows {
				errJSON(w, 403, "This user only accepts friend requests from mutual friends")
				return
			} else if err != nil {
				errJSON(w, 500, "Could not verify mutual friendship")
				return
			}
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "friend service temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var exists int
		if err := tx.QueryRow(`SELECT 1 FROM users WHERE id=?`, body.ToUserID).Scan(&exists); err == sql.ErrNoRows {
			errJSON(w, 404, "target user not found")
			return
		} else if err != nil {
			errJSON(w, 500, "could not verify target user")
			return
		}
		if err := tx.QueryRow(`SELECT 1 FROM friends WHERE user_id=? AND friend_id=?`, uid, body.ToUserID).Scan(&exists); err == nil {
			errJSON(w, 409, "you are already friends")
			return
		} else if err != sql.ErrNoRows {
			errJSON(w, 500, "could not verify friendship")
			return
		}
		if err := tx.QueryRow(`SELECT 1 FROM friend_requests WHERE status='pending' AND ((from_user_id=? AND to_user_id=?) OR (from_user_id=? AND to_user_id=?)) LIMIT 1`, uid, body.ToUserID, body.ToUserID, uid).Scan(&exists); err == nil {
			errJSON(w, 409, "a pending friend request already exists")
			return
		} else if err != sql.ErrNoRows {
			errJSON(w, 500, "could not verify pending requests")
			return
		}
		res, err := tx.Exec(`INSERT INTO friend_requests(from_user_id,to_user_id,status,created_at) VALUES(?,?,'pending',?)`, uid, body.ToUserID, time.Now().Unix())
		if err != nil {
			errJSON(w, 500, "could not create request")
			return
		}
		id, err := res.LastInsertId()
		if err != nil {
			errJSON(w, 500, "could not read request id")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "could not complete friend request")
			return
		}
		ok(w, map[string]any{"request_id": id})
	}
}

func ListFriendRequests(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		rows, err := st.DB.Query(`SELECT fr.id,fr.from_user_id,u.username,fr.status,fr.created_at FROM friend_requests fr JOIN users u ON u.id=fr.from_user_id WHERE fr.to_user_id=? AND fr.status='pending' ORDER BY fr.id DESC LIMIT 500`, uid)
		if err != nil {
			errJSON(w, 500, "friend requests lookup failed")
			return
		}
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, fromID, createdAt int64
			var username, status string
			if err := rows.Scan(&id, &fromID, &username, &status, &createdAt); err != nil {
				errJSON(w, 500, "friend request data could not be read")
				return
			}
			out = append(out, map[string]any{"id": id, "from_user_id": fromID, "from_username": username, "status": status, "created_at": createdAt})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "friend request data could not be read")
			return
		}
		ok(w, out)
	}
}

func AcceptFriendRequest(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		requestID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid request id")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "friend service temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var fromID int64
		err = tx.QueryRow(`SELECT from_user_id FROM friend_requests WHERE id=? AND to_user_id=? AND status='pending'`, requestID, uid).Scan(&fromID)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "pending request not found")
			return
		}
		if err != nil {
			errJSON(w, 500, "friend request lookup failed")
			return
		}
		res, err := tx.Exec(`UPDATE friend_requests SET status='accepted' WHERE id=? AND to_user_id=? AND status='pending'`, requestID, uid)
		if err != nil {
			errJSON(w, 500, "could not accept request")
			return
		}
		n, err := res.RowsAffected()
		if err != nil || n != 1 {
			errJSON(w, 409, "friend request is no longer pending")
			return
		}
		now := time.Now().Unix()
		if _, err := tx.Exec(`INSERT OR IGNORE INTO friends(user_id,friend_id,created_at) VALUES(?,?,?)`, fromID, uid, now); err != nil {
			errJSON(w, 500, "could not create friendship")
			return
		}
		if _, err := tx.Exec(`INSERT OR IGNORE INTO friends(user_id,friend_id,created_at) VALUES(?,?,?)`, uid, fromID, now); err != nil {
			errJSON(w, 500, "could not create friendship")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "friend request transaction failed")
			return
		}
		ok(w, map[string]any{"accepted": true, "friend_user_id": fromID})
	}
}

func DeclineFriendRequest(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		requestID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid request id")
			return
		}
		res, err := st.DB.Exec(`UPDATE friend_requests SET status='declined' WHERE id=? AND to_user_id=? AND status='pending'`, requestID, uid)
		if err != nil {
			errJSON(w, 500, "could not decline request")
			return
		}
		n, err := res.RowsAffected()
		if err != nil {
			errJSON(w, 500, "could not verify request state")
			return
		}
		if n == 0 {
			errJSON(w, 404, "pending request not found")
			return
		}
		ok(w, map[string]any{"declined": true})
	}
}

// RemoveFriend removes an existing friendship for the authenticated caller.
// Friendship rows are stored in both directions, so both sides are deleted
// atomically. The target user ID is taken from the URL; the caller identity is
// always taken from the authenticated session.
func RemoveFriend(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		friendID, err := pathInt(r, "user_id")
		if err != nil || friendID <= 0 || friendID == uid {
			errJSON(w, http.StatusBadRequest, "valid friend user_id other than yourself is required")
			return
		}

		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "friend service temporarily unavailable")
			return
		}
		defer tx.Rollback()

		var exists int
		err = tx.QueryRow(`SELECT 1 FROM friends WHERE user_id=? AND friend_id=?`, uid, friendID).Scan(&exists)
		if err == sql.ErrNoRows {
			errJSON(w, http.StatusNotFound, "friendship not found")
			return
		}
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "could not verify friendship")
			return
		}

		if _, err := tx.Exec(`DELETE FROM friends WHERE (user_id=? AND friend_id=?) OR (user_id=? AND friend_id=?)`, uid, friendID, friendID, uid); err != nil {
			errJSON(w, http.StatusInternalServerError, "could not remove friendship")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, http.StatusInternalServerError, "could not complete friend removal")
			return
		}
		w.WriteHeader(http.StatusNoContent)
	}
}

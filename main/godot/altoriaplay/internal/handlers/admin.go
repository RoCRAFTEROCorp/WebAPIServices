package handlers

import (
	"database/sql"
	"net/http"
	"strconv"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/config"
	"altoriaplay/internal/store"
)

func GetPlatformSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		if !requireAdmin(st, uid, w) {
			return
		}
		rows, err := st.DB.Query(`SELECT key,value FROM platform_settings ORDER BY key`)
		if err != nil {
			errJSON(w, 500, "platform settings lookup failed")
			return
		}
		defer rows.Close()
		out := map[string]string{}
		for rows.Next() {
			var key, value string
			if err := rows.Scan(&key, &value); err != nil {
				errJSON(w, 500, "platform settings could not be read")
				return
			}
			out[key] = value
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "platform settings could not be read")
			return
		}
		ok(w, out)
	}
}

func SetPlatformSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		if !requireAdmin(st, uid, w) {
			return
		}
		var body map[string]string
		if err := decode(r, &body); err != nil || len(body) == 0 || len(body) > 32 {
			decodeFailure(w, err, "provide a non-empty settings object with at most 32 entries")
			return
		}
		allowed := map[string]bool{"brand_name": true, "registration_open": true, "max_games_per_user": true, "currency_name": true, "economy_enabled": true, "starting_balance": true, "min_purchase_price": true, "creator_revenue_share_pct": true}
		for key, value := range body {
			value = strings.TrimSpace(value)
			if !allowed[key] {
				errJSON(w, 400, "unsupported platform setting: "+key)
				return
			}
			if value == "" || len(value) > 256 {
				errJSON(w, 400, "setting values must contain 1-256 characters")
				return
			}
			switch key {
			case "registration_open", "economy_enabled":
				if value != "true" && value != "false" {
					errJSON(w, 400, key+" must be true or false")
					return
				}
			case "max_games_per_user", "starting_balance", "min_purchase_price", "creator_revenue_share_pct":
				n, err := strconv.ParseInt(value, 10, 64)
				if err != nil || n < 0 || (key == "max_games_per_user" && n == 0) {
					errJSON(w, 400, key+" must be a non-negative integer")
					return
				}
				if key == "creator_revenue_share_pct" && n > 100 {
					errJSON(w, 400, key+" must be between 0 and 100")
					return
				}
			}
			body[key] = value
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "settings update temporarily unavailable")
			return
		}
		defer tx.Rollback()
		for key, value := range body {
			if _, err := tx.Exec(`INSERT INTO platform_settings(key,value) VALUES(?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value`, key, value); err != nil {
				errJSON(w, 500, "could not update platform settings")
				return
			}
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "could not save platform settings")
			return
		}
		ok(w, map[string]any{"updated": len(body)})
	}
}

func ListAdmins(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		if !requireAdmin(st, uid, w) {
			return
		}
		rows, err := st.DB.Query(`SELECT id,username,display_name,created_at FROM users WHERE is_admin=1 ORDER BY id`)
		if err != nil {
			errJSON(w, 500, "admin lookup failed")
			return
		}
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, createdAt int64
			var username, displayName string
			if err := rows.Scan(&id, &username, &displayName, &createdAt); err != nil {
				errJSON(w, 500, "admin data could not be read")
				return
			}
			out = append(out, map[string]any{"user_id": id, "username": username, "display_name": displayName, "created_at": createdAt})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "admin data could not be read")
			return
		}
		ok(w, out)
	}
}

func GrantAdmin(st *store.Store, am *auth.Manager, adminCfg config.AdminConfig) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		if !requireAdmin(st, uid, w) {
			return
		}
		if !adminCfg.AllowRuntimeGrants {
			errJSON(w, 403, "runtime admin grants are disabled")
			return
		}
		target, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid user id")
			return
		}
		if !requireUserExists(st, target, w, "user not found") {
			return
		}
		if _, err := st.DB.Exec(`UPDATE users SET is_admin=1 WHERE id=?`, target); err != nil {
			errJSON(w, 500, "could not grant admin access")
			return
		}
		ok(w, map[string]any{"granted": true, "user_id": target})
	}
}

func RevokeAdmin(st *store.Store, am *auth.Manager, adminCfg config.AdminConfig) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		if !requireAdmin(st, uid, w) {
			return
		}
		if !adminCfg.AllowRuntimeGrants {
			errJSON(w, 403, "runtime admin grants are disabled")
			return
		}
		target, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid user id")
			return
		}
		if target == uid {
			errJSON(w, 400, "you cannot revoke your own admin status")
			return
		}
		var username string
		if err := st.DB.QueryRow(`SELECT username FROM users WHERE id=?`, target).Scan(&username); err == sql.ErrNoRows {
			errJSON(w, 404, "user not found")
			return
		} else if err != nil {
			errJSON(w, 500, "user lookup failed")
			return
		}
		if adminCfg.IsUserIDProtected(target) || adminCfg.IsUsernameProtected(username) {
			errJSON(w, 403, "this user is admin by config and cannot be revoked")
			return
		}
		res, err := st.DB.Exec(`UPDATE users SET is_admin=0 WHERE id=?`, target)
		if err != nil {
			errJSON(w, 500, "could not revoke admin access")
			return
		}
		n, err := res.RowsAffected()
		if err != nil {
			errJSON(w, 500, "could not verify admin access update")
			return
		}
		ok(w, map[string]any{"revoked": true, "user_id": target, "was_admin": n == 1})
	}
}

// SetAccountRestriction changes a platform account's eligibility for social features.
func SetAccountRestriction(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		if !requireAdmin(st, uid, w) {
			return
		}
		targetID, err := pathInt(r, "id")
		if err != nil || targetID <= 0 {
			errJSON(w, 400, "invalid user id")
			return
		}
		var body struct {
			Status string `json:"status"`
			Reason string `json:"reason"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid restriction body")
			return
		}
		body.Status = strings.ToLower(strings.TrimSpace(body.Status))
		body.Reason = strings.TrimSpace(body.Reason)
		if body.Status != "active" && body.Status != "suspended" && body.Status != "banned" {
			errJSON(w, 400, "status must be active, suspended, or banned")
			return
		}
		if len(body.Reason) > 500 {
			errJSON(w, 400, "reason must be 500 characters or fewer")
			return
		}
		if !requireUserExists(st, targetID, w, "user not found") {
			return
		}
		if _, err := st.DB.Exec(`INSERT INTO account_restrictions(user_id,status,reason,updated_at) VALUES(?,?,?,?) ON CONFLICT(user_id) DO UPDATE SET status=excluded.status,reason=excluded.reason,updated_at=excluded.updated_at`, targetID, body.Status, body.Reason, time.Now().Unix()); err != nil {
			errJSON(w, 500, "could not update account restriction")
			return
		}
		ok(w, map[string]any{"user_id": targetID, "status": body.Status})
	}
}

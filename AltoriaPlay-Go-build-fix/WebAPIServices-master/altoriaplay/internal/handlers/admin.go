package handlers

import (
	"net/http"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/config"
	"altoriaplay/internal/store"
)

func GetPlatformSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		if !isAdmin(st, uid) {
			errJSON(w, 403, "admin only")
			return
		}
		rows, _ := st.DB.Query(`SELECT key,value FROM platform_settings`)
		defer rows.Close()
		out := map[string]string{}
		for rows.Next() {
			var k, v string
			_ = rows.Scan(&k, &v)
			out[k] = v
		}
		ok(w, out)
	}
}

func SetPlatformSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		if !isAdmin(st, uid) {
			errJSON(w, 403, "admin only")
			return
		}
		var body map[string]string
		if err := decode(r, &body); err != nil {
			errJSON(w, 400, "invalid JSON body")
			return
		}
		tx, _ := st.DB.Begin()
		defer tx.Rollback()
		for k, v := range body {
			_, _ = tx.Exec(`INSERT INTO platform_settings(key,value) VALUES(?,?)
			                ON CONFLICT(key) DO UPDATE SET value=excluded.value`, k, v)
		}
		_ = tx.Commit()
		ok(w, map[string]any{"updated": len(body)})
	}
}

// ListAdmins returns every user with is_admin=1.
func ListAdmins(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		if !isAdmin(st, uid) {
			errJSON(w, 403, "admin only")
			return
		}
		rows, err := st.DB.Query(
			`SELECT id,username,display_name,created_at FROM users WHERE is_admin=1 ORDER BY id`)
		if err != nil {
			errJSON(w, 500, "admin lookup failed")
			return
		}
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, at int64
			var un, dn string
			_ = rows.Scan(&id, &un, &dn, &at)
			out = append(out, map[string]any{
				"user_id": id, "username": un, "display_name": dn, "created_at": at,
			})
		}
		ok(w, out)
	}
}

// GrantAdmin promotes a user to admin. Refused if allow_runtime_grants is false.
func GrantAdmin(st *store.Store, am *auth.Manager, adminCfg config.AdminConfig) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		if !isAdmin(st, uid) {
			errJSON(w, 403, "admin only")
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
		if !userExists(st, target) {
			errJSON(w, 404, "user not found")
			return
		}
		_, _ = st.DB.Exec(`UPDATE users SET is_admin=1 WHERE id=?`, target)
		ok(w, map[string]any{"granted": true, "user_id": target})
	}
}

// RevokeAdmin demotes a user, unless they are protected by config
// (in admin.usernames or admin.user_ids) or trying to revoke themselves.
func RevokeAdmin(st *store.Store, am *auth.Manager, adminCfg config.AdminConfig) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		if !isAdmin(st, uid) {
			errJSON(w, 403, "admin only")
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
		protected := adminCfg.IsUserIDProtected(target)
		if !protected {
			var un string
			if err := st.DB.QueryRow(`SELECT username FROM users WHERE id=?`, target).Scan(&un); err == nil {
				protected = adminCfg.IsUsernameProtected(un)
			}
		}
		if protected {
			errJSON(w, 403, "this user is admin by config and cannot be revoked")
			return
		}
		if !userExists(st, target) {
			errJSON(w, 404, "user not found")
			return
		}
		_, _ = st.DB.Exec(`UPDATE users SET is_admin=0 WHERE id=?`, target)
		ok(w, map[string]any{"revoked": true, "user_id": target})
	}
}

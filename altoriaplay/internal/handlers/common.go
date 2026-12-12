package handlers

import (
	"encoding/json"
	"errors"
	"net/http"
	"strconv"
	"strings"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func writeJSON(w http.ResponseWriter, status int, v any) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(v)
}

func errJSON(w http.ResponseWriter, status int, msg string) {
	writeJSON(w, status, map[string]any{"error": msg})
}

func ok(w http.ResponseWriter, v any) { writeJSON(w, 200, map[string]any{"ok": true, "data": v}) }

func bearer(r *http.Request) string {
	h := r.Header.Get("Authorization")
	if strings.HasPrefix(h, "Bearer ") {
		return strings.TrimPrefix(h, "Bearer ")
	}
	return ""
}

func requireAuth(st *store.Store, am *auth.Manager, w http.ResponseWriter, r *http.Request) (int64, bool) {
	uid, err := am.Resolve(st, bearer(r))
	if err != nil {
		errJSON(w, http.StatusUnauthorized, "authentication required")
		return 0, false
	}
	return uid, true
}

func pathInt(r *http.Request, name string) (int64, error) {
	s := r.PathValue(name)
	if s == "" {
		return 0, errors.New("missing path param")
	}
	return strconv.ParseInt(s, 10, 64)
}

func decode(r *http.Request, v any) error { return json.NewDecoder(r.Body).Decode(v) }

func itoa(n int64) string {
	if n == 0 {
		return "0"
	}
	neg := n < 0
	if neg {
		n = -n
	}
	b := [20]byte{}
	i := len(b)
	for n > 0 {
		i--
		b[i] = byte('0' + n%10)
		n /= 10
	}
	if neg {
		i--
		b[i] = '-'
	}
	return string(b[i:])
}

func isAdmin(st *store.Store, uid int64) bool {
	var a int
	return st.DB.QueryRow(`SELECT is_admin FROM users WHERE id=?`, uid).Scan(&a) == nil && a == 1
}

func userExists(st *store.Store, id int64) bool {
	var x int
	return st.DB.QueryRow(`SELECT 1 FROM users WHERE id=?`, id).Scan(&x) == nil
}

func areFriends(st *store.Store, a, b int64) bool {
	var x int
	return st.DB.QueryRow(`SELECT 1 FROM friends WHERE user_id=? AND friend_id=?`, a, b).Scan(&x) == nil
}

func inChat(st *store.Store, cid, uid int64) bool {
	var x int
	return st.DB.QueryRow(`SELECT 1 FROM chat_members WHERE chat_id=? AND user_id=?`, cid, uid).Scan(&x) == nil
}

func scanUser(st *store.Store, uid int64) (store.User, error) {
	var u store.User
	err := st.DB.QueryRow(
		`SELECT id,username,email,display_name,bio,avatar_url,presence,is_admin,created_at
		 FROM users WHERE id=?`, uid,
	).Scan(&u.ID, &u.Username, &u.Email, &u.DisplayName, &u.Bio, &u.AvatarURL, &u.Presence, &u.IsAdmin, &u.CreatedAt)
	return u, err
}

package handlers

import (
	"database/sql"
	"encoding/json"
	"errors"
	"io"
	"net/http"
	"strconv"
	"strings"
	"unicode"
	"unicode/utf8"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func writeJSON(w http.ResponseWriter, status int, v any) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.Header().Set("X-Content-Type-Options", "nosniff")
	w.WriteHeader(status)
	if err := json.NewEncoder(w).Encode(v); err != nil {
		// The client may have disconnected after headers were sent. There is no
		// useful response left to write, but do not panic the HTTP handler.
		return
	}
}

func capitalizeMessage(msg string) string {
	msg = strings.TrimSpace(msg)
	if msg == "" {
		return msg
	}
	r, size := utf8.DecodeRuneInString(msg)
	return string(unicode.ToUpper(r)) + msg[size:]
}

func errJSON(w http.ResponseWriter, status int, msg string) {
	msg = capitalizeMessage(msg)
	writeJSON(w, status, map[string]any{"error": msg})
}

func ok(w http.ResponseWriter, v any) {
	writeJSON(w, http.StatusOK, map[string]any{"ok": true, "data": v})
}

func bearer(r *http.Request) string {
	const prefix = "Bearer "
	h := strings.TrimSpace(r.Header.Get("Authorization"))
	if len(h) >= len(prefix) && strings.EqualFold(h[:len(prefix)], prefix) {
		return strings.TrimSpace(h[len(prefix):])
	}
	return ""
}

func requireAuth(st *store.Store, am *auth.Manager, w http.ResponseWriter, r *http.Request) (int64, bool) {
	if st == nil || am == nil || st.DB == nil {
		errJSON(w, http.StatusServiceUnavailable, "authentication service unavailable")
		return 0, false
	}
	token := bearer(r)
	if token == "" {
		errJSON(w, http.StatusUnauthorized, "authentication required")
		return 0, false
	}
	uid, err := am.Resolve(st, token)
	if errors.Is(err, sql.ErrNoRows) {
		errJSON(w, http.StatusUnauthorized, "authentication required")
		return 0, false
	}
	if err != nil {
		errJSON(w, http.StatusServiceUnavailable, "authentication service temporarily unavailable")
		return 0, false
	}
	return uid, true
}

func pathInt(r *http.Request, name string) (int64, error) {
	s := r.PathValue(name)
	if s == "" {
		return 0, errors.New("missing path param")
	}
	id, err := strconv.ParseInt(s, 10, 64)
	if err != nil || id <= 0 {
		return 0, errors.New("path param must be a positive integer")
	}
	return id, nil
}

// decode accepts exactly one JSON value. The server applies a request-body
// limit before handlers run; this helper also rejects trailing garbage and
// multiple concatenated JSON values.
var errRequestBodyTooLarge = errors.New("request body too large")

func decode(r *http.Request, v any) error {
	if r == nil || r.Body == nil {
		return errors.New("request body is empty")
	}
	dec := json.NewDecoder(r.Body)
	if err := dec.Decode(v); err != nil {
		return normalizeDecodeError(err)
	}
	var extra any
	if err := dec.Decode(&extra); err != io.EOF {
		if err == nil {
			return errors.New("request body must contain only one JSON value")
		}
		return normalizeDecodeError(err)
	}
	return nil
}

func normalizeDecodeError(err error) error {
	var tooLarge *http.MaxBytesError
	if errors.As(err, &tooLarge) {
		return errRequestBodyTooLarge
	}
	return err
}

// decodeFailure maps MaxBytesReader errors to HTTP 413 instead of reporting
// oversized uploads as malformed JSON. Pass nil for validation failures.
func decodeFailure(w http.ResponseWriter, err error, message string) {
	if errors.Is(err, errRequestBodyTooLarge) {
		errJSON(w, http.StatusRequestEntityTooLarge, "request body exceeds the configured size limit")
		return
	}
	errJSON(w, http.StatusBadRequest, message)
}

func isAdmin(st *store.Store, uid int64) (bool, error) {
	if st == nil || st.DB == nil || uid <= 0 {
		return false, errors.New("store is not initialized")
	}
	var admin int
	err := st.DB.QueryRow(`SELECT is_admin FROM users WHERE id=?`, uid).Scan(&admin)
	if errors.Is(err, sql.ErrNoRows) {
		return false, nil
	}
	if err != nil {
		return false, err
	}
	return admin == 1, nil
}

func userExists(st *store.Store, id int64) (bool, error) {
	if st == nil || st.DB == nil || id <= 0 {
		return false, errors.New("store is not initialized or user id is invalid")
	}
	var one int
	err := st.DB.QueryRow(`SELECT 1 FROM users WHERE id=?`, id).Scan(&one)
	if errors.Is(err, sql.ErrNoRows) {
		return false, nil
	}
	return err == nil, err
}

func areFriends(st *store.Store, a, b int64) (bool, error) {
	if st == nil || st.DB == nil || a <= 0 || b <= 0 || a == b {
		return false, errors.New("store is not initialized or user ids are invalid")
	}
	var one int
	err := st.DB.QueryRow(`SELECT 1 FROM friends WHERE user_id=? AND friend_id=?`, a, b).Scan(&one)
	if errors.Is(err, sql.ErrNoRows) {
		return false, nil
	}
	return err == nil, err
}

func inChat(st *store.Store, cid, uid int64) (bool, error) {
	if st == nil || st.DB == nil || cid <= 0 || uid <= 0 {
		return false, errors.New("store is not initialized or chat/user id is invalid")
	}
	var one int
	err := st.DB.QueryRow(`SELECT 1 FROM chat_members WHERE chat_id=? AND user_id=?`, cid, uid).Scan(&one)
	if errors.Is(err, sql.ErrNoRows) {
		return false, nil
	}
	return err == nil, err
}

func scanUser(st *store.Store, uid int64) (store.User, error) {
	var u store.User
	if st == nil || st.DB == nil {
		return u, errors.New("store is not initialized")
	}
	// Some existing databases have NULL in optional profile columns (especially
	// display_name, which was nullable in earlier schemas). Normalize those
	// values here so one NULL does not make every public profile lookup fail.
	err := st.DB.QueryRow(
		`SELECT id,username,email,
		        COALESCE(display_name,''),COALESCE(bio,''),COALESCE(avatar_url,''),
		        COALESCE(profile_banner_url,''),COALESCE(website,''),
		        presence,is_admin,created_at
		 FROM users WHERE id=?`, uid,
	).Scan(&u.ID, &u.Username, &u.Email, &u.DisplayName, &u.Bio, &u.AvatarURL, &u.ProfileBannerURL, &u.Website, &u.Presence, &u.IsAdmin, &u.CreatedAt)
	return u, err
}

func economyEnabled(st *store.Store) (bool, error) {
	if st == nil || st.DB == nil {
		return false, errors.New("store is not initialized")
	}
	var value string
	err := st.DB.QueryRow(`SELECT value FROM platform_settings WHERE key='economy_enabled'`).Scan(&value)
	if errors.Is(err, sql.ErrNoRows) {
		return true, nil
	}
	if err != nil {
		return false, err
	}
	switch strings.ToLower(strings.TrimSpace(value)) {
	case "true":
		return true, nil
	case "false":
		return false, nil
	default:
		return false, errors.New("economy_enabled setting is invalid")
	}
}

func requireAdmin(st *store.Store, uid int64, w http.ResponseWriter) bool {
	admin, err := isAdmin(st, uid)
	if err != nil {
		errJSON(w, http.StatusInternalServerError, "permission check failed")
		return false
	}
	if !admin {
		errJSON(w, http.StatusForbidden, "admin only")
		return false
	}
	return true
}

func requireUserExists(st *store.Store, id int64, w http.ResponseWriter, message string) bool {
	exists, err := userExists(st, id)
	if err != nil {
		errJSON(w, http.StatusInternalServerError, "user lookup failed")
		return false
	}
	if !exists {
		errJSON(w, http.StatusNotFound, message)
		return false
	}
	return true
}

func requireFriends(st *store.Store, a, b int64, w http.ResponseWriter, message string) bool {
	friends, err := areFriends(st, a, b)
	if err != nil {
		errJSON(w, http.StatusInternalServerError, "friendship lookup failed")
		return false
	}
	if !friends {
		errJSON(w, http.StatusForbidden, message)
		return false
	}
	return true
}

func requireChatMember(st *store.Store, chatID, uid int64, w http.ResponseWriter) bool {
	member, err := inChat(st, chatID, uid)
	if err != nil {
		errJSON(w, http.StatusInternalServerError, "chat membership lookup failed")
		return false
	}
	if !member {
		errJSON(w, http.StatusForbidden, "not a member of this chat")
		return false
	}
	return true
}

// publicUser intentionally omits private account fields (email and admin flag).
func publicUser(u store.User) map[string]any {
	return map[string]any{
		"id": u.ID, "username": u.Username, "display_name": u.DisplayName,
		"bio": u.Bio, "avatar_url": u.AvatarURL, "profile_banner_url": u.ProfileBannerURL,
		"website": u.Website, "presence": u.Presence, "created_at": u.CreatedAt,
	}
}

// itoa formats an int64 without introducing a third-party dependency.
func itoa(n int64) string { return strconv.FormatInt(n, 10) }

package handlers

import (
	"database/sql"
	"errors"
	"net/http"
	"net/mail"
	"strconv"
	"strings"
	"time"

	"golang.org/x/crypto/bcrypt"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/config"
	"altoriaplay/internal/store"
)

type creds struct {
	Username string `json:"username"`
	Email    string `json:"email"`
	Password string `json:"password"`
}

func Register(st *store.Store, am *auth.Manager, bcryptCost, startingBalance int64, adminCfg config.AdminConfig, presenceCodes map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var c creds
		if err := decode(r, &c); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		c.Username = strings.TrimSpace(c.Username)
		c.Email = strings.ToLower(strings.TrimSpace(c.Email))
		if !validUsername(c.Username) || len(c.Password) < 8 || len(c.Password) > 72 || !validEmail(c.Email) {
			errJSON(w, http.StatusBadRequest, "username must be 3-32 letters, numbers or underscores; password must be 8-72 bytes; valid email required")
			return
		}
		registrationBalance := startingBalance
		if registrationBalance < 0 {
			errJSON(w, http.StatusInternalServerError, "registration configuration is invalid")
			return
		}
		var registrationOpen string
		err := st.DB.QueryRow(`SELECT value FROM platform_settings WHERE key='registration_open'`).Scan(&registrationOpen)
		if err != nil && err != sql.ErrNoRows {
			errJSON(w, http.StatusServiceUnavailable, "registration settings unavailable")
			return
		}
		if registrationOpen == "false" {
			errJSON(w, http.StatusForbidden, "registration is currently closed")
			return
		}
		var configuredStartingBalance string
		if err := st.DB.QueryRow(`SELECT value FROM platform_settings WHERE key='starting_balance'`).Scan(&configuredStartingBalance); err == nil {
			configured, parseErr := strconv.ParseInt(configuredStartingBalance, 10, 64)
			if parseErr != nil || configured < 0 {
				errJSON(w, 500, "starting balance setting is invalid")
				return
			}
			registrationBalance = configured
		} else if err != sql.ErrNoRows {
			errJSON(w, 503, "registration settings unavailable")
			return
		}
		cost := int(bcryptCost)
		if cost < bcrypt.MinCost || cost > bcrypt.MaxCost {
			cost = bcrypt.DefaultCost
		}
		hash, err := bcrypt.GenerateFromPassword([]byte(c.Password), cost)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "could not secure password")
			return
		}

		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 500, "registration temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var existing int64
		if err := tx.QueryRow(`SELECT COUNT(*) FROM users`).Scan(&existing); err != nil {
			errJSON(w, 500, "could not verify registration state")
			return
		}
		var duplicate int
		if err := tx.QueryRow(`SELECT 1 FROM users WHERE username=? COLLATE NOCASE OR email=? COLLATE NOCASE LIMIT 1`, c.Username, c.Email).Scan(&duplicate); err == nil {
			errJSON(w, http.StatusConflict, "username or email already exists")
			return
		} else if err != sql.ErrNoRows {
			errJSON(w, 500, "could not verify account availability")
			return
		}
		res, err := tx.Exec(`INSERT INTO users(username,email,password_hash,display_name,created_at) VALUES(?,?,?,?,?)`,
			c.Username, c.Email, string(hash), c.Username, time.Now().Unix())
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "could not create account")
			return
		}
		uid, err := res.LastInsertId()
		if err != nil || uid <= 0 {
			errJSON(w, 500, "could not create account")
			return
		}
		if _, err := tx.Exec(`INSERT INTO wallets(user_id,bricks) VALUES(?,?)`, uid, registrationBalance); err != nil {
			errJSON(w, 500, "could not initialize account wallet")
			return
		}
		promote := adminCfg.IsUsernameProtected(c.Username) || adminCfg.IsUserIDProtected(uid) || (adminCfg.BootstrapFirstUserAsAdmin && existing == 0)
		if promote {
			if _, err := tx.Exec(`UPDATE users SET is_admin=1 WHERE id=?`, uid); err != nil {
				errJSON(w, 500, "could not initialize account permissions")
				return
			}
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "could not complete registration")
			return
		}

		token, err := am.Issue(st, uid)
		if err != nil {
			errJSON(w, 500, "account created but session could not be issued; please log in")
			return
		}
		// Registration establishes a live Online lease immediately. The client
		// adopts the returned session_id and renews it until logout/exit.
		sessionID, expiresAt, err := createOnlinePresenceSession(st, uid, token)
		if err != nil {
			_ = am.Revoke(st, token)
			errJSON(w, 500, "account created but Online presence could not be initialized")
			return
		}
		presence, err := refreshPresence(st, uid, presenceCodes)
		if err != nil {
			_, _ = st.DB.Exec(`DELETE FROM presence_sessions WHERE session_id=?`, sessionID)
			_ = am.Revoke(st, token)
			errJSON(w, 500, "account created but presence could not be initialized")
			return
		}
		ok(w, map[string]any{
			"user_id": uid, "token": token, "is_admin": promote, "presence": presence,
			"session_id": sessionID, "expires_at": expiresAt,
			"heartbeat_interval_seconds": presenceHeartbeatSeconds,
		})
	}
}

func Login(st *store.Store, am *auth.Manager, presenceCodes map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var c creds
		if err := decode(r, &c); err != nil || len(c.Password) == 0 || len(c.Password) > 72 {
			decodeFailure(w, err, "username/email and password required")
			return
		}
		identity := strings.TrimSpace(c.Username)
		if identity == "" {
			identity = strings.TrimSpace(c.Email)
		}
		if identity == "" || len(identity) > 254 {
			errJSON(w, http.StatusBadRequest, "username/email and password required")
			return
		}
		var uid int64
		var hash string
		err := st.DB.QueryRow(`SELECT id,password_hash FROM users WHERE username=? COLLATE NOCASE OR email=? COLLATE NOCASE`, identity, identity).Scan(&uid, &hash)
		if errors.Is(err, sql.ErrNoRows) {
			// Use the same response for unknown users and bad credentials.
			errJSON(w, http.StatusUnauthorized, "invalid credentials")
			return
		}
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "authentication service temporarily unavailable")
			return
		}
		if bcrypt.CompareHashAndPassword([]byte(hash), []byte(c.Password)) != nil {
			errJSON(w, http.StatusUnauthorized, "invalid credentials")
			return
		}
		token, err := am.Issue(st, uid)
		if err != nil {
			errJSON(w, 500, "could not create session")
			return
		}
		sessionID, expiresAt, err := createOnlinePresenceSession(st, uid, token)
		if err != nil {
			_ = am.Revoke(st, token)
			errJSON(w, 500, "session created but Online presence could not be initialized")
			return
		}
		presence, err := refreshPresence(st, uid, presenceCodes)
		if err != nil {
			_, _ = st.DB.Exec(`DELETE FROM presence_sessions WHERE session_id=?`, sessionID)
			_ = am.Revoke(st, token)
			errJSON(w, 500, "session created but presence could not be updated")
			return
		}
		ok(w, map[string]any{
			"user_id": uid, "token": token, "presence": presence,
			"session_id": sessionID, "expires_at": expiresAt,
			"heartbeat_interval_seconds": presenceHeartbeatSeconds,
		})
	}
}

func Logout(st *store.Store, am *auth.Manager, presenceCodes map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		token := bearer(r)
		if token == "" {
			errJSON(w, http.StatusUnauthorized, "authentication required")
			return
		}
		uid, _ := am.Resolve(st, token)
		// Resolve rejects expired tokens, but an explicit logout should still
		// identify and reconcile the account when its session row is present.
		// This guarantees the response contract includes a numeric presence.
		if uid <= 0 {
			_ = st.DB.QueryRow(`SELECT user_id FROM sessions WHERE token IN (?,?) LIMIT 1`, auth.TokenDigest(token), token).Scan(&uid)
		}
		if uid <= 0 {
			_ = st.DB.QueryRow(`SELECT user_id FROM presence_sessions WHERE auth_token_hash=? LIMIT 1`, auth.TokenDigest(token)).Scan(&uid)
		}
		if err := am.Revoke(st, token); err != nil {
			errJSON(w, 500, "could not end session")
			return
		}
		if uid > 0 {
			// A logout ends activity started by this exact bearer session only.
			// Sessions on another device remain active.
			if _, err := st.DB.Exec(`DELETE FROM presence_sessions WHERE user_id=? AND auth_token_hash=?`, uid, auth.TokenDigest(token)); err != nil {
				errJSON(w, 500, "session ended but activity sessions could not be cleared")
				return
			}
			presence, err := refreshPresence(st, uid, presenceCodes)
			if err != nil {
				errJSON(w, 500, "session ended but presence could not be updated")
				return
			}
			ok(w, map[string]any{"logged_out": true, "presence": presence})
			return
		}
		// The token may already have expired and its account row may have been
		// cleaned up. In that case no valid lease can be renewed; report Offline.
		ok(w, map[string]any{"logged_out": true, "presence": 0})
	}
}

func Me(st *store.Store, am *auth.Manager, presenceCodes ...map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		if len(presenceCodes) > 0 {
			if _, err := refreshPresence(st, uid, presenceCodes[0]); err != nil {
				errJSON(w, http.StatusInternalServerError, "could not refresh current user presence")
				return
			}
		}
		u, err := scanUser(st, uid)
		if err != nil {
			errJSON(w, 500, "could not load user")
			return
		}
		ok(w, u)
	}
}

func validUsername(s string) bool {
	if len(s) < 3 || len(s) > 32 {
		return false
	}
	// SQLite's built-in NOCASE collation is ASCII-only; restrict usernames
	// to the same alphabet so case-insensitive duplicate checks are reliable.
	for i := 0; i < len(s); i++ {
		c := s[i]
		if !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') {
			return false
		}
	}
	return true
}

func validEmail(s string) bool {
	if len(s) < 3 || len(s) > 254 {
		return false
	}
	addr, err := mail.ParseAddress(s)
	return err == nil && strings.EqualFold(addr.Address, s)
}

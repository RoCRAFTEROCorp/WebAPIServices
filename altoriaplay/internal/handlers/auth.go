package handlers

import (
	"database/sql"
	"net/http"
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

func Register(st *store.Store, am *auth.Manager, bcryptCost, startingBalance int64, adminCfg config.AdminConfig) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var c creds
		if err := decode(r, &c); err != nil {
			errJSON(w, 400, "invalid JSON body")
			return
		}
		c.Username = strings.TrimSpace(c.Username)
		if len(c.Username) < 3 || len(c.Password) < 6 || !strings.Contains(c.Email, "@") {
			errJSON(w, 400, "username>=3, password>=6, valid email required")
			return
		}
		var open string
		_ = st.DB.QueryRow(`SELECT value FROM platform_settings WHERE key='registration_open'`).Scan(&open)
		if open == "false" {
			errJSON(w, 403, "registration is currently closed")
			return
		}
		cost := int(bcryptCost)
		if cost < bcrypt.MinCost || cost > bcrypt.MaxCost {
			cost = bcrypt.DefaultCost
		}
		hash, hashErr := bcrypt.GenerateFromPassword([]byte(c.Password), cost)
		if hashErr != nil {
			errJSON(w, 500, "could not secure password")
			return
		}
		res, err := st.DB.Exec(
			`INSERT INTO users(username,email,password_hash,display_name,created_at) VALUES(?,?,?,?,?)`,
			c.Username, c.Email, string(hash), c.Username, time.Now().Unix())
		if err != nil {
			errJSON(w, 409, "username or email already exists")
			return
		}
		uid, _ := res.LastInsertId()
		_, _ = st.DB.Exec(`INSERT INTO wallets(user_id,bricks) VALUES(?,?)`, uid, startingBalance)
		promote := adminCfg.IsUsernameProtected(c.Username) || adminCfg.IsUserIDProtected(uid)
		if !promote && adminCfg.BootstrapFirstUserAsAdmin {
			if count, countErr := st.CountUsers(); countErr == nil && count == 1 {
				promote = true
			}
		}
		if promote {
			_, _ = st.DB.Exec(`UPDATE users SET is_admin=1 WHERE id=?`, uid)
		}
		tok, issueErr := am.Issue(st, uid)
		if issueErr != nil {
			errJSON(w, 500, "could not create session")
			return
		}
		ok(w, map[string]any{"user_id": uid, "token": tok, "is_admin": promote})
	}
}

func Login(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var c creds
		if err := decode(r, &c); err != nil {
			errJSON(w, 400, "invalid JSON body")
			return
		}
		var uid int64
		var hash string
		err := st.DB.QueryRow(`SELECT id,password_hash FROM users WHERE username=? OR email=?`, c.Username, c.Username).Scan(&uid, &hash)
		if err == sql.ErrNoRows {
			errJSON(w, 401, "invalid credentials")
			return
		}
		if err != nil || bcrypt.CompareHashAndPassword([]byte(hash), []byte(c.Password)) != nil {
			errJSON(w, 401, "invalid credentials")
			return
		}
		tok, _ := am.Issue(st, uid)
		ok(w, map[string]any{"user_id": uid, "token": tok})
	}
}

func Logout(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		_ = am.Revoke(st, bearer(r))
		ok(w, map[string]any{"logged_out": true})
	}
}

func Me(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		u, err := scanUser(st, uid)
		if err != nil {
			errJSON(w, 500, "could not load user")
			return
		}
		ok(w, u)
	}
}

package handlers

import (
	"database/sql"
	"net/http"
	"strings"
	"time"

	"golang.org/x/crypto/bcrypt"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

type creds struct {
	Username string `json:"username"`
	Email    string `json:"email"`
	Password string `json:"password"`
}

func Register(st *store.Store, am *auth.Manager, bcryptCost, startingBalance int64) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var c creds
		if err := decode(r, &c); err != nil { errJSON(w, 400, "invalid JSON body"); return }
		c.Username = strings.TrimSpace(c.Username)
		if len(c.Username) < 3 || len(c.Password) < 6 || !strings.Contains(c.Email, "@") {
			errJSON(w, 400, "username>=3, password>=6, valid email required"); return
		}
		var open string
		_ = st.DB.QueryRow(`SELECT value FROM platform_settings WHERE key='registration_open'`).Scan(&open)
		if open == "false" { errJSON(w, 403, "registration is currently closed"); return }
		hash, _ := bcrypt.GenerateFromPassword([]byte(c.Password), int(bcryptCost))
		res, err := st.DB.Exec(
			`INSERT INTO users(username,email,password_hash,display_name,created_at) VALUES(?,?,?,?,?)`,
			c.Username, c.Email, string(hash), c.Username, time.Now().Unix())
		if err != nil { errJSON(w, 409, "username or email already exists"); return }
		uid, _ := res.LastInsertId()
		_, _ = st.DB.Exec(`INSERT INTO wallets(user_id,bricks) VALUES(?,?)`, uid, startingBalance)
		tok, _ := am.Issue(st, uid)
		ok(w, map[string]any{"user_id": uid, "token": tok})
	}
}

func Login(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var c creds
		if err := decode(r, &c); err != nil { errJSON(w, 400, "invalid JSON body"); return }
		var uid int64
		var hash string
		err := st.DB.QueryRow(`SELECT id,password_hash FROM users WHERE username=? OR email=?`, c.Username, c.Username).Scan(&uid, &hash)
		if err == sql.ErrNoRows { errJSON(w, 401, "invalid credentials"); return }
		if err != nil || bcrypt.CompareHashAndPassword([]byte(hash), []byte(c.Password)) != nil {
			errJSON(w, 401, "invalid credentials"); return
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
		if !ok2 { return }
		u, err := scanUser(st, uid)
		if err != nil { errJSON(w, 500, "could not load user"); return }
		ok(w, u)
	}
}

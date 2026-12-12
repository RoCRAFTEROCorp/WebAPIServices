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
		hash, _ := bcrypt.GenerateFromPassword([]byte(c.Password), int(bcryptCost))
		res, err := st.DB.Exec(
			`INSERT INTO users(username,email,password_hash,display_name,created_at) VALUES(?,?,?,?,?)`,
			c.Username, c.Email, string(hash), c.Username, time.Now().Unix())
		if err != nil {
			errJSON(w, 409, "username or email already exists")
			return
		}
		uid, _ := res.LastInsertId()
		_, _ = st.DB.Exec(`INSERT INTO wallets(user_id,bricks) VALUES(?,?)`, uid, startingBalance)

		// Admin bootstrap: config-protected username, or first-ever user.
		promote := adminCfg.IsUsernameProtected(c.Username)
		if !promote && adminCfg.BootstrapFirstUserAsAdmin {
			if n, _ := st.CountUsers(); n == 1 {
				promote = true
			}
		}
		if promote {
			_, _ = st.DB.Exec(`UPDATE users SET is_admin=1 WHERE id=?`, uid)
		}

		tok, _ := am.Issue(st, uid)
		ok(w, map[string]any{"user_id": uid, "token": tok, "is_admin": promote})
	}
}
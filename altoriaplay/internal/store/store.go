// AdminSyncConfig mirrors config.AdminConfig without importing the config package.
type AdminSyncConfig struct {
	Usernames     []string
	UserIDs       []int64
	SyncOnStartup bool
}

// SyncAdmins promotes every user listed in the config to admin.
// It never demotes — removing a username from config does not revoke admin
// from the existing account. Use the revoke endpoint (or SQL) for that.
func (s *Store) SyncAdmins(cfg AdminSyncConfig) error {
	if !cfg.SyncOnStartup {
		return nil
	}
	tx, err := s.DB.Begin()
	if err != nil {
		return err
	}
	defer tx.Rollback()
	for _, uname := range cfg.Usernames {
		_, _ = tx.Exec(`UPDATE users SET is_admin=1 WHERE LOWER(username)=LOWER(?)`, uname)
	}
	for _, uid := range cfg.UserIDs {
		_, _ = tx.Exec(`UPDATE users SET is_admin=1 WHERE id=?`, uid)
	}
	return tx.Commit()
}

// CountUsers returns the total number of registered accounts.
// Used for the "first user becomes admin" bootstrap check.
func (s *Store) CountUsers() (int, error) {
	var n int
	err := s.DB.QueryRow(`SELECT COUNT(*) FROM users`).Scan(&n)
	return n, err
}

// IsProtectedAdmin reports whether the user is admin by config
// (and therefore cannot be demoted through the API).
func (s *Store) IsProtectedAdmin(cfg AdminSyncConfig, userID int64) bool {
	for _, x := range cfg.UserIDs {
		if x == userID {
			return true
		}
	}
	if len(cfg.Usernames) == 0 {
		return false
	}
	var un string
	if err := s.DB.QueryRow(`SELECT username FROM users WHERE id=?`, userID).Scan(&un); err != nil {
		return false
	}
	for _, u := range cfg.Usernames {
		if strings.EqualFold(u, un) {
			return true
		}
	}
	return false
}
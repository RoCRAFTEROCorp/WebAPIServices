package auth

import (
	"crypto/rand"
	"encoding/hex"
	"errors"
	"time"

	"altoriaplay/internal/store"
)

type Manager struct{ ttl time.Duration }

// New creates the opaque database-backed session manager. Session tokens are
// generated with crypto/rand and persisted in the database, so this manager
// does not require a global token-signing secret.
func New(ttl time.Duration) *Manager {
	if ttl <= 0 {
		ttl = 24 * time.Hour
	}
	return &Manager{ttl: ttl}
}
func (m *Manager) Issue(st *store.Store, uid int64) (string, error) {
	b := make([]byte, 32)
	if _, err := rand.Read(b); err != nil {
		return "", err
	}
	token := hex.EncodeToString(b)
	_, err := st.DB.Exec("INSERT INTO sessions(token,user_id,expires_at) VALUES(?,?,?)", token, uid, time.Now().Add(m.ttl).Unix())
	return token, err
}
func (m *Manager) Resolve(st *store.Store, token string) (int64, error) {
	if token == "" {
		return 0, errors.New("missing token")
	}
	var uid int64
	err := st.DB.QueryRow("SELECT user_id FROM sessions WHERE token=? AND expires_at>?", token, time.Now().Unix()).Scan(&uid)
	return uid, err
}
func (m *Manager) Revoke(st *store.Store, token string) error {
	_, err := st.DB.Exec("DELETE FROM sessions WHERE token=?", token)
	return err
}

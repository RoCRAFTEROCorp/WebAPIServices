package auth

import (
	"crypto/rand"
	"database/sql"
	"encoding/hex"
	"errors"
	"time"

	"altoriaplay/internal/store"
)

type Manager struct {
	secret string
	ttl    time.Duration
}

func New(secret string, ttl time.Duration) *Manager { return &Manager{secret, ttl} }

func (m *Manager) Issue(st *store.Store, userID int64) (string, error) {
	b := make([]byte, 32)
	if _, err := rand.Read(b); err != nil { return "", err }
	tok := hex.EncodeToString(b)
	_, err := st.DB.Exec(`INSERT INTO tokens(token,user_id,expires_at) VALUES(?,?,?)`,
		tok, userID, time.Now().Add(m.ttl).Unix())
	return tok, err
}

func (m *Manager) Resolve(st *store.Store, tok string) (int64, error) {
	var uid, exp int64
	err := st.DB.QueryRow(`SELECT user_id,expires_at FROM tokens WHERE token=?`, tok).Scan(&uid, &exp)
	if err == sql.ErrNoRows { return 0, errors.New("invalid token") }
	if err != nil { return 0, err }
	if time.Now().Unix() > exp {
		_, _ = st.DB.Exec(`DELETE FROM tokens WHERE token=?`, tok)
		return 0, errors.New("token expired")
	}
	return uid, nil
}

func (m *Manager) Revoke(st *store.Store, tok string) error {
	_, err := st.DB.Exec(`DELETE FROM tokens WHERE token=?`, tok)
	return err
}

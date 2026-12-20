package auth

import (
	"crypto/rand"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"time"

	"altoriaplay/internal/store"
)

type Manager struct{ ttl time.Duration }

// New creates an opaque database-backed session manager. Tokens are random
// 256-bit values; only their SHA-256 hashes are persisted in SQLite.
func New(ttl time.Duration) *Manager {
	if ttl <= 0 {
		ttl = 24 * time.Hour
	}
	return &Manager{ttl: ttl}
}

// TokenDigest returns the stable, one-way identifier used to associate activity
// sessions with an authenticated bearer session without persisting the bearer token.
func TokenDigest(token string) string {
	sum := sha256.Sum256([]byte(token))
	return hex.EncodeToString(sum[:])
}

func (m *Manager) Issue(st *store.Store, uid int64) (string, error) {
	if m == nil || st == nil || st.DB == nil || uid <= 0 {
		return "", errors.New("invalid session manager, store, or user id")
	}
	b := make([]byte, 32)
	if _, err := rand.Read(b); err != nil {
		return "", fmt.Errorf("generate session token: %w", err)
	}
	token := hex.EncodeToString(b)
	now := time.Now()
	if _, err := st.DB.Exec(`DELETE FROM sessions WHERE expires_at<=?`, now.Unix()); err != nil {
		return "", fmt.Errorf("clean expired sessions: %w", err)
	}
	_, err := st.DB.Exec(`INSERT INTO sessions(token,user_id,expires_at) VALUES(?,?,?)`, TokenDigest(token), uid, now.Add(m.ttl).Unix())
	if err != nil {
		return "", fmt.Errorf("persist session: %w", err)
	}
	return token, nil
}

func (m *Manager) Resolve(st *store.Store, token string) (int64, error) {
	if m == nil || st == nil || st.DB == nil || token == "" {
		return 0, errors.New("missing or invalid session")
	}
	digest := TokenDigest(token)
	var stored string
	var uid int64
	err := st.DB.QueryRow(`SELECT s.token,s.user_id FROM sessions s JOIN users u ON u.id=s.user_id WHERE s.token IN (?,?) AND s.expires_at>?`, digest, token, time.Now().Unix()).Scan(&stored, &uid)
	if err != nil {
		return 0, err
	}
	if uid <= 0 {
		return 0, errors.New("invalid session user")
	}
	// Migrate sessions written by older versions that stored bearer tokens in
	// plaintext. This preserves existing logins while moving them to hash-only
	// storage after the first successful authenticated request.
	if stored == token {
		if _, err := st.DB.Exec(`UPDATE sessions SET token=? WHERE token=?`, digest, token); err != nil {
			return 0, fmt.Errorf("migrate legacy session: %w", err)
		}
	}
	return uid, nil
}

func (m *Manager) Revoke(st *store.Store, token string) error {
	if st == nil || st.DB == nil {
		return errors.New("store is not initialized")
	}
	if token == "" {
		return errors.New("missing session token")
	}
	_, err := st.DB.Exec(`DELETE FROM sessions WHERE token IN (?,?)`, TokenDigest(token), token)
	return err
}

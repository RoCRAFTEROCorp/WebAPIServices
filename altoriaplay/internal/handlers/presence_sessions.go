package handlers

import (
	"context"
	"crypto/rand"
	"database/sql"
	"encoding/hex"
	"errors"
	"net/http"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

const (
	presenceSessionTTL       = 60 * time.Second
	presenceHeartbeatSeconds = 15
	presenceJanitorInterval  = 15 * time.Second
)

// validPresenceStatus reports whether status is one of the values enabled by
// the active presence-code configuration. A nil or empty allow-list rejects
// every value.
func validPresenceStatus(status int, allowed map[int]struct{}) bool {
	_, ok := allowed[status]
	return ok
}

// refreshPresence derives public presence from live client/activity leases.
// A valid auth token alone is not enough to keep someone Online: every client
// must renew its online lease. This makes an abruptly closed client go Offline
// after the short lease expires, even while its auth token remains valid.
// Studio has priority over Game, then Online. The CASE expression performs
// derivation and update in one statement to avoid stale concurrent overwrites.
func presenceStateUpdateSQL(whereClause string) string {
	return `UPDATE users SET presence = CASE
		WHEN EXISTS (
			SELECT 1 FROM presence_sessions ps
			JOIN sessions s ON s.token=ps.auth_token_hash AND s.user_id=ps.user_id
			WHERE ps.user_id=users.id AND ps.session_type='studio'
				AND ps.expires_at>? AND s.expires_at>?
		) THEN ?
		WHEN EXISTS (
			SELECT 1 FROM presence_sessions ps
			JOIN sessions s ON s.token=ps.auth_token_hash AND s.user_id=ps.user_id
			WHERE ps.user_id=users.id AND ps.session_type='game'
				AND ps.expires_at>? AND s.expires_at>?
		) THEN ?
		WHEN EXISTS (
			SELECT 1 FROM presence_sessions ps
			JOIN sessions s ON s.token=ps.auth_token_hash AND s.user_id=ps.user_id
			WHERE ps.user_id=users.id AND ps.session_type='online'
				AND ps.expires_at>? AND s.expires_at>?
		) THEN ?
		ELSE 0
	END ` + whereClause
}

func presenceUpdateArgs(now int64, codes map[string]int) []any {
	return []any{
		now, now, codes["in_studio"],
		now, now, codes["in_game"],
		now, now, codes["online"],
	}
}

func refreshPresence(st *store.Store, userID int64, codes map[string]int) (int, error) {
	if st == nil || st.DB == nil || userID <= 0 {
		return 0, errors.New("presence store or user id is invalid")
	}
	now := time.Now().Unix()
	args := append(presenceUpdateArgs(now, codes), userID)
	if _, err := st.DB.Exec(presenceStateUpdateSQL("WHERE id=?"), args...); err != nil {
		return 0, err
	}
	var status int
	if err := st.DB.QueryRow(`SELECT presence FROM users WHERE id=?`, userID).Scan(&status); err != nil {
		return 0, err
	}
	return status, nil
}

// refreshAllPresence reconciles the materialized public presence field before
// returning a global presence snapshot. It prevents an expired lease or a
// recently revoked token from remaining visible until the background janitor's
// next tick. The CASE expression uses the same precedence as refreshPresence.
func refreshAllPresence(st *store.Store, codes map[string]int) error {
	if st == nil || st.DB == nil {
		return errors.New("presence store is invalid")
	}
	now := time.Now().Unix()
	_, err := st.DB.Exec(presenceStateUpdateSQL(""), presenceUpdateArgs(now, codes)...)
	return err
}

// refreshPresenceForUsers reconciles a bounded set of users in one SQL update.
// This is used by friend lists and profile friend collections so those
// endpoints never return a stale materialized presence value.
func refreshPresenceForUsers(st *store.Store, userIDs []int64, codes map[string]int) error {
	if st == nil || st.DB == nil {
		return errors.New("presence store is invalid")
	}
	if len(userIDs) == 0 {
		return nil
	}
	// Keep each update below common SQLite parameter limits even when a user
	// has a large friend list.
	const batchSize = 400
	for start := 0; start < len(userIDs); start += batchSize {
		end := start + batchSize
		if end > len(userIDs) {
			end = len(userIDs)
		}
		batch := userIDs[start:end]
		placeholders := make([]string, len(batch))
		args := presenceUpdateArgs(time.Now().Unix(), codes)
		for i, userID := range batch {
			if userID <= 0 {
				return errors.New("presence user id is invalid")
			}
			placeholders[i] = "?"
			args = append(args, userID)
		}
		where := "WHERE id IN (" + strings.Join(placeholders, ",") + ")"
		if _, err := st.DB.Exec(presenceStateUpdateSQL(where), args...); err != nil {
			return err
		}
	}
	return nil
}

func newPresenceSessionID() (string, error) {
	b := make([]byte, 32)
	if _, err := rand.Read(b); err != nil {
		return "", err
	}
	return hex.EncodeToString(b), nil
}

// createOnlinePresenceSession gives a newly authenticated client a lease that
// can be renewed through the ordinary presence heartbeat endpoint.
func createOnlinePresenceSession(st *store.Store, userID int64, token string) (string, int64, error) {
	if st == nil || st.DB == nil || userID <= 0 || token == "" {
		return "", 0, errors.New("presence store, user id, or auth token is invalid")
	}
	sessionID, err := newPresenceSessionID()
	if err != nil {
		return "", 0, err
	}
	now := time.Now()
	expiresAt := now.Add(presenceSessionTTL).Unix()
	_, err = st.DB.Exec(
		`INSERT INTO presence_sessions(session_id,user_id,auth_token_hash,session_type,game_id,last_seen_at,expires_at,created_at) VALUES(?,?,?,'online',0,?,?,?)`,
		sessionID, userID, auth.TokenDigest(token), now.Unix(), expiresAt, now.Unix(),
	)
	if err != nil {
		return "", 0, err
	}
	return sessionID, expiresAt, nil
}

func startPresenceSession(st *store.Store, am *auth.Manager, codes map[string]int, sessionType string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		userID, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		gameID := int64(0)
		if sessionType == "game" {
			var err error
			gameID, err = pathInt(r, "game_id")
			if err != nil {
				errJSON(w, http.StatusBadRequest, "invalid game id")
				return
			}
			var exists int
			if err := st.DB.QueryRow(`SELECT 1 FROM games WHERE id=?`, gameID).Scan(&exists); err != nil {
				if errors.Is(err, sql.ErrNoRows) {
					errJSON(w, http.StatusNotFound, "game not found")
				} else {
					errJSON(w, http.StatusServiceUnavailable, "game lookup temporarily unavailable")
				}
				return
			}
		}

		sessionID, err := newPresenceSessionID()
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "could not create activity session")
			return
		}
		now := time.Now()
		expiresAt := now.Add(presenceSessionTTL).Unix()
		tokenHash := auth.TokenDigest(bearer(r))
		if sessionType == "online" {
			// Returning to Online ends stale Studio/Game activity for this client.
			// Other devices have different token hashes and remain unaffected.
			if _, err := st.DB.Exec(`DELETE FROM presence_sessions WHERE user_id=? AND auth_token_hash=?`, userID, tokenHash); err != nil {
				errJSON(w, http.StatusServiceUnavailable, "could not reset this client's previous activity")
				return
			}
		}
		if _, err := st.DB.Exec(
			`INSERT INTO presence_sessions(session_id,user_id,auth_token_hash,session_type,game_id,last_seen_at,expires_at,created_at) VALUES(?,?,?,?,?,?,?,?)`,
			sessionID, userID, tokenHash, sessionType, gameID, now.Unix(), expiresAt, now.Unix(),
		); err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not start activity session")
			return
		}
		status, err := refreshPresence(st, userID, codes)
		if err != nil {
			_, _ = st.DB.Exec(`DELETE FROM presence_sessions WHERE session_id=?`, sessionID)
			errJSON(w, http.StatusInternalServerError, "could not update presence")
			return
		}
		data := map[string]any{
			"session_id":                 sessionID,
			"session_type":               sessionType,
			"presence":                   status,
			"expires_at":                 expiresAt,
			"heartbeat_interval_seconds": presenceHeartbeatSeconds,
		}
		if gameID > 0 {
			data["game_id"] = gameID
		}
		ok(w, data)
	}
}

// SetPresenceWithCodes preserves the older Studio client's one-shot PUT call,
// but no longer accepts arbitrary numeric presence overrides. It renews or
// releases one token-owned Studio lease; game presence must use the game
// lifecycle endpoints so a game ID and independent session ID are tracked.
func SetPresenceWithCodes(st *store.Store, am *auth.Manager, codes map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		userID, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			Status int `json:"status"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		onlineCode, onlineOK := codes["online"]
		studioCode, studioOK := codes["in_studio"]
		if !onlineOK || !studioOK {
			errJSON(w, http.StatusInternalServerError, "online and in_studio presence codes must be configured")
			return
		}

		tokenHash := auth.TokenDigest(bearer(r))
		legacySessionID := auth.TokenDigest(bearer(r) + ":legacy-studio-presence")
		now := time.Now()
		switch body.Status {
		case studioCode:
			_, err := st.DB.Exec(`
				INSERT INTO presence_sessions(session_id,user_id,auth_token_hash,session_type,game_id,last_seen_at,expires_at,created_at)
				VALUES(?,?,?,'studio',0,?,?,?)
				ON CONFLICT(session_id) DO UPDATE SET
					last_seen_at=excluded.last_seen_at,expires_at=excluded.expires_at`,
				legacySessionID, userID, tokenHash, now.Unix(), now.Add(presenceSessionTTL).Unix(), now.Unix(),
			)
			if err != nil {
				errJSON(w, http.StatusServiceUnavailable, "could not renew Studio activity lease")
				return
			}
		case onlineCode:
			if _, err := st.DB.Exec(`DELETE FROM presence_sessions WHERE session_id=? AND user_id=? AND auth_token_hash=?`, legacySessionID, userID, tokenHash); err != nil {
				errJSON(w, http.StatusServiceUnavailable, "could not end Studio activity lease")
				return
			}
		default:
			errJSON(w, http.StatusBadRequest, "use the Studio or game session lifecycle endpoint; direct presence values are not accepted")
			return
		}
		status, err := refreshPresence(st, userID, codes)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "could not update presence")
			return
		}
		leaseExpiresAt := int64(0)
		if body.Status == studioCode {
			leaseExpiresAt = now.Add(presenceSessionTTL).Unix()
		}
		ok(w, map[string]any{"status": status, "lease_expires_at": leaseExpiresAt})
	}
}

// StartOnlinePresenceSession renews the authenticated client's base Online
// lease and clears older Studio/Game leases owned by that same bearer token.
func StartOnlinePresenceSession(st *store.Store, am *auth.Manager, codes map[string]int) http.HandlerFunc {
	return startPresenceSession(st, am, codes, "online")
}

// StartStudioPresenceSession starts an independent Studio session for the
// authenticated bearer token.
func StartStudioPresenceSession(st *store.Store, am *auth.Manager, codes map[string]int) http.HandlerFunc {
	return startPresenceSession(st, am, codes, "studio")
}

// StartGamePresenceSession starts an independent game session for a real game.
func StartGamePresenceSession(st *store.Store, am *auth.Manager, codes map[string]int) http.HandlerFunc {
	return startPresenceSession(st, am, codes, "game")
}

// HeartbeatPresenceSession extends only the caller's activity session. A
// session cannot be refreshed with a different user's token or another
// authenticated device's bearer token.
func HeartbeatPresenceSession(st *store.Store, am *auth.Manager, codes map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		userID, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		sessionID := r.PathValue("session_id")
		if len(sessionID) != 64 {
			errJSON(w, http.StatusBadRequest, "invalid activity session id")
			return
		}
		now := time.Now()
		expiresAt := now.Add(presenceSessionTTL).Unix()
		result, err := st.DB.Exec(
			`UPDATE presence_sessions SET last_seen_at=?,expires_at=? WHERE session_id=? AND user_id=? AND auth_token_hash=? AND expires_at>?`,
			now.Unix(), expiresAt, sessionID, userID, auth.TokenDigest(bearer(r)), now.Unix(),
		)
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not refresh activity session")
			return
		}
		updated, err := result.RowsAffected()
		if err != nil || updated == 0 {
			errJSON(w, http.StatusNotFound, "activity session not found or no longer active")
			return
		}
		status, err := refreshPresence(st, userID, codes)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "could not update presence")
			return
		}
		ok(w, map[string]any{
			"session_id":                 sessionID,
			"presence":                   status,
			"expires_at":                 expiresAt,
			"heartbeat_interval_seconds": presenceHeartbeatSeconds,
		})
	}
}

// EndPresenceSession explicitly ends one activity session. Other game/Studio
// sessions remain active and continue determining the user's presence.
func EndPresenceSession(st *store.Store, am *auth.Manager, codes map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		userID, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		sessionID := r.PathValue("session_id")
		if len(sessionID) != 64 {
			errJSON(w, http.StatusBadRequest, "invalid activity session id")
			return
		}
		result, err := st.DB.Exec(
			`DELETE FROM presence_sessions WHERE session_id=? AND user_id=? AND auth_token_hash=?`,
			sessionID, userID, auth.TokenDigest(bearer(r)),
		)
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not end activity session")
			return
		}
		deleted, err := result.RowsAffected()
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "could not verify activity session")
			return
		}
		if deleted == 0 {
			errJSON(w, http.StatusNotFound, "activity session not found")
			return
		}
		status, err := refreshPresence(st, userID, codes)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "could not update presence")
			return
		}
		ok(w, map[string]any{"ended": true, "presence": status})
	}
}

// RunPresenceSessionJanitor removes abandoned Online/Studio/Game leases.
// Clients heartbeat every 15 seconds; the 60-second lease makes abrupt process
// or network loss self-healing without a manual logout request.
func RunPresenceSessionJanitor(ctx context.Context, st *store.Store, codes map[string]int) {
	if st == nil || st.DB == nil {
		return
	}
	cleanup := func(reconcileAll bool) {
		now := time.Now().Unix()
		rows, err := st.DB.Query(`
			SELECT user_id FROM presence_sessions
			WHERE expires_at<=? OR auth_token_hash NOT IN
				(SELECT token FROM sessions WHERE expires_at>?)
			UNION
			SELECT user_id FROM sessions WHERE expires_at<=?`, now, now, now)
		if err != nil {
			return
		}
		affectedSet := make(map[int64]struct{})
		for rows.Next() {
			var uid int64
			if rows.Scan(&uid) == nil {
				affectedSet[uid] = struct{}{}
			}
		}
		_ = rows.Close()
		if reconcileAll {
			allUsers, queryErr := st.DB.Query(`SELECT id FROM users`)
			if queryErr == nil {
				for allUsers.Next() {
					var uid int64
					if allUsers.Scan(&uid) == nil {
						affectedSet[uid] = struct{}{}
					}
				}
				_ = allUsers.Close()
			}
		}
		_, _ = st.DB.Exec(`DELETE FROM presence_sessions WHERE expires_at<=? OR auth_token_hash NOT IN (SELECT token FROM sessions WHERE expires_at>?)`, now, now)
		_, _ = st.DB.Exec(`DELETE FROM sessions WHERE expires_at<=?`, now)
		for uid := range affectedSet {
			if _, err := refreshPresence(st, uid, codes); err != nil {
				// The next janitor cycle retries. One user's row must not stop
				// presence cleanup for every other user.
				continue
			}
		}
	}
	cleanup(true)
	ticker := time.NewTicker(presenceJanitorInterval)
	defer ticker.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-ticker.C:
			cleanup(false)
		}
	}
}

// PresenceSessionLeaseSeconds exposes the server's activity lease duration to
// API documentation and tests without duplicating a magic number.
func PresenceSessionLeaseSeconds() int64 {
	return int64(presenceSessionTTL / time.Second)
}

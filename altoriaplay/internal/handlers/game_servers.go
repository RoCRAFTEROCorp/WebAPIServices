package handlers

import (
	"crypto/rand"
	"crypto/sha256"
	"crypto/subtle"
	"database/sql"
	"encoding/hex"
	"errors"
	"net"
	"net/http"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

const (
	gameServerHeartbeatTTL = 35 * time.Second
	gameJoinTicketTTL      = 5 * time.Minute
)

// serverKeyOK compares the dedicated-server control-plane key in constant time.
// A missing/short key deliberately disables control-plane operations.
func serverKeyOK(r *http.Request, configured string) bool {
	provided := r.Header.Get("X-AltoriaPlay-Server-Key")
	if len(configured) < 32 || len(provided) != len(configured) {
		return false
	}
	return subtle.ConstantTimeCompare([]byte(provided), []byte(configured)) == 1
}

func randomHex(bytes int) (string, error) {
	b := make([]byte, bytes)
	if _, err := rand.Read(b); err != nil {
		return "", err
	}
	return hex.EncodeToString(b), nil
}

func validServerID(serverID string) bool {
	if len(serverID) < 24 || len(serverID) > 64 {
		return false
	}
	for _, ch := range serverID {
		if !(ch >= 'a' && ch <= 'z' || ch >= 'A' && ch <= 'Z' || ch >= '0' && ch <= '9' || ch == '_' || ch == '-') {
			return false
		}
	}
	return true
}

func validAdvertiseHost(host string) bool {
	host = strings.TrimSpace(host)
	if host == "" || len(host) > 253 || strings.ContainsAny(host, "/\\\r\n\t ") {
		return false
	}
	if net.ParseIP(host) != nil {
		return true
	}
	// Hostnames only; ports and schemes are supplied separately.
	if strings.Contains(host, ":") || strings.HasPrefix(host, ".") || strings.HasSuffix(host, ".") {
		return false
	}
	for _, label := range strings.Split(host, ".") {
		if label == "" || len(label) > 63 || label[0] == '-' || label[len(label)-1] == '-' {
			return false
		}
		for _, ch := range label {
			if !(ch >= 'a' && ch <= 'z' || ch >= 'A' && ch <= 'Z' || ch >= '0' && ch <= '9' || ch == '-') {
				return false
			}
		}
	}
	return true
}

// RegisterGameServer advertises a live dedicated server to matchmaking.
// It is authenticated with ALTORIAPLAY_GAME_SERVER_KEY, never a user token.
func RegisterGameServer(st *store.Store, serviceKey string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if !serverKeyOK(r, serviceKey) {
			errJSON(w, http.StatusUnauthorized, "dedicated server authentication failed")
			return
		}
		var body struct {
			ServerID     string `json:"server_id"`
			GameID       int64  `json:"game_id"`
			GameVersion  int64  `json:"game_version"`
			Host         string `json:"host"`
			Port         int    `json:"port"`
			Transport    string `json:"transport"`
			MaxPlayers   int    `json:"max_players"`
			BuildVersion string `json:"build_version"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		body.Host = strings.TrimSpace(body.Host)
		body.Transport = strings.ToLower(strings.TrimSpace(body.Transport))
		if body.GameID <= 0 || body.GameVersion < 0 || !validAdvertiseHost(body.Host) || body.Port < 1 || body.Port > 65535 ||
			(body.Transport != "tcp" && body.Transport != "enet") || body.MaxPlayers < 1 || body.MaxPlayers > 256 || len(body.BuildVersion) > 64 {
			errJSON(w, http.StatusBadRequest, "game_id, public host, valid port, tcp/enet transport, and max_players (1-256) are required")
			return
		}
		var published bool
		if err := st.DB.QueryRow(`SELECT published FROM games WHERE id=?`, body.GameID).Scan(&published); err == sql.ErrNoRows {
			errJSON(w, http.StatusNotFound, "published game not found")
			return
		} else if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "game lookup temporarily unavailable")
			return
		}
		if !published {
			errJSON(w, http.StatusConflict, "only published games can register dedicated servers")
			return
		}
		// A dedicated server must run the exact current published build. This
		// prevents stale or mistyped builds from being offered by matchmaking.
		var latestVersion int64
		if err := st.DB.QueryRow(`SELECT COALESCE(MAX(version_number),0) FROM game_versions WHERE game_id=?`, body.GameID).Scan(&latestVersion); err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not verify the published game version")
			return
		}
		if body.GameVersion != latestVersion {
			errJSON(w, http.StatusConflict, "dedicated server build does not match the latest published game version")
			return
		}
		if body.ServerID == "" {
			var err error
			body.ServerID, err = randomHex(24)
			if err != nil {
				errJSON(w, http.StatusInternalServerError, "could not allocate server identity")
				return
			}
		} else if !validServerID(body.ServerID) {
			errJSON(w, http.StatusBadRequest, "invalid server_id")
			return
		}

		now := time.Now().Unix()
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not register dedicated server")
			return
		}
		defer tx.Rollback()

		// Determine whether this is a fresh identity or a restart using an
		// existing server ID. Re-registration resets runtime occupancy, so all
		// pending tickets for that identity must be invalidated in the same
		// transaction; otherwise clients could hold orphaned reservations.
		var registeredGameID int64
		lookupErr := tx.QueryRow(`SELECT game_id FROM game_servers WHERE server_id=?`, body.ServerID).Scan(&registeredGameID)
		if lookupErr == nil {
			if registeredGameID != body.GameID {
				errJSON(w, http.StatusConflict, "server_id is already registered for another game")
				return
			}
			if _, err := tx.Exec(`UPDATE game_servers SET game_version=?,host=?,port=?,transport=?,max_players=?,player_count=0,reserved_players=0,status='online',last_heartbeat=?,updated_at=? WHERE server_id=? AND game_id=?`,
				body.GameVersion, body.Host, body.Port, body.Transport, body.MaxPlayers, now, now, body.ServerID, body.GameID); err != nil {
				errJSON(w, http.StatusServiceUnavailable, "could not update dedicated server registration")
				return
			}
			if _, err := tx.Exec(`DELETE FROM game_join_tickets WHERE server_id=?`, body.ServerID); err != nil {
				errJSON(w, http.StatusServiceUnavailable, "could not invalidate previous server join tickets")
				return
			}
		} else if errors.Is(lookupErr, sql.ErrNoRows) {
			if _, err := tx.Exec(`INSERT INTO game_servers(server_id,game_id,game_version,host,port,transport,max_players,player_count,reserved_players,status,last_heartbeat,created_at,updated_at) VALUES(?,?,?,?,?,?,?,0,0,'online',?,?,?)`,
				body.ServerID, body.GameID, body.GameVersion, body.Host, body.Port, body.Transport, body.MaxPlayers, now, now, now); err != nil {
				errJSON(w, http.StatusServiceUnavailable, "could not register dedicated server")
				return
			}
		} else {
			errJSON(w, http.StatusServiceUnavailable, "could not verify server identity")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not commit dedicated server registration")
			return
		}
		ok(w, map[string]any{"server_id": body.ServerID, "heartbeat_interval_seconds": 10, "lease_seconds": int(gameServerHeartbeatTTL.Seconds())})
	}
}

// HeartbeatGameServer renews a server's matchmaking lease and capacity snapshot.
func HeartbeatGameServer(st *store.Store, serviceKey string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if !serverKeyOK(r, serviceKey) {
			errJSON(w, http.StatusUnauthorized, "dedicated server authentication failed")
			return
		}
		serverID := strings.TrimSpace(r.PathValue("server_id"))
		if !validServerID(serverID) {
			errJSON(w, http.StatusBadRequest, "invalid server_id")
			return
		}
		var body struct {
			PlayerCount int `json:"player_count"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		if body.PlayerCount < 0 || body.PlayerCount > 256 {
			errJSON(w, http.StatusBadRequest, "player_count is out of range")
			return
		}
		now := time.Now().Unix()
		res, err := st.DB.Exec(`UPDATE game_servers SET player_count=?,last_heartbeat=?,updated_at=? WHERE server_id=? AND status<>'offline' AND max_players>=?+reserved_players`,
			body.PlayerCount, now, now, serverID, body.PlayerCount)
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "server heartbeat temporarily unavailable")
			return
		}
		n, err := res.RowsAffected()
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "could not verify server heartbeat")
			return
		}
		if n == 0 {
			errJSON(w, http.StatusConflict, "server is not registered or reported capacity exceeds its limit")
			return
		}
		ok(w, map[string]any{"heartbeat_at": now, "lease_seconds": int(gameServerHeartbeatTTL.Seconds())})
	}
}

// UnregisterGameServer immediately removes a stopped server from matchmaking.
func UnregisterGameServer(st *store.Store, serviceKey string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if !serverKeyOK(r, serviceKey) {
			errJSON(w, http.StatusUnauthorized, "dedicated server authentication failed")
			return
		}
		serverID := strings.TrimSpace(r.PathValue("server_id"))
		if !validServerID(serverID) {
			errJSON(w, http.StatusBadRequest, "invalid server_id")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not unregister dedicated server")
			return
		}
		defer tx.Rollback()
		if _, err := tx.Exec(`UPDATE game_servers SET status='offline',player_count=0,reserved_players=0,updated_at=? WHERE server_id=?`, time.Now().Unix(), serverID); err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not unregister dedicated server")
			return
		}
		if _, err := tx.Exec(`DELETE FROM game_join_tickets WHERE server_id=?`, serverID); err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not clear server join tickets")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not commit server shutdown")
			return
		}
		ok(w, map[string]any{"offline": true})
	}
}

// RequestGameJoin creates a short-lived, opaque, one-use ticket for the best
// currently leased server. The user's bearer token is never forwarded to the
// dedicated server.
func RequestGameJoin(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		userID, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		gameID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, http.StatusBadRequest, "invalid game id")
			return
		}
		var request struct {
			Transports []string `json:"transports"`
		}
		if err := decode(r, &request); err != nil {
			decodeFailure(w, err, "invalid matchmaking request")
			return
		}
		// Older clients omit this field and are treated as dual-transport clients.
		// New Player builds advertise only the transports compiled into the binary.
		if len(request.Transports) == 0 {
			request.Transports = []string{"tcp", "enet"}
		}
		transportSet := make(map[string]bool, len(request.Transports))
		for _, transport := range request.Transports {
			transport = strings.ToLower(strings.TrimSpace(transport))
			if transport != "tcp" && transport != "enet" {
				errJSON(w, http.StatusBadRequest, "transports may contain only tcp and enet")
				return
			}
			transportSet[transport] = true
		}
		if len(transportSet) == 0 || len(transportSet) > 2 {
			errJSON(w, http.StatusBadRequest, "at least one supported transport is required")
			return
		}
		var ownerID int64
		var published bool
		var gameName string
		if err := st.DB.QueryRow(`SELECT owner_id,published,name FROM games WHERE id=?`, gameID).Scan(&ownerID, &published, &gameName); err == sql.ErrNoRows {
			errJSON(w, http.StatusNotFound, "game not found")
			return
		} else if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "game lookup temporarily unavailable")
			return
		}
		if !published {
			errJSON(w, http.StatusConflict, "game is not published")
			return
		}
		visible, visibilityErr := userFeatureVisible(st, am, r, ownerID, "games_visibility")
		if visibilityErr != nil {
			errJSON(w, http.StatusServiceUnavailable, "game visibility could not be checked")
			return
		}
		if !visible {
			errJSON(w, http.StatusNotFound, "game not found")
			return
		}

		var versionID, versionNumber int64
		var checksum string
		var byteCount int64
		versionErr := st.DB.QueryRow(`SELECT id,version_number,sha256,LENGTH(atpf_blob) FROM game_versions WHERE game_id=? ORDER BY version_number DESC LIMIT 1`, gameID).
			Scan(&versionID, &versionNumber, &checksum, &byteCount)
		if versionErr == sql.ErrNoRows {
			var blob []byte
			if err := st.DB.QueryRow(`SELECT atpf_blob FROM games WHERE id=? AND published=1`, gameID).Scan(&blob); err != nil || len(blob) == 0 {
				errJSON(w, http.StatusConflict, "published game has no runnable place file")
				return
			}
			digest := sha256.Sum256(blob)
			checksum = hex.EncodeToString(digest[:])
			byteCount = int64(len(blob))
		} else if versionErr != nil {
			errJSON(w, http.StatusServiceUnavailable, "published game version lookup failed")
			return
		}
		if byteCount <= 0 {
			errJSON(w, http.StatusConflict, "published game has no runnable place file")
			return
		}

		now := time.Now()
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "matchmaking temporarily unavailable")
			return
		}
		defer tx.Rollback()
		expiredRows, expireErr := tx.Query(`SELECT DISTINCT server_id FROM game_join_tickets WHERE expires_at<=? AND redeemed_at=0`, now.Unix())
		if expireErr != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not clear expired matchmaking reservations")
			return
		}
		var expiredServerIDs []string
		for expiredRows.Next() {
			var serverID string
			if scanErr := expiredRows.Scan(&serverID); scanErr != nil {
				expiredRows.Close()
				errJSON(w, http.StatusServiceUnavailable, "could not read expired matchmaking reservations")
				return
			}
			expiredServerIDs = append(expiredServerIDs, serverID)
		}
		if expireErr = expiredRows.Err(); expireErr != nil {
			expiredRows.Close()
			errJSON(w, http.StatusServiceUnavailable, "could not read expired matchmaking reservations")
			return
		}
		expiredRows.Close()
		for _, expiredServerID := range expiredServerIDs {
			// Subtract only rows this transaction actually deleted. This avoids two
			// concurrent match requests both releasing the same expired reservation.
			deleted, deleteErr := tx.Exec(`DELETE FROM game_join_tickets WHERE server_id=? AND expires_at<=? AND redeemed_at=0`, expiredServerID, now.Unix())
			if deleteErr != nil {
				errJSON(w, http.StatusServiceUnavailable, "could not delete expired matchmaking tickets")
				return
			}
			deletedCount, countErr := deleted.RowsAffected()
			if countErr != nil {
				errJSON(w, http.StatusServiceUnavailable, "could not count expired matchmaking tickets")
				return
			}
			if deletedCount > 0 {
				if _, err := tx.Exec(`UPDATE game_servers SET reserved_players=CASE WHEN reserved_players>=? THEN reserved_players-? ELSE 0 END WHERE server_id=?`, deletedCount, deletedCount, expiredServerID); err != nil {
					errJSON(w, http.StatusServiceUnavailable, "could not release expired matchmaking reservations")
					return
				}
			}
		}
		_, _ = tx.Exec(`DELETE FROM game_join_tickets WHERE expires_at<=? OR redeemed_at>0`, now.Unix())

		// Select the server only after stale tickets have released their capacity;
		// doing this before the transaction could report every server full even
		// when its only reservations had already expired.
		var serverID, host, transport string
		var port int
		var capacity, playerCount, reservedPlayers int
		serverQuery := `SELECT server_id,host,port,transport,max_players,player_count,reserved_players FROM game_servers
			WHERE game_id=? AND game_version=? AND status='online' AND last_heartbeat>? AND player_count+reserved_players<max_players`
		serverArgs := []any{gameID, versionNumber, now.Add(-gameServerHeartbeatTTL).Unix()}
		if len(transportSet) == 1 {
			for supported := range transportSet {
				serverQuery += ` AND transport=?`
				serverArgs = append(serverArgs, supported)
			}
		} else {
			serverQuery += ` AND transport IN ('tcp','enet')`
		}
		serverQuery += ` ORDER BY player_count+reserved_players ASC,last_heartbeat DESC LIMIT 1`
		err = tx.QueryRow(serverQuery, serverArgs...).
			Scan(&serverID, &host, &port, &transport, &capacity, &playerCount, &reservedPlayers)
		if err == sql.ErrNoRows {
			errJSON(w, http.StatusServiceUnavailable, "no available game servers; please try again shortly")
			return
		}
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "matchmaking temporarily unavailable")
			return
		}

		ticket, err := randomHex(32)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "could not create game access ticket")
			return
		}
		ticketHash := auth.TokenDigest(ticket)
		expiresAt := now.Add(gameJoinTicketTTL).Unix()
		reservation, err := tx.Exec(`UPDATE game_servers SET reserved_players=reserved_players+1 WHERE server_id=? AND status='online' AND last_heartbeat>? AND player_count+reserved_players<max_players`,
			serverID, now.Add(-gameServerHeartbeatTTL).Unix())
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not reserve a matchmaking slot")
			return
		}
		reserved, err := reservation.RowsAffected()
		if err != nil || reserved != 1 {
			errJSON(w, http.StatusServiceUnavailable, "selected game server no longer has capacity; please retry")
			return
		}
		if _, err := tx.Exec(`INSERT INTO game_join_tickets(ticket_hash,user_id,game_id,server_id,expires_at,created_at,redeemed_at) VALUES(?,?,?,?,?,?,0)`,
			ticketHash, userID, gameID, serverID, expiresAt, now.Unix()); err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not issue game access ticket")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not finalize matchmaking")
			return
		}
		ok(w, map[string]any{
			"game_id": gameID, "game_name": gameName,
			"server": map[string]any{"server_id": serverID, "host": host, "port": port, "transport": transport},
			"ticket": ticket, "expires_at": expiresAt,
			"game_version_id": versionID, "game_version": versionNumber,
			"sha256": checksum, "bytes": byteCount,
		})
	}
}

// RedeemGameJoinTicket is called by the target dedicated server after the
// client presents the ticket over the game protocol. Redemption is atomic and
// one-use, and is restricted to the registered target server.
func RedeemGameJoinTicket(st *store.Store, serviceKey string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if !serverKeyOK(r, serviceKey) {
			errJSON(w, http.StatusUnauthorized, "dedicated server authentication failed")
			return
		}
		serverID := strings.TrimSpace(r.PathValue("server_id"))
		if !validServerID(serverID) {
			errJSON(w, http.StatusBadRequest, "invalid server_id")
			return
		}
		var body struct {
			Ticket string `json:"ticket"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		if len(body.Ticket) != 64 {
			errJSON(w, http.StatusUnauthorized, "invalid or expired game access ticket")
			return
		}
		if _, err := hex.DecodeString(body.Ticket); err != nil {
			errJSON(w, http.StatusUnauthorized, "invalid or expired game access ticket")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "ticket validation temporarily unavailable")
			return
		}
		defer tx.Rollback()
		now := time.Now().Unix()
		var userID, gameID, expiresAt, redeemedAt int64
		var ticketServerID string
		err = tx.QueryRow(`SELECT user_id,game_id,server_id,expires_at,redeemed_at FROM game_join_tickets WHERE ticket_hash=?`, auth.TokenDigest(body.Ticket)).
			Scan(&userID, &gameID, &ticketServerID, &expiresAt, &redeemedAt)
		if errors.Is(err, sql.ErrNoRows) || (err == nil && (ticketServerID != serverID || expiresAt <= now || redeemedAt != 0)) {
			errJSON(w, http.StatusUnauthorized, "invalid, expired, already used, or wrong-server game ticket")
			return
		}
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "ticket lookup temporarily unavailable")
			return
		}
		var serverGameID int64
		var serverStatus string
		var lastHeartbeat int64
		if err := tx.QueryRow(`SELECT game_id,status,last_heartbeat FROM game_servers WHERE server_id=?`, serverID).Scan(&serverGameID, &serverStatus, &lastHeartbeat); err != nil {
			errJSON(w, http.StatusUnauthorized, "target game server is no longer registered")
			return
		}
		if serverGameID != gameID || serverStatus != "online" || lastHeartbeat <= now-int64(gameServerHeartbeatTTL.Seconds()) {
			errJSON(w, http.StatusUnauthorized, "target game server is no longer available")
			return
		}
		res, err := tx.Exec(`UPDATE game_join_tickets SET redeemed_at=? WHERE ticket_hash=? AND server_id=? AND redeemed_at=0 AND expires_at>?`, now, auth.TokenDigest(body.Ticket), serverID, now)
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "ticket redemption temporarily unavailable")
			return
		}
		changed, err := res.RowsAffected()
		if err != nil || changed != 1 {
			errJSON(w, http.StatusConflict, "game access ticket has already been used")
			return
		}
		capacityUpdate, err := tx.Exec(`UPDATE game_servers SET reserved_players=reserved_players-1,player_count=player_count+1 WHERE server_id=? AND status='online' AND last_heartbeat>? AND reserved_players>0 AND player_count<max_players`, serverID, now-int64(gameServerHeartbeatTTL.Seconds()))
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "could not commit matchmaking reservation")
			return
		}
		capacityChanged, capacityErr := capacityUpdate.RowsAffected()
		if capacityErr != nil || capacityChanged != 1 {
			errJSON(w, http.StatusConflict, "game server capacity changed before ticket redemption")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, http.StatusServiceUnavailable, "ticket redemption could not be committed")
			return
		}
		ok(w, map[string]any{"user_id": userID, "game_id": gameID, "server_id": serverID, "redeemed_at": now})
	}
}

package handlers

import (
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

const testGameServerKey = "altoriaplay-test-service-key-32-chars-minimum"

type joinTicketFixture struct {
	store  *store.Store
	auth   *auth.Manager
	user   string
	server string
	key    string
}

func newJoinTicketFixture(t *testing.T) joinTicketFixture {
	t.Helper()
	st, err := store.OpenWithConfig(store.DatabaseConfig{Driver: "sqlite", DSN: filepath.Join(t.TempDir(), "join.db"), MaxOpenConns: 1})
	if err != nil {
		t.Fatalf("open test store: %v", err)
	}
	t.Cleanup(func() { _ = st.Close() })
	now := time.Now().Unix()
	if _, err := st.DB.Exec(`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`, "join_user", "join@example.test", "unused", 0, now); err != nil {
		t.Fatalf("insert user: %v", err)
	}
	if _, err := st.DB.Exec(`INSERT INTO games(owner_id,name,description,published,atpf_blob,created_at,updated_at) VALUES(1,?,?,1,?,?,?)`, "Join Test Game", "", []byte("ATPF-test-place"), now, now); err != nil {
		t.Fatalf("insert game: %v", err)
	}
	am := auth.New(time.Hour)
	token, err := am.Issue(st, 1)
	if err != nil {
		t.Fatalf("issue user token: %v", err)
	}
	return joinTicketFixture{store: st, auth: am, user: token, key: testGameServerKey}
}

func doServiceRequest(t *testing.T, handler http.HandlerFunc, method, path, key, body string) *httptest.ResponseRecorder {
	t.Helper()
	req := httptest.NewRequest(method, path, bytes.NewBufferString(body))
	req.Header.Set("X-AltoriaPlay-Server-Key", key)
	req.Header.Set("Content-Type", "application/json")
	parts := strings.Split(strings.Trim(path, "/"), "/")
	for i := 0; i+1 < len(parts); i++ {
		if parts[i] == "servers" {
			req.SetPathValue("server_id", parts[i+1])
			break
		}
	}
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	return rec
}

func registerTestGameServer(t *testing.T, f joinTicketFixture) string {
	return registerTestGameServerWithCapacity(t, f, 12)
}

func registerTestGameServerWithCapacity(t *testing.T, f joinTicketFixture, maxPlayers int) string {
	t.Helper()
	body := `{"game_id":1,"host":"192.0.2.15","port":27015,"transport":"enet","max_players":` + itoaTest(maxPlayers) + `,"build_version":"test"}`
	rec := doServiceRequest(t, RegisterGameServer(f.store, f.key), http.MethodPost, "/register", f.key, body)
	if rec.Code != http.StatusOK {
		t.Fatalf("register returned %d: %s", rec.Code, rec.Body.String())
	}
	var response struct {
		Data struct {
			ServerID string `json:"server_id"`
		} `json:"data"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &response); err != nil {
		t.Fatalf("decode register: %v", err)
	}
	if len(response.Data.ServerID) < 24 {
		t.Fatalf("invalid server ID in response: %s", rec.Body.String())
	}
	return response.Data.ServerID
}

func itoaTest(value int) string {
	if value == 0 {
		return "0"
	}
	var digits [16]byte
	i := len(digits)
	for value > 0 {
		i--
		digits[i] = byte('0' + value%10)
		value /= 10
	}
	return string(digits[i:])
}

func performJoinRequest(f joinTicketFixture) *httptest.ResponseRecorder {
	req := httptest.NewRequest(http.MethodPost, "/games/1/join", bytes.NewBufferString(`{}`))
	req.Header.Set("Authorization", "Bearer "+f.user)
	req.SetPathValue("id", "1")
	rec := httptest.NewRecorder()
	RequestGameJoin(f.store, f.auth).ServeHTTP(rec, req)
	return rec
}

func requestJoinTicket(t *testing.T, f joinTicketFixture) (string, string) {
	t.Helper()
	rec := performJoinRequest(f)
	if rec.Code != http.StatusOK {
		t.Fatalf("join ticket returned %d: %s", rec.Code, rec.Body.String())
	}
	var response struct {
		Data struct {
			Ticket string `json:"ticket"`
			Server struct {
				ServerID string `json:"server_id"`
			} `json:"server"`
		} `json:"data"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &response); err != nil {
		t.Fatalf("decode ticket: %v", err)
	}
	if len(response.Data.Ticket) != 64 || response.Data.Server.ServerID == "" {
		t.Fatalf("incomplete join ticket: %s", rec.Body.String())
	}
	return response.Data.Ticket, response.Data.Server.ServerID
}

func redeemTestTicket(t *testing.T, f joinTicketFixture, serverID, ticket string) *httptest.ResponseRecorder {
	t.Helper()
	req := httptest.NewRequest(http.MethodPost, "/internal/redeem", bytes.NewBufferString(`{"ticket":"`+ticket+`"}`))
	req.Header.Set("X-AltoriaPlay-Server-Key", f.key)
	req.SetPathValue("server_id", serverID)
	rec := httptest.NewRecorder()
	RedeemGameJoinTicket(f.store, f.key).ServeHTTP(rec, req)
	return rec
}

func TestRegisterRequiresLatestPublishedBuild(t *testing.T) {
	f := newJoinTicketFixture(t)
	now := time.Now().Unix()
	blob := []byte("ATPF-version-1")
	digest := sha256.Sum256(blob)
	if _, err := f.store.DB.Exec(`INSERT INTO game_versions(game_id,owner_id,version_number,atpf_blob,sha256,created_at) VALUES(1,1,1,?,?,?)`, blob, hex.EncodeToString(digest[:]), now); err != nil {
		t.Fatalf("insert published version: %v", err)
	}
	staleBody := `{"game_id":1,"game_version":0,"host":"192.0.2.15","port":27015,"transport":"tcp","max_players":8}`
	stale := doServiceRequest(t, RegisterGameServer(f.store, f.key), http.MethodPost, "/register", f.key, staleBody)
	if stale.Code != http.StatusConflict {
		t.Fatalf("stale build registration returned %d: %s", stale.Code, stale.Body.String())
	}
	currentBody := `{"game_id":1,"game_version":1,"host":"192.0.2.15","port":27015,"transport":"tcp","max_players":8}`
	current := doServiceRequest(t, RegisterGameServer(f.store, f.key), http.MethodPost, "/register", f.key, currentBody)
	if current.Code != http.StatusOK {
		t.Fatalf("current build registration returned %d: %s", current.Code, current.Body.String())
	}
}

func TestMatchmakingHonorsPlayerTransportCapabilities(t *testing.T) {
	f := newJoinTicketFixture(t)
	registerBody := `{"game_id":1,"host":"192.0.2.15","port":27015,"transport":"enet","max_players":8}`
	enetServer := doServiceRequest(t, RegisterGameServer(f.store, f.key), http.MethodPost, "/register", f.key, registerBody)
	if enetServer.Code != http.StatusOK {
		t.Fatalf("ENet server registration returned %d: %s", enetServer.Code, enetServer.Body.String())
	}
	// A TCP-only Player must not receive the ENet-only endpoint.
	tcpOnlyReq := httptest.NewRequest(http.MethodPost, "/games/1/join", strings.NewReader(`{"transports":["tcp"]}`))
	tcpOnlyReq.Header.Set("Authorization", "Bearer "+f.user)
	tcpOnlyReq.SetPathValue("id", "1")
	tcpOnlyRec := httptest.NewRecorder()
	RequestGameJoin(f.store, f.auth).ServeHTTP(tcpOnlyRec, tcpOnlyReq)
	if tcpOnlyRec.Code != http.StatusServiceUnavailable {
		t.Fatalf("TCP-only matchmaking unexpectedly selected ENet: %d %s", tcpOnlyRec.Code, tcpOnlyRec.Body.String())
	}
	// Register TCP too; the same Player should now receive the compatible server.
	tcpBody := `{"game_id":1,"host":"192.0.2.16","port":27016,"transport":"tcp","max_players":8}`
	tcpServer := doServiceRequest(t, RegisterGameServer(f.store, f.key), http.MethodPost, "/register", f.key, tcpBody)
	if tcpServer.Code != http.StatusOK {
		t.Fatalf("TCP server registration returned %d: %s", tcpServer.Code, tcpServer.Body.String())
	}
	tcpOnlyReq = httptest.NewRequest(http.MethodPost, "/games/1/join", strings.NewReader(`{"transports":["tcp"]}`))
	tcpOnlyReq.Header.Set("Authorization", "Bearer "+f.user)
	tcpOnlyReq.SetPathValue("id", "1")
	tcpOnlyRec = httptest.NewRecorder()
	RequestGameJoin(f.store, f.auth).ServeHTTP(tcpOnlyRec, tcpOnlyReq)
	if tcpOnlyRec.Code != http.StatusOK {
		t.Fatalf("TCP-only matchmaking returned %d: %s", tcpOnlyRec.Code, tcpOnlyRec.Body.String())
	}
	var allocation struct {
		Data struct {
			Server struct {
				Transport string `json:"transport"`
			} `json:"server"`
		} `json:"data"`
	}
	if err := json.Unmarshal(tcpOnlyRec.Body.Bytes(), &allocation); err != nil {
		t.Fatalf("decode TCP-only allocation: %v", err)
	}
	if allocation.Data.Server.Transport != "tcp" {
		t.Fatalf("Player requested TCP but received %q", allocation.Data.Server.Transport)
	}
}

func TestMatchmakingDoesNotAllocateUnsupportedEnetFromTcpUdpCapabilitySet(t *testing.T) {
	f := newJoinTicketFixture(t)
	enetBody := `{"game_id":1,"host":"192.0.2.18","port":27018,"transport":"enet","max_players":8}`
	if rec := doServiceRequest(t, RegisterGameServer(f.store, f.key), http.MethodPost, "/register", f.key, enetBody); rec.Code != http.StatusOK {
		t.Fatalf("ENet server registration returned %d: %s", rec.Code, rec.Body.String())
	}

	joinWithTcpUdp := func() *httptest.ResponseRecorder {
		req := httptest.NewRequest(http.MethodPost, "/games/1/join", strings.NewReader(`{"transports":["tcp","udp"]}`))
		req.Header.Set("Authorization", "Bearer "+f.user)
		req.SetPathValue("id", "1")
		rec := httptest.NewRecorder()
		RequestGameJoin(f.store, f.auth).ServeHTTP(rec, req)
		return rec
	}
	if rec := joinWithTcpUdp(); rec.Code != http.StatusServiceUnavailable {
		t.Fatalf("TCP+UDP client was unexpectedly allocated ENet: %d %s", rec.Code, rec.Body.String())
	}

	udpBody := `{"game_id":1,"host":"192.0.2.19","port":27019,"transport":"udp","max_players":8}`
	if rec := doServiceRequest(t, RegisterGameServer(f.store, f.key), http.MethodPost, "/register", f.key, udpBody); rec.Code != http.StatusOK {
		t.Fatalf("UDP server registration returned %d: %s", rec.Code, rec.Body.String())
	}
	rec := joinWithTcpUdp()
	if rec.Code != http.StatusOK {
		t.Fatalf("TCP+UDP matchmaking returned %d: %s", rec.Code, rec.Body.String())
	}
	var allocation struct {
		Data struct {
			Server struct {
				Transport string `json:"transport"`
			} `json:"server"`
		} `json:"data"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &allocation); err != nil {
		t.Fatalf("decode TCP+UDP allocation: %v", err)
	}
	if allocation.Data.Server.Transport != "udp" {
		t.Fatalf("TCP+UDP client received unsupported transport %q", allocation.Data.Server.Transport)
	}
}

func TestMatchmakingAcceptsAndSelectsUdpDedicatedServers(t *testing.T) {
	f := newJoinTicketFixture(t)
	registerBody := `{"game_id":1,"host":"192.0.2.17","port":27017,"transport":"udp","max_players":8}`
	registered := doServiceRequest(t, RegisterGameServer(f.store, f.key), http.MethodPost, "/register", f.key, registerBody)
	if registered.Code != http.StatusOK {
		t.Fatalf("UDP server registration returned %d: %s", registered.Code, registered.Body.String())
	}

	request := httptest.NewRequest(http.MethodPost, "/games/1/join", strings.NewReader(`{"transports":["udp"]}`))
	request.Header.Set("Authorization", "Bearer "+f.user)
	request.SetPathValue("id", "1")
	recorder := httptest.NewRecorder()
	RequestGameJoin(f.store, f.auth).ServeHTTP(recorder, request)
	if recorder.Code != http.StatusOK {
		t.Fatalf("UDP matchmaking returned %d: %s", recorder.Code, recorder.Body.String())
	}
	var allocation struct {
		Data struct {
			Server struct {
				Transport string `json:"transport"`
			} `json:"server"`
		} `json:"data"`
	}
	if err := json.Unmarshal(recorder.Body.Bytes(), &allocation); err != nil {
		t.Fatalf("decode UDP allocation: %v", err)
	}
	if allocation.Data.Server.Transport != "udp" {
		t.Fatalf("UDP-only Player received transport %q", allocation.Data.Server.Transport)
	}
}

func TestMatchmakingTicketIsBoundToServerAndOneUse(t *testing.T) {
	f := newJoinTicketFixture(t)
	serverID := registerTestGameServer(t, f)
	ticket, allocatedServer := requestJoinTicket(t, f)
	if allocatedServer != serverID {
		t.Fatalf("ticket allocated to %q; want %q", allocatedServer, serverID)
	}

	wrongServer := "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
	if got := redeemTestTicket(t, f, wrongServer, ticket); got.Code != http.StatusUnauthorized {
		t.Fatalf("wrong server redemption returned %d: %s", got.Code, got.Body.String())
	}
	first := redeemTestTicket(t, f, serverID, ticket)
	if first.Code != http.StatusOK {
		t.Fatalf("valid redemption returned %d: %s", first.Code, first.Body.String())
	}
	var response struct {
		Data struct {
			UserID int64 `json:"user_id"`
			GameID int64 `json:"game_id"`
		} `json:"data"`
	}
	if err := json.Unmarshal(first.Body.Bytes(), &response); err != nil {
		t.Fatalf("decode redemption: %v", err)
	}
	if response.Data.UserID != 1 || response.Data.GameID != 1 {
		t.Fatalf("wrong ticket claims: %+v", response.Data)
	}
	if second := redeemTestTicket(t, f, serverID, ticket); second.Code != http.StatusUnauthorized && second.Code != http.StatusConflict {
		t.Fatalf("replay redemption returned %d: %s", second.Code, second.Body.String())
	}
}

func TestMatchmakingRejectsOfflineAndFullServers(t *testing.T) {
	f := newJoinTicketFixture(t)
	serverID := registerTestGameServer(t, f)
	if rec := doServiceRequest(t, HeartbeatGameServer(f.store, f.key), http.MethodPut,
		"/servers/"+serverID+"/heartbeat", f.key, `{"player_count":13}`); rec.Code != http.StatusConflict {
		t.Fatalf("over-capacity heartbeat returned %d: %s", rec.Code, rec.Body.String())
	}
	if rec := doServiceRequest(t, UnregisterGameServer(f.store, f.key), http.MethodDelete,
		"/servers/"+serverID, f.key, `{}`); rec.Code != http.StatusOK {
		t.Fatalf("unregister returned %d: %s", rec.Code, rec.Body.String())
	}
	req := httptest.NewRequest(http.MethodPost, "/games/1/join", bytes.NewBufferString(`{}`))
	req.Header.Set("Authorization", "Bearer "+f.user)
	req.SetPathValue("id", "1")
	rec := httptest.NewRecorder()
	RequestGameJoin(f.store, f.auth).ServeHTTP(rec, req)
	if rec.Code != http.StatusServiceUnavailable {
		t.Fatalf("offline matchmaking returned %d: %s", rec.Code, rec.Body.String())
	}
}

func TestMatchmakingReleasesExpiredReservationsAndEnforcesCapacity(t *testing.T) {
	f := newJoinTicketFixture(t)
	serverID := registerTestGameServerWithCapacity(t, f, 1)
	firstTicket, allocatedServer := requestJoinTicket(t, f)
	if allocatedServer != serverID {
		t.Fatalf("first ticket allocated to %q; want %q", allocatedServer, serverID)
	}
	if rec := performJoinRequest(f); rec.Code != http.StatusServiceUnavailable {
		t.Fatalf("matchmaking overbooked the only reserved slot: %d %s", rec.Code, rec.Body.String())
	}
	if _, err := f.store.DB.Exec(`UPDATE game_join_tickets SET expires_at=? WHERE ticket_hash=?`, time.Now().Add(-time.Minute).Unix(), auth.TokenDigest(firstTicket)); err != nil {
		t.Fatalf("expire first ticket: %v", err)
	}
	secondTicket, allocatedServer := requestJoinTicket(t, f)
	if secondTicket == firstTicket || allocatedServer != serverID {
		t.Fatalf("expired reservation was not replaced correctly")
	}
	if rec := redeemTestTicket(t, f, serverID, secondTicket); rec.Code != http.StatusOK {
		t.Fatalf("redeem replacement ticket returned %d: %s", rec.Code, rec.Body.String())
	}
	var playerCount, reservedCount int
	if err := f.store.DB.QueryRow(`SELECT player_count,reserved_players FROM game_servers WHERE server_id=?`, serverID).Scan(&playerCount, &reservedCount); err != nil {
		t.Fatalf("read server capacity: %v", err)
	}
	if playerCount != 1 || reservedCount != 0 {
		t.Fatalf("capacity after redemption = players:%d reserved:%d; want 1 and 0", playerCount, reservedCount)
	}
	if rec := performJoinRequest(f); rec.Code != http.StatusServiceUnavailable {
		t.Fatalf("matchmaking allocated a full server: %d %s", rec.Code, rec.Body.String())
	}
}

func TestMatchmakingPinsThePublishedVersionAndPlayerCanDownloadIt(t *testing.T) {
	f := newJoinTicketFixture(t)
	now := time.Now().Unix()
	blob := []byte("ATPF-published-version-one")
	digest := sha256.Sum256(blob)
	checksum := hex.EncodeToString(digest[:])
	versionResult, err := f.store.DB.Exec(`INSERT INTO game_versions(game_id,owner_id,version_number,atpf_blob,sha256,created_at) VALUES(1,1,1,?,?,?)`, blob, checksum, now)
	if err != nil {
		t.Fatalf("insert game version: %v", err)
	}
	versionID, err := versionResult.LastInsertId()
	if err != nil {
		t.Fatalf("read game version id: %v", err)
	}
	registerBody := `{"game_id":1,"game_version":1,"host":"game.example.test","port":27015,"transport":"tcp","max_players":8}`
	register := doServiceRequest(t, RegisterGameServer(f.store, f.key), http.MethodPost, "/register", f.key, registerBody)
	if register.Code != http.StatusOK {
		t.Fatalf("register versioned server returned %d: %s", register.Code, register.Body.String())
	}
	var registration struct {
		Data struct {
			ServerID string `json:"server_id"`
		} `json:"data"`
	}
	if err := json.Unmarshal(register.Body.Bytes(), &registration); err != nil {
		t.Fatalf("decode versioned registration: %v", err)
	}
	ticket, allocatedServer := requestJoinTicket(t, f)
	if allocatedServer != registration.Data.ServerID {
		t.Fatalf("version-matched server not selected: %q", allocatedServer)
	}
	// The public ticket response includes an immutable version ID and digest.
	rec := performJoinRequest(f)
	if rec.Code != http.StatusOK {
		t.Fatalf("second join allocation returned %d: %s", rec.Code, rec.Body.String())
	}
	var allocation struct {
		Data struct {
			VersionID int64  `json:"game_version_id"`
			Version   int64  `json:"game_version"`
			SHA256    string `json:"sha256"`
		} `json:"data"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &allocation); err != nil {
		t.Fatalf("decode version allocation: %v", err)
	}
	if allocation.Data.VersionID != versionID || allocation.Data.Version != 1 || allocation.Data.SHA256 != checksum {
		t.Fatalf("wrong build pinned in ticket response: %+v", allocation.Data)
	}

	// A different signed-in player can download that exact immutable version
	// when the published game is publicly visible.
	if _, err := f.store.DB.Exec(`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`, "join_guest", "guest@example.test", "unused", 0, now); err != nil {
		t.Fatalf("insert guest: %v", err)
	}
	guestToken, err := f.auth.Issue(f.store, 2)
	if err != nil {
		t.Fatalf("issue guest token: %v", err)
	}
	downloadReq := httptest.NewRequest(http.MethodGet, "/games/1/versions/"+itoaTest(int(versionID))+"/download", nil)
	downloadReq.Header.Set("Authorization", "Bearer "+guestToken)
	downloadReq.SetPathValue("id", "1")
	downloadReq.SetPathValue("version_id", itoaTest(int(versionID)))
	downloadRec := httptest.NewRecorder()
	DownloadGameVersion(f.store, f.auth).ServeHTTP(downloadRec, downloadReq)
	if downloadRec.Code != http.StatusOK || !bytes.Equal(downloadRec.Body.Bytes(), blob) {
		t.Fatalf("public version download returned %d: %s", downloadRec.Code, downloadRec.Body.String())
	}
	// The versioned ticket remains redeemable by the selected dedicated server.
	if redeemed := redeemTestTicket(t, f, registration.Data.ServerID, ticket); redeemed.Code != http.StatusOK {
		t.Fatalf("versioned ticket redemption returned %d: %s", redeemed.Code, redeemed.Body.String())
	}
}

func TestDedicatedServerEndpointsRequireServiceKey(t *testing.T) {
	f := newJoinTicketFixture(t)
	rec := doServiceRequest(t, RegisterGameServer(f.store, f.key), http.MethodPost, "/register", "wrong-service-key",
		`{"game_id":1,"host":"192.0.2.15","port":27015,"transport":"tcp","max_players":8}`)
	if rec.Code != http.StatusUnauthorized {
		t.Fatalf("wrong key returned %d: %s", rec.Code, rec.Body.String())
	}
}

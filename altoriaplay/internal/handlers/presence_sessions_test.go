package handlers

import (
	"bytes"
	"context"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"testing"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

var testPresenceCodes = map[string]int{"online": 1, "in_studio": 2, "in_game": 3}

func newPresenceTestFixture(t *testing.T) (*store.Store, *auth.Manager, string) {
	t.Helper()
	st, err := store.OpenWithConfig(store.DatabaseConfig{
		Driver: "sqlite", DSN: filepath.Join(t.TempDir(), "presence.db"), MaxOpenConns: 1,
	})
	if err != nil {
		t.Fatalf("open test store: %v", err)
	}
	t.Cleanup(func() { _ = st.Close() })

	_, err = st.DB.Exec(
		`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`,
		"presence_user", "presence@example.test", "not-used", 0, time.Now().Unix(),
	)
	if err != nil {
		t.Fatalf("insert user: %v", err)
	}
	if _, err := st.DB.Exec(
		`INSERT INTO games(owner_id,name,description,published,created_at,updated_at) VALUES(1,?,?,1,?,?)`,
		"Presence Test Game", "", time.Now().Unix(), time.Now().Unix(),
	); err != nil {
		t.Fatalf("insert game: %v", err)
	}

	am := auth.New(time.Hour)
	token, err := am.Issue(st, 1)
	if err != nil {
		t.Fatalf("issue auth token: %v", err)
	}
	return st, am, token
}

func presenceRequest(t *testing.T, handler http.HandlerFunc, method, path, token string) *httptest.ResponseRecorder {
	t.Helper()
	req := httptest.NewRequest(method, path, bytes.NewReader(nil))
	req.Header.Set("Authorization", "Bearer "+token)
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	return rec
}

func presenceSessionID(t *testing.T, rec *httptest.ResponseRecorder) string {
	t.Helper()
	if rec.Code != http.StatusOK {
		t.Fatalf("expected 200, got %d: %s", rec.Code, rec.Body.String())
	}
	var response struct {
		OK   bool `json:"ok"`
		Data struct {
			SessionID string `json:"session_id"`
			Presence  int    `json:"presence"`
		} `json:"data"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &response); err != nil {
		t.Fatalf("decode response: %v", err)
	}
	if !response.OK || response.Data.SessionID == "" {
		t.Fatalf("invalid session response: %s", rec.Body.String())
	}
	return response.Data.SessionID
}

func getStoredPresence(t *testing.T, st *store.Store) int {
	t.Helper()
	var presence int
	if err := st.DB.QueryRow(`SELECT presence FROM users WHERE id=1`).Scan(&presence); err != nil {
		t.Fatalf("read presence: %v", err)
	}
	return presence
}

func TestPresenceSessionsRestoreStudioAfterGameEnds(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	startStudio := StartStudioPresenceSession(st, am, testPresenceCodes)
	startGame := StartGamePresenceSession(st, am, testPresenceCodes)
	endSession := EndPresenceSession(st, am, testPresenceCodes)

	studioID := presenceSessionID(t, presenceRequest(t, startStudio, http.MethodPost, "/studio/start", token))
	if got := getStoredPresence(t, st); got != 2 {
		t.Fatalf("after Studio starts, presence=%d; want 2", got)
	}

	gameReq := httptest.NewRequest(http.MethodPost, "/games/1/start", nil)
	gameReq.Header.Set("Authorization", "Bearer "+token)
	gameReq.SetPathValue("game_id", "1")
	gameRec := httptest.NewRecorder()
	startGame.ServeHTTP(gameRec, gameReq)
	gameID := presenceSessionID(t, gameRec)
	if got := getStoredPresence(t, st); got != 3 {
		t.Fatalf("an active game should display in_game while Studio is also open, presence=%d; want 3", got)
	}

	endGameReq := httptest.NewRequest(http.MethodDelete, "/sessions/"+gameID, nil)
	endGameReq.Header.Set("Authorization", "Bearer "+token)
	endGameReq.SetPathValue("session_id", gameID)
	endGameRec := httptest.NewRecorder()
	endSession.ServeHTTP(endGameRec, endGameReq)
	if endGameRec.Code != http.StatusOK {
		t.Fatalf("end game session failed: %d %s", endGameRec.Code, endGameRec.Body.String())
	}
	if got := getStoredPresence(t, st); got != 2 {
		t.Fatalf("ending game should restore the still-open Studio state, got=%d; want 2", got)
	}

	endStudioReq := httptest.NewRequest(http.MethodDelete, "/sessions/"+studioID, nil)
	endStudioReq.Header.Set("Authorization", "Bearer "+token)
	endStudioReq.SetPathValue("session_id", studioID)
	endStudioRec := httptest.NewRecorder()
	endSession.ServeHTTP(endStudioRec, endStudioReq)
	if endStudioRec.Code != http.StatusOK {
		t.Fatalf("end Studio session failed: %d %s", endStudioRec.Code, endStudioRec.Body.String())
	}
	if got := getStoredPresence(t, st); got != 0 {
		t.Fatalf("after the last app session closes, user should be offline, got=%d; want 0", got)
	}
}

func TestAuthenticatedTokenWithoutAppLeaseIsOffline(t *testing.T) {
	st, _, _ := newPresenceTestFixture(t)
	if got, err := refreshPresence(st, 1, testPresenceCodes); err != nil {
		t.Fatalf("refresh presence: %v", err)
	} else if got != 0 {
		t.Fatalf("an auth token without a live app lease must be Offline, got=%d; want 0", got)
	}
}

func TestPresencePlayerSessionSetsOnlineAndRestoresAfterGameEnds(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	startPlayer := StartPlayerPresenceSession(st, am, testPresenceCodes)
	startGame := StartGamePresenceSession(st, am, testPresenceCodes)
	endSession := EndPresenceSession(st, am, testPresenceCodes)

	playerID := presenceSessionID(t, presenceRequest(t, startPlayer, http.MethodPost, "/player/start", token))
	if got := getStoredPresence(t, st); got != 1 {
		t.Fatalf("Player app should set Online, got=%d; want 1", got)
	}

	gameReq := httptest.NewRequest(http.MethodPost, "/games/1/start", nil)
	gameReq.Header.Set("Authorization", "Bearer "+token)
	gameReq.SetPathValue("game_id", "1")
	gameRec := httptest.NewRecorder()
	startGame.ServeHTTP(gameRec, gameReq)
	gameID := presenceSessionID(t, gameRec)
	if got := getStoredPresence(t, st); got != 3 {
		t.Fatalf("game session should override Player Online, got=%d; want 3", got)
	}

	endGameReq := httptest.NewRequest(http.MethodDelete, "/sessions/"+gameID, nil)
	endGameReq.Header.Set("Authorization", "Bearer "+token)
	endGameReq.SetPathValue("session_id", gameID)
	endGameRec := httptest.NewRecorder()
	endSession.ServeHTTP(endGameRec, endGameReq)
	if endGameRec.Code != http.StatusOK {
		t.Fatalf("end game session failed: %d %s", endGameRec.Code, endGameRec.Body.String())
	}
	if got := getStoredPresence(t, st); got != 1 {
		t.Fatalf("leaving a game should restore Player Online, got=%d; want 1", got)
	}

	endPlayerReq := httptest.NewRequest(http.MethodDelete, "/sessions/"+playerID, nil)
	endPlayerReq.Header.Set("Authorization", "Bearer "+token)
	endPlayerReq.SetPathValue("session_id", playerID)
	endPlayerRec := httptest.NewRecorder()
	endSession.ServeHTTP(endPlayerRec, endPlayerReq)
	if endPlayerRec.Code != http.StatusOK {
		t.Fatalf("end Player session failed: %d %s", endPlayerRec.Code, endPlayerRec.Body.String())
	}
	if got := getStoredPresence(t, st); got != 0 {
		t.Fatalf("closing Player with no other active app should set Offline, got=%d; want 0", got)
	}
}

func TestPresenceGameSessionWithoutStudioSetsInGame(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	startGame := StartGamePresenceSession(st, am, testPresenceCodes)
	req := httptest.NewRequest(http.MethodPost, "/games/1/start", nil)
	req.Header.Set("Authorization", "Bearer "+token)
	req.SetPathValue("game_id", "1")
	rec := httptest.NewRecorder()
	startGame.ServeHTTP(rec, req)
	_ = presenceSessionID(t, rec)
	if got := getStoredPresence(t, st); got != 3 {
		t.Fatalf("game-only activity should set in_game, got=%d; want 3", got)
	}
}

func TestExpiredPresenceSessionWithoutPlayerLeaseBecomesOffline(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	startStudio := StartStudioPresenceSession(st, am, testPresenceCodes)
	_ = presenceSessionID(t, presenceRequest(t, startStudio, http.MethodPost, "/studio/start", token))
	if got := getStoredPresence(t, st); got != 2 {
		t.Fatalf("expected Studio presence before expiry, got %d", got)
	}
	if _, err := st.DB.Exec(`UPDATE presence_sessions SET expires_at=? WHERE user_id=1`, time.Now().Add(-time.Second).Unix()); err != nil {
		t.Fatalf("expire presence session: %v", err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	RunPresenceSessionJanitor(ctx, st, testPresenceCodes)
	if got := getStoredPresence(t, st); got != 0 {
		t.Fatalf("expired Studio session with no Player lease should become offline, got=%d; want 0", got)
	}
}

func TestExpiredStudioLeaseFallsBackToLivePlayerLease(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	startStudio := StartStudioPresenceSession(st, am, testPresenceCodes)
	startPlayer := StartPlayerPresenceSession(st, am, testPresenceCodes)
	_ = presenceSessionID(t, presenceRequest(t, startPlayer, http.MethodPost, "/player/start", token))
	_ = presenceSessionID(t, presenceRequest(t, startStudio, http.MethodPost, "/studio/start", token))
	if _, err := st.DB.Exec(`UPDATE presence_sessions SET expires_at=? WHERE user_id=1 AND session_type='studio'`, time.Now().Add(-time.Second).Unix()); err != nil {
		t.Fatalf("expire Studio presence session: %v", err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	RunPresenceSessionJanitor(ctx, st, testPresenceCodes)
	if got := getStoredPresence(t, st); got != 1 {
		t.Fatalf("expired Studio lease should fall back to active Player Online, got=%d; want 1", got)
	}
}

func TestActivitySessionCannotBeHeartbeatedByOtherAuthSession(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	startStudio := StartStudioPresenceSession(st, am, testPresenceCodes)
	sessionID := presenceSessionID(t, presenceRequest(t, startStudio, http.MethodPost, "/studio/start", token))
	otherToken, err := am.Issue(st, 1)
	if err != nil {
		t.Fatalf("issue second token: %v", err)
	}
	heartbeat := HeartbeatPresenceSession(st, am, testPresenceCodes)
	req := httptest.NewRequest(http.MethodPost, "/sessions/"+sessionID+"/heartbeat", nil)
	req.Header.Set("Authorization", "Bearer "+otherToken)
	req.SetPathValue("session_id", sessionID)
	rec := httptest.NewRecorder()
	heartbeat.ServeHTTP(rec, req)
	if rec.Code != http.StatusNotFound {
		t.Fatalf("other auth session must not heartbeat this session; got %d", rec.Code)
	}
}

func TestLegacyPresenceEndpointManagesOnlyStudioLease(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	handler := SetPresenceWithCodes(st, am, testPresenceCodes)

	startReq := httptest.NewRequest(http.MethodPut, "/presence", bytes.NewBufferString(`{"status":2}`))
	startReq.Header.Set("Authorization", "Bearer "+token)
	startRec := httptest.NewRecorder()
	handler.ServeHTTP(startRec, startReq)
	if startRec.Code != http.StatusOK {
		t.Fatalf("legacy Studio lease start failed: %d %s", startRec.Code, startRec.Body.String())
	}
	if got := getStoredPresence(t, st); got != 2 {
		t.Fatalf("legacy Studio lease should set in_studio, got=%d", got)
	}

	gameStart := StartGamePresenceSession(st, am, testPresenceCodes)
	gameReq := httptest.NewRequest(http.MethodPost, "/games/1/start", nil)
	gameReq.Header.Set("Authorization", "Bearer "+token)
	gameReq.SetPathValue("game_id", "1")
	gameRec := httptest.NewRecorder()
	gameStart.ServeHTTP(gameRec, gameReq)
	_ = presenceSessionID(t, gameRec)

	endReq := httptest.NewRequest(http.MethodPut, "/presence", bytes.NewBufferString(`{"status":1}`))
	endReq.Header.Set("Authorization", "Bearer "+token)
	endRec := httptest.NewRecorder()
	handler.ServeHTTP(endRec, endReq)
	if endRec.Code != http.StatusOK {
		t.Fatalf("legacy Studio lease release failed: %d %s", endRec.Code, endRec.Body.String())
	}
	if got := getStoredPresence(t, st); got != 3 {
		t.Fatalf("releasing Studio lease must preserve active game presence, got=%d; want 3", got)
	}
}

func TestDifferentBearerSessionsRemainIndependentOnLogout(t *testing.T) {
	st, am, studioToken := newPresenceTestFixture(t)
	gameToken, err := am.Issue(st, 1)
	if err != nil {
		t.Fatalf("issue second device token: %v", err)
	}

	studioStart := StartStudioPresenceSession(st, am, testPresenceCodes)
	_ = presenceSessionID(t, presenceRequest(t, studioStart, http.MethodPost, "/studio/start", studioToken))

	gameStart := StartGamePresenceSession(st, am, testPresenceCodes)
	gameReq := httptest.NewRequest(http.MethodPost, "/games/1/start", nil)
	gameReq.Header.Set("Authorization", "Bearer "+gameToken)
	gameReq.SetPathValue("game_id", "1")
	gameRec := httptest.NewRecorder()
	gameStart.ServeHTTP(gameRec, gameReq)
	_ = presenceSessionID(t, gameRec)
	if got := getStoredPresence(t, st); got != 3 {
		t.Fatalf("active game should take priority across devices, got=%d; want 3", got)
	}

	logout := Logout(st, am, testPresenceCodes)
	logoutRec := presenceRequest(t, logout, http.MethodPost, "/auth/logout", studioToken)
	if logoutRec.Code != http.StatusOK {
		t.Fatalf("Studio device logout failed: %d %s", logoutRec.Code, logoutRec.Body.String())
	}
	if got := getStoredPresence(t, st); got != 3 {
		t.Fatalf("logging out Studio device must preserve game activity on other device, got=%d; want 3", got)
	}
}

func TestActivitySessionHeartbeatRenewsLease(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	startStudio := StartStudioPresenceSession(st, am, testPresenceCodes)
	sessionID := presenceSessionID(t, presenceRequest(t, startStudio, http.MethodPost, "/studio/start", token))

	heartbeat := HeartbeatPresenceSession(st, am, testPresenceCodes)
	req := httptest.NewRequest(http.MethodPost, "/sessions/"+sessionID+"/heartbeat", nil)
	req.Header.Set("Authorization", "Bearer "+token)
	req.SetPathValue("session_id", sessionID)
	rec := httptest.NewRecorder()
	heartbeat.ServeHTTP(rec, req)
	if rec.Code != http.StatusOK {
		t.Fatalf("heartbeat failed: %d %s", rec.Code, rec.Body.String())
	}
	var response struct {
		Data struct {
			Presence int   `json:"presence"`
			Expires  int64 `json:"expires_at"`
		} `json:"data"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &response); err != nil {
		t.Fatalf("decode heartbeat response: %v", err)
	}
	if response.Data.Presence != 2 || response.Data.Expires <= time.Now().Unix() {
		t.Fatalf("heartbeat did not preserve/renew Studio lease: %+v", response.Data)
	}
}

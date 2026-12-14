package handlers

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"testing"
	"time"
)

func servePresencePath(handler http.HandlerFunc, method, path, token, key, value string) *httptest.ResponseRecorder {
	req := httptest.NewRequest(method, path, nil)
	if token != "" {
		req.Header.Set("Authorization", "Bearer "+token)
	}
	if key != "" {
		req.SetPathValue(key, value)
	}
	rec := httptest.NewRecorder()
	handler.ServeHTTP(rec, req)
	return rec
}

func responseData(t *testing.T, rec *httptest.ResponseRecorder) map[string]any {
	t.Helper()
	if rec.Code != http.StatusOK {
		t.Fatalf("expected HTTP 200, got %d: %s", rec.Code, rec.Body.String())
	}
	var response struct {
		OK   bool           `json:"ok"`
		Data map[string]any `json:"data"`
	}
	if err := json.Unmarshal(rec.Body.Bytes(), &response); err != nil {
		t.Fatalf("decode response: %v", err)
	}
	if !response.OK {
		t.Fatalf("endpoint returned ok=false: %s", rec.Body.String())
	}
	return response.Data
}

func TestPresenceReadEndpointsReconcileStateAndUseConfiguredCodes(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	codes := map[string]int{"online": 11, "in_studio": 22, "in_game": 33}
	if _, err := st.DB.Exec(
		`INSERT INTO user_settings(user_id,settings_json,updated_at) VALUES(1,?,?)`,
		`{"presence_visibility":"everyone","show_online_status":true}`,
		time.Now().Unix(),
	); err != nil {
		t.Fatalf("set public presence privacy: %v", err)
	}

	startGame := StartGamePresenceSession(st, am, codes)
	gameStart := httptest.NewRequest(http.MethodPost, "/games/1/start", nil)
	gameStart.Header.Set("Authorization", "Bearer "+token)
	gameStart.SetPathValue("game_id", "1")
	gameStartRec := httptest.NewRecorder()
	startGame.ServeHTTP(gameStartRec, gameStart)
	_ = presenceSessionID(t, gameStartRec)
	if got := getStoredPresence(t, st); got != codes["in_game"] {
		t.Fatalf("game session should use configured in_game code %d, got %d", codes["in_game"], got)
	}

	getUser := GetUser(st, am, codes)
	if got := responseData(t, servePresencePath(getUser, http.MethodGet, "/users/1", "", "id", "1"))["presence"]; got != float64(33) {
		t.Fatalf("public user summary should expose configured in_game code 33, got %#v", got)
	}

	getPublicProfile := GetUserProfile(st, am, codes)
	if got := responseData(t, servePresencePath(getPublicProfile, http.MethodGet, "/users/1/profile", "", "id", "1"))["presence"]; got != float64(33) {
		t.Fatalf("public profile should expose configured in_game code 33, got %#v", got)
	}

	getMyProfile := GetMyProfile(st, am, codes)
	if got := responseData(t, servePresencePath(getMyProfile, http.MethodGet, "/users/me/profile", token, "", ""))["presence"]; got != float64(33) {
		t.Fatalf("current user's profile should expose configured in_game code 33, got %#v", got)
	}

	getPresence := GetPresence(st, am, codes)
	presenceResponse := servePresencePath(getPresence, http.MethodGet, "/presence", "", "", "")
	if presenceResponse.Code != http.StatusOK {
		t.Fatalf("GET /presence failed: %d %s", presenceResponse.Code, presenceResponse.Body.String())
	}
	var presenceEnvelope struct {
		OK   bool `json:"ok"`
		Data []struct {
			UserID   int64 `json:"user_id"`
			Presence *int  `json:"presence"`
		} `json:"data"`
	}
	if err := json.Unmarshal(presenceResponse.Body.Bytes(), &presenceEnvelope); err != nil {
		t.Fatalf("decode GET /presence: %v", err)
	}
	if !presenceEnvelope.OK || len(presenceEnvelope.Data) != 1 || presenceEnvelope.Data[0].Presence == nil || *presenceEnvelope.Data[0].Presence != 33 {
		t.Fatalf("GET /presence returned unexpected state: %s", presenceResponse.Body.String())
	}

	// Reading presence must not wait for the background janitor to notice an
	// expired activity lease. The authenticated account session remains active,
	// so all read endpoints should immediately expose online (code 11).
	if _, err := st.DB.Exec(`UPDATE presence_sessions SET expires_at=? WHERE user_id=1`, time.Now().Add(-time.Second).Unix()); err != nil {
		t.Fatalf("expire game activity lease: %v", err)
	}
	if got := responseData(t, servePresencePath(getUser, http.MethodGet, "/users/1", "", "id", "1"))["presence"]; got != float64(11) {
		t.Fatalf("public user summary should reconcile to online code 11, got %#v", got)
	}
	if got := responseData(t, servePresencePath(getPublicProfile, http.MethodGet, "/users/1/profile", "", "id", "1"))["presence"]; got != float64(11) {
		t.Fatalf("public profile should reconcile to online code 11, got %#v", got)
	}
	if got := responseData(t, servePresencePath(getMyProfile, http.MethodGet, "/users/me/profile", token, "", ""))["presence"]; got != float64(11) {
		t.Fatalf("current user's profile should reconcile to online code 11, got %#v", got)
	}
	presenceResponse = servePresencePath(getPresence, http.MethodGet, "/presence", "", "", "")
	if presenceResponse.Code != http.StatusOK {
		t.Fatalf("GET /presence after lease expiry failed: %d %s", presenceResponse.Code, presenceResponse.Body.String())
	}
	if err := json.Unmarshal(presenceResponse.Body.Bytes(), &presenceEnvelope); err != nil {
		t.Fatalf("decode GET /presence after lease expiry: %v", err)
	}
	if len(presenceEnvelope.Data) != 1 || presenceEnvelope.Data[0].Presence == nil || *presenceEnvelope.Data[0].Presence != 11 {
		t.Fatalf("GET /presence did not reconcile expired lease: %s", presenceResponse.Body.String())
	}
}

func TestPresenceListAndPublicProfilesRespectPresencePrivacy(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	if _, err := st.DB.Exec(
		`INSERT INTO user_settings(user_id,settings_json,updated_at) VALUES(1,?,?)`,
		`{"presence_visibility":"friends","show_online_status":true}`,
		time.Now().Unix(),
	); err != nil {
		t.Fatalf("set friends-only presence privacy: %v", err)
	}
	if _, err := st.DB.Exec(
		`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`,
		"viewer", "viewer@example.test", "not-used", 0, time.Now().Unix(),
	); err != nil {
		t.Fatalf("insert viewer: %v", err)
	}
	viewerToken, err := am.Issue(st, 2)
	if err != nil {
		t.Fatalf("issue viewer token: %v", err)
	}

	getUser := GetUser(st, am, testPresenceCodes)
	anonymous := responseData(t, servePresencePath(getUser, http.MethodGet, "/users/1", "", "id", "1"))
	if _, exists := anonymous["presence"]; exists {
		t.Fatal("anonymous public user summary must hide friends-only presence")
	}

	getProfile := GetUserProfile(st, am, testPresenceCodes)
	viewer := responseData(t, servePresencePath(getProfile, http.MethodGet, "/users/1/profile", viewerToken, "id", "1"))
	if _, exists := viewer["presence"]; exists {
		t.Fatal("unrelated authenticated user must not see friends-only presence")
	}

	if _, err := st.DB.Exec(`INSERT INTO friends(user_id,friend_id,created_at) VALUES(2,1,?)`, time.Now().Unix()); err != nil {
		t.Fatalf("add friend relation: %v", err)
	}
	friend := responseData(t, servePresencePath(getProfile, http.MethodGet, "/users/1/profile", viewerToken, "id", "1"))
	if _, exists := friend["presence"]; !exists {
		t.Fatal("a friend should be able to see friends-only presence")
	}

	getPresence := GetPresence(st, am, testPresenceCodes)
	anonymousList := servePresencePath(getPresence, http.MethodGet, "/presence", "", "", "")
	if anonymousList.Code != http.StatusOK {
		t.Fatalf("anonymous GET /presence failed: %d %s", anonymousList.Code, anonymousList.Body.String())
	}
	var envelope struct {
		Data []map[string]any `json:"data"`
	}
	if err := json.Unmarshal(anonymousList.Body.Bytes(), &envelope); err != nil {
		t.Fatalf("decode anonymous presence list: %v", err)
	}
	for _, entry := range envelope.Data {
		if entry["user_id"] == float64(1) {
			if _, exists := entry["presence"]; exists {
				t.Fatal("anonymous global presence list must hide friends-only presence")
			}
		}
	}
}

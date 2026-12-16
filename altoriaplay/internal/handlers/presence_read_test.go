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

	startPlayer := StartPlayerPresenceSession(st, am, codes)
	_ = presenceSessionID(t, presenceRequest(t, startPlayer, http.MethodPost, "/player/start", token))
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
	// expired game lease. The Player app lease remains active, so all read
	// endpoints should immediately expose online (code 11).
	if _, err := st.DB.Exec(`UPDATE presence_sessions SET expires_at=? WHERE user_id=1 AND session_type='game'`, time.Now().Add(-time.Second).Unix()); err != nil {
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

func TestPresenceIsPublicByDefaultAndOwnerAlwaysSeesOwnStatus(t *testing.T) {
	st, am, ownerToken := newPresenceTestFixture(t)
	codes := map[string]int{"online": 110, "in_studio": 220, "in_game": 330}

	// A newly registered account has no explicit settings row. Public presence
	// is therefore visible by default, while users can still opt into friends
	// or nobody visibility later.
	startGame := StartGamePresenceSession(st, am, codes)
	gameReq := httptest.NewRequest(http.MethodPost, "/games/1/start", nil)
	gameReq.Header.Set("Authorization", "Bearer "+ownerToken)
	gameReq.SetPathValue("game_id", "1")
	gameRec := httptest.NewRecorder()
	startGame.ServeHTTP(gameRec, gameReq)
	_ = presenceSessionID(t, gameRec)

	publicProfile := GetUserProfile(st, am, codes)
	publicData := responseData(t, servePresencePath(publicProfile, http.MethodGet, "/users/1/profile", "", "id", "1"))
	if got := publicData["presence"]; got != float64(codes["in_game"]) {
		t.Fatalf("public profile should expose configured in_game code by default, got %#v", got)
	}

	myProfile := GetMyProfile(st, am, codes)
	myData := responseData(t, servePresencePath(myProfile, http.MethodGet, "/users/me/profile", ownerToken, "", ""))
	if got := myData["presence"]; got != float64(codes["in_game"]) {
		t.Fatalf("current user's profile should expose configured in_game code, got %#v", got)
	}

	presenceList := GetPresence(st, am, codes)
	listRec := servePresencePath(presenceList, http.MethodGet, "/presence", "", "", "")
	if listRec.Code != http.StatusOK {
		t.Fatalf("anonymous GET /presence failed: %d %s", listRec.Code, listRec.Body.String())
	}
	var envelope struct {
		Data []map[string]any `json:"data"`
	}
	if err := json.Unmarshal(listRec.Body.Bytes(), &envelope); err != nil {
		t.Fatalf("decode GET /presence: %v", err)
	}
	found := false
	for _, entry := range envelope.Data {
		if entry["user_id"] == float64(1) {
			found = true
			if got := entry["presence"]; got != float64(codes["in_game"]) {
				t.Fatalf("global presence should expose configured in_game code by default, got %#v", got)
			}
		}
	}
	if !found {
		t.Fatal("global presence list did not contain the account")
	}

	// Explicit privacy choices still apply to other viewers, but never hide
	// the status from the account owner.
	if _, err := st.DB.Exec(`INSERT INTO user_settings(user_id,settings_json,updated_at) VALUES(1,?,?)`, `{"presence_visibility":"nobody","show_online_status":false}`, time.Now().Unix()); err != nil {
		t.Fatalf("set private presence: %v", err)
	}
	privatePublicData := responseData(t, servePresencePath(publicProfile, http.MethodGet, "/users/1/profile", "", "id", "1"))
	if _, exists := privatePublicData["presence"]; exists {
		t.Fatal("anonymous public profile must respect explicit nobody visibility")
	}
	privateMyData := responseData(t, servePresencePath(myProfile, http.MethodGet, "/users/me/profile", ownerToken, "", ""))
	if got := privateMyData["presence"]; got != float64(codes["in_game"]) {
		t.Fatalf("owner should still see configured in_game code with private visibility, got %#v", got)
	}
}

func TestPresenceListAndPublicProfilesRespectPresencePrivacy(t *testing.T) {
	st, am, ownerToken := newPresenceTestFixture(t)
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

	// The owner can always see their own presence, even when it is hidden from
	// other viewers by the privacy settings.
	if _, err := st.DB.Exec(`UPDATE user_settings SET settings_json=?,updated_at=? WHERE user_id=1`, `{"presence_visibility":"nobody","show_online_status":false}`, time.Now().Unix()); err != nil {
		t.Fatalf("hide owner's presence from other viewers: %v", err)
	}
	ownerList := servePresencePath(getPresence, http.MethodGet, "/presence", ownerToken, "", "")
	if ownerList.Code != http.StatusOK {
		t.Fatalf("owner GET /presence failed: %d %s", ownerList.Code, ownerList.Body.String())
	}
	if err := json.Unmarshal(ownerList.Body.Bytes(), &envelope); err != nil {
		t.Fatalf("decode owner presence list: %v", err)
	}
	foundOwnPresence := false
	for _, entry := range envelope.Data {
		if entry["user_id"] == float64(1) {
			_, foundOwnPresence = entry["presence"]
		}
	}
	if !foundOwnPresence {
		t.Fatal("authenticated owner must always see their own presence in GET /presence")
	}
}

func TestAuthMeReconcilesPresenceWithConfiguredCodes(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	codes := map[string]int{"online": 110, "in_studio": 220, "in_game": 330}

	startPlayer := StartPlayerPresenceSession(st, am, codes)
	_ = presenceSessionID(t, presenceRequest(t, startPlayer, http.MethodPost, "/player/start", token))
	startGame := StartGamePresenceSession(st, am, codes)
	gameReq := httptest.NewRequest(http.MethodPost, "/games/1/start", nil)
	gameReq.Header.Set("Authorization", "Bearer "+token)
	gameReq.SetPathValue("game_id", "1")
	gameRec := httptest.NewRecorder()
	startGame.ServeHTTP(gameRec, gameReq)
	_ = presenceSessionID(t, gameRec)

	me := Me(st, am, codes)
	readMe := func() int {
		t.Helper()
		rec := presenceRequest(t, me, http.MethodGet, "/auth/me", token)
		if rec.Code != http.StatusOK {
			t.Fatalf("GET /auth/me failed: %d %s", rec.Code, rec.Body.String())
		}
		var envelope struct {
			OK   bool `json:"ok"`
			Data struct {
				Presence int `json:"presence"`
			} `json:"data"`
		}
		if err := json.Unmarshal(rec.Body.Bytes(), &envelope); err != nil {
			t.Fatalf("decode GET /auth/me: %v", err)
		}
		if !envelope.OK {
			t.Fatalf("GET /auth/me returned ok=false: %s", rec.Body.String())
		}
		return envelope.Data.Presence
	}

	if got := readMe(); got != codes["in_game"] {
		t.Fatalf("GET /auth/me should expose configured in_game code %d, got %d", codes["in_game"], got)
	}
	if _, err := st.DB.Exec(`UPDATE presence_sessions SET expires_at=? WHERE user_id=1 AND session_type='game'`, time.Now().Add(-time.Second).Unix()); err != nil {
		t.Fatalf("expire game activity lease: %v", err)
	}
	if got := readMe(); got != codes["online"] {
		t.Fatalf("GET /auth/me should reconcile to configured online code %d, got %d", codes["online"], got)
	}
}

func TestFriendsListReconcilesPresenceAndRespectsFriendPrivacy(t *testing.T) {
	st, am, viewerToken := newPresenceTestFixture(t)
	codes := map[string]int{"online": 110, "in_studio": 220, "in_game": 330}

	if _, err := st.DB.Exec(
		`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`,
		"friend_user", "friend@example.test", "not-used", 0, time.Now().Unix(),
	); err != nil {
		t.Fatalf("insert friend user: %v", err)
	}
	if _, err := st.DB.Exec(`INSERT INTO friends(user_id,friend_id,created_at) VALUES(1,2,?),(2,1,?)`, time.Now().Unix(), time.Now().Unix()); err != nil {
		t.Fatalf("create friendship: %v", err)
	}
	if _, err := st.DB.Exec(
		`INSERT INTO user_settings(user_id,settings_json,updated_at) VALUES(2,?,?)`,
		`{"presence_visibility":"friends","show_online_status":true}`,
		time.Now().Unix(),
	); err != nil {
		t.Fatalf("set friend presence privacy: %v", err)
	}
	friendToken, err := am.Issue(st, 2)
	if err != nil {
		t.Fatalf("issue friend token: %v", err)
	}

	startPlayer := StartPlayerPresenceSession(st, am, codes)
	_ = presenceSessionID(t, presenceRequest(t, startPlayer, http.MethodPost, "/player/start", friendToken))
	startGame := StartGamePresenceSession(st, am, codes)
	gameReq := httptest.NewRequest(http.MethodPost, "/games/1/start", nil)
	gameReq.Header.Set("Authorization", "Bearer "+friendToken)
	gameReq.SetPathValue("game_id", "1")
	gameRec := httptest.NewRecorder()
	startGame.ServeHTTP(gameRec, gameReq)
	_ = presenceSessionID(t, gameRec)

	list := ListFriends(st, am, codes)
	readFriendPresence := func() (int, bool) {
		t.Helper()
		rec := presenceRequest(t, list, http.MethodGet, "/friends", viewerToken)
		if rec.Code != http.StatusOK {
			t.Fatalf("GET /friends failed: %d %s", rec.Code, rec.Body.String())
		}
		var envelope struct {
			OK   bool             `json:"ok"`
			Data []map[string]any `json:"data"`
		}
		if err := json.Unmarshal(rec.Body.Bytes(), &envelope); err != nil {
			t.Fatalf("decode GET /friends: %v", err)
		}
		if !envelope.OK {
			t.Fatalf("GET /friends returned ok=false: %s", rec.Body.String())
		}
		for _, friend := range envelope.Data {
			if friend["id"] == float64(2) {
				presence, exists := friend["presence"]
				if !exists {
					return 0, false
				}
				return int(presence.(float64)), true
			}
		}
		t.Fatal("friend user 2 was not returned by GET /friends")
		return 0, false
	}

	if got, exists := readFriendPresence(); !exists || got != codes["in_game"] {
		t.Fatalf("friend list should expose configured in_game code %d, got %d (present=%v)", codes["in_game"], got, exists)
	}
	if _, err := st.DB.Exec(`UPDATE presence_sessions SET expires_at=? WHERE user_id=2 AND session_type='game'`, time.Now().Add(-time.Second).Unix()); err != nil {
		t.Fatalf("expire friend's game activity lease: %v", err)
	}
	if got, exists := readFriendPresence(); !exists || got != codes["online"] {
		t.Fatalf("friend list should reconcile to configured online code %d, got %d (present=%v)", codes["online"], got, exists)
	}
	if _, err := st.DB.Exec(`UPDATE user_settings SET settings_json=?,updated_at=? WHERE user_id=2`, `{"presence_visibility":"nobody","show_online_status":true}`, time.Now().Unix()); err != nil {
		t.Fatalf("hide friend's presence: %v", err)
	}
	if _, exists := readFriendPresence(); exists {
		t.Fatal("friend list must hide presence when the friend sets presence_visibility=nobody")
	}
}

func TestExtendedProfileFriendsIncludePrivacyFilteredPresence(t *testing.T) {
	st, am, viewerToken := newPresenceTestFixture(t)
	codes := map[string]int{"online": 110, "in_studio": 220, "in_game": 330}
	if _, err := st.DB.Exec(
		`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`,
		"profile_friend", "profile-friend@example.test", "not-used", 0, time.Now().Unix(),
	); err != nil {
		t.Fatalf("insert profile friend: %v", err)
	}
	if _, err := st.DB.Exec(`INSERT INTO friends(user_id,friend_id,created_at) VALUES(1,2,?),(2,1,?)`, time.Now().Unix(), time.Now().Unix()); err != nil {
		t.Fatalf("create profile friendship: %v", err)
	}
	if _, err := st.DB.Exec(
		`INSERT INTO user_settings(user_id,settings_json,updated_at) VALUES(2,?,?)`,
		`{"presence_visibility":"friends","show_online_status":true}`,
		time.Now().Unix(),
	); err != nil {
		t.Fatalf("set profile friend presence privacy: %v", err)
	}
	friendToken, err := am.Issue(st, 2)
	if err != nil {
		t.Fatalf("issue profile friend token: %v", err)
	}
	startGame := StartGamePresenceSession(st, am, codes)
	gameReq := httptest.NewRequest(http.MethodPost, "/games/1/start", nil)
	gameReq.Header.Set("Authorization", "Bearer "+friendToken)
	gameReq.SetPathValue("game_id", "1")
	gameRec := httptest.NewRecorder()
	startGame.ServeHTTP(gameRec, gameReq)
	_ = presenceSessionID(t, gameRec)

	profile := GetMyProfile(st, am, codes)
	rec := presenceRequest(t, profile, http.MethodGet, "/users/me/profile", viewerToken)
	data := responseData(t, rec)
	friends, ok := data["friends"].([]any)
	if !ok || len(friends) != 1 {
		t.Fatalf("expected one friend in extended profile, got %#v", data["friends"])
	}
	friend, ok := friends[0].(map[string]any)
	if !ok {
		t.Fatalf("unexpected friend entry: %#v", friends[0])
	}
	if got := friend["presence"]; got != float64(codes["in_game"]) {
		t.Fatalf("extended profile should include configured in_game presence %d for visible friend, got %#v", codes["in_game"], got)
	}

	if _, err := st.DB.Exec(`UPDATE user_settings SET settings_json=?,updated_at=? WHERE user_id=2`, `{"presence_visibility":"nobody","show_online_status":true}`, time.Now().Unix()); err != nil {
		t.Fatalf("hide profile friend's presence: %v", err)
	}
	rec = presenceRequest(t, profile, http.MethodGet, "/users/me/profile", viewerToken)
	data = responseData(t, rec)
	friends = data["friends"].([]any)
	friend = friends[0].(map[string]any)
	if _, exists := friend["presence"]; exists {
		t.Fatal("extended profile must hide friend presence when presence_visibility=nobody")
	}
}

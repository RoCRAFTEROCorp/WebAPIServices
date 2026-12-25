package handlers

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"testing"
	"time"
)

func TestSearchPublicUsersHonorsDiscoveryVisibility(t *testing.T) {
	st, am, viewerToken := newPresenceTestFixture(t)
	now := time.Now().Unix()
	for _, user := range []struct {
		username string
		settings string
	}{
		{username: "target_friend", settings: `{"profile_search_visibility":"friends"}`},
		{username: "target_hidden", settings: `{"profile_search_visibility":"nobody"}`},
		{username: "target_public", settings: `{"profile_search_visibility":"public"}`},
	} {
		if _, err := st.DB.Exec(`INSERT INTO users(username,email,password_hash,created_at) VALUES(?,?,?,?)`, user.username, user.username+"@example.test", "unused", now); err != nil {
			t.Fatalf("insert %s: %v", user.username, err)
		}
		if user.settings != "" {
			if _, err := st.DB.Exec(`INSERT INTO user_settings(user_id,settings_json,updated_at) VALUES((SELECT id FROM users WHERE username=?),?,?)`, user.username, user.settings, now); err != nil {
				t.Fatalf("insert settings for %s: %v", user.username, err)
			}
		}
	}
	if _, err := st.DB.Exec(`INSERT INTO friends(user_id,friend_id,created_at) VALUES(1,(SELECT id FROM users WHERE username='target_friend'),?)`, now); err != nil {
		t.Fatalf("create friend relationship: %v", err)
	}

	handler := SearchPublicUsers(st, am)
	call := func(token string) []string {
		req := httptest.NewRequest(http.MethodGet, "/users/search?query=target", nil)
		if token != "" {
			req.Header.Set("Authorization", "Bearer "+token)
		}
		rec := httptest.NewRecorder()
		handler.ServeHTTP(rec, req)
		if rec.Code != http.StatusOK {
			t.Fatalf("search failed: %d %s", rec.Code, rec.Body.String())
		}
		var response struct {
			Data struct {
				Users []struct {
					Username string `json:"username"`
				} `json:"users"`
			} `json:"data"`
		}
		if err := json.Unmarshal(rec.Body.Bytes(), &response); err != nil {
			t.Fatalf("decode search response: %v", err)
		}
		got := make([]string, 0, len(response.Data.Users))
		for _, user := range response.Data.Users {
			got = append(got, user.Username)
		}
		return got
	}

	anonymous := call("")
	if len(anonymous) != 1 || anonymous[0] != "target_public" {
		t.Fatalf("anonymous discovery should expose only public profiles, got %v", anonymous)
	}
	withViewer := call(viewerToken)
	if len(withViewer) != 2 || withViewer[0] != "target_friend" || withViewer[1] != "target_public" {
		t.Fatalf("friend discovery should expose friend and public profiles, got %v", withViewer)
	}
}

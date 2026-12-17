package handlers

import (
	"encoding/json"
	"net/http"
	"testing"
	"time"
)

func TestExtendedProfilesIncludeJoinedGroupsAndRespectPrivacy(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)

	now := time.Now().Unix()
	for _, group := range []struct {
		id          int64
		name        string
		description string
		role        string
		iconURL     string
		coverURL    string
	}{
		{id: 101, name: "Alpha Builders", description: "Build together", role: "owner", iconURL: "/media/groups/101/icon.png"},
		{id: 102, name: "Beta Explorers", description: "Explore worlds", role: "member", coverURL: "/media/groups/102/cover.png"},
	} {
		if _, err := st.DB.Exec(
			`INSERT INTO groups(id,name,description,owner_id,config_json,created_at,icon_url,cover_url) VALUES(?,?,?,?,?,?,?,?)`,
			group.id, group.name, group.description, 1, `{"join_policy":"open"}`, now, group.iconURL, group.coverURL,
		); err != nil {
			t.Fatalf("insert group %q: %v", group.name, err)
		}
		if _, err := st.DB.Exec(
			`INSERT INTO group_members(group_id,user_id,role) VALUES(?,?,?)`,
			group.id, 1, group.role,
		); err != nil {
			t.Fatalf("insert membership for group %q: %v", group.name, err)
		}
	}

	if _, err := st.DB.Exec(
		`INSERT INTO user_settings(user_id,settings_json,updated_at) VALUES(1,?,?)`,
		`{"groups_visibility":"public","activity_visibility":"everyone"}`, now,
	); err != nil {
		t.Fatalf("set public profile visibility: %v", err)
	}

	publicProfileHandler := GetUserProfile(st, am)
	publicProfile := responseData(t, servePresencePath(
		publicProfileHandler, http.MethodGet, "/altoriaplay-service/users/1/profile", "", "id", "1",
	))
	assertProfileGroups(t, publicProfile, 2)
	if stats, ok := publicProfile["statistics"].(map[string]any); !ok || stats["groups"] != float64(2) {
		t.Fatalf("public profile should expose visible group statistics; got %#v", publicProfile["statistics"])
	}

	// The profile privacy setting hides joined groups from other viewers, but
	// the account owner must still be able to see their own memberships.
	if _, err := st.DB.Exec(
		`UPDATE user_settings SET settings_json=?,updated_at=? WHERE user_id=1`,
		`{"groups_visibility":"nobody","activity_visibility":"everyone"}`, now,
	); err != nil {
		t.Fatalf("make joined groups private: %v", err)
	}
	privatePublicProfile := responseData(t, servePresencePath(
		publicProfileHandler, http.MethodGet, "/altoriaplay-service/users/1/profile", "", "id", "1",
	))
	if _, exists := privatePublicProfile["groups"]; exists {
		t.Fatalf("public profile must omit groups when groups_visibility is nobody: %#v", privatePublicProfile["groups"])
	}
	if stats, ok := privatePublicProfile["statistics"].(map[string]any); ok {
		if _, exists := stats["groups"]; exists {
			t.Fatalf("public profile must omit group count when groups_visibility is nobody: %#v", stats)
		}
	}

	myProfileHandler := GetMyProfile(st, am)
	myProfile := responseData(t, servePresencePath(
		myProfileHandler, http.MethodGet, "/altoriaplay-service/users/me/profile", token, "", "",
	))
	assertProfileGroups(t, myProfile, 2)
	if stats, ok := myProfile["statistics"].(map[string]any); !ok || stats["groups"] != float64(2) {
		t.Fatalf("owner profile should expose own group statistics even when private; got %#v", myProfile["statistics"])
	}

	// The new field is intentionally limited to the two extended-profile APIs.
	compactUserHandler := GetUser(st, am)
	compactUser := responseData(t, servePresencePath(
		compactUserHandler, http.MethodGet, "/altoriaplay-service/users/1", "", "id", "1",
	))
	if _, exists := compactUser["groups"]; exists {
		t.Fatal("compact GET /users/{id} response must remain unchanged")
	}

	unauthenticated := servePresencePath(myProfileHandler, http.MethodGet, "/altoriaplay-service/users/me/profile", "", "", "")
	if unauthenticated.Code != http.StatusUnauthorized {
		t.Fatalf("GET /users/me/profile without authentication returned %d, want 401", unauthenticated.Code)
	}
}

func assertProfileGroups(t *testing.T, profile map[string]any, wantCount int) {
	t.Helper()
	rawGroups, ok := profile["groups"]
	if !ok {
		t.Fatalf("extended profile is missing the groups field: %#v", profile)
	}
	groups, ok := rawGroups.([]any)
	if !ok {
		t.Fatalf("profile groups have type %T, want an array", rawGroups)
	}
	if len(groups) != wantCount {
		t.Fatalf("profile returned %d groups, want %d: %#v", len(groups), wantCount, groups)
	}
	first, ok := groups[0].(map[string]any)
	if !ok {
		t.Fatalf("first group has type %T, want an object", groups[0])
	}
	if first["name"] != "Alpha Builders" || first["role"] != "owner" {
		t.Fatalf("first group should include group metadata and membership role: %#v", first)
	}
	if first["icon_url"] != "/media/groups/101/icon.png" {
		t.Fatalf("first group icon URL was not returned: %#v", first["icon_url"])
	}
	if _, ok := first["config"].(map[string]any); !ok {
		t.Fatalf("first group config should be decoded JSON: %#v", first["config"])
	}

	// Confirm that the response remains valid JSON with an ordinary groups array.
	encoded, err := json.Marshal(profile["groups"])
	if err != nil {
		t.Fatalf("marshal profile groups: %v", err)
	}
	var decoded []map[string]any
	if err := json.Unmarshal(encoded, &decoded); err != nil || len(decoded) != wantCount {
		t.Fatalf("profile groups are not a JSON array: %s (%v)", encoded, err)
	}
}

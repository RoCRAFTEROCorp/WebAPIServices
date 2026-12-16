package handlers

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

type groupContentFixture struct {
	store    *store.Store
	auth     *auth.Manager
	groupID  int64
	ownerID  int64
	memberID int64
	owner    string
	member   string
}

func newGroupContentFixture(t *testing.T) groupContentFixture {
	t.Helper()
	st, err := store.OpenWithConfig(store.DatabaseConfig{Driver: "sqlite", DSN: filepath.Join(t.TempDir(), "group-content.db"), MaxOpenConns: 1})
	if err != nil {
		t.Fatalf("open test store: %v", err)
	}
	t.Cleanup(func() { _ = st.Close() })
	now := time.Now().Unix()
	insertUser := func(username string) int64 {
		t.Helper()
		res, err := st.DB.Exec(`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`, username, username+"@example.test", "unused", 0, now)
		if err != nil {
			t.Fatalf("insert user %s: %v", username, err)
		}
		id, err := res.LastInsertId()
		if err != nil {
			t.Fatalf("read user id: %v", err)
		}
		return id
	}
	ownerID := insertUser("wall-owner")
	memberID := insertUser("wall-member")
	group, err := st.DB.Exec(`INSERT INTO groups(name,description,owner_id,config_json,created_at,icon_url,cover_url) VALUES(?,?,?,?,?,?,?)`, "Content Group", "test", ownerID, `{"join_policy":"open","max_members":50}`, now, "", "")
	if err != nil {
		t.Fatalf("insert group: %v", err)
	}
	groupID, err := group.LastInsertId()
	if err != nil {
		t.Fatalf("read group id: %v", err)
	}
	for _, row := range []struct {
		userID int64
		role   string
	}{{ownerID, "owner"}, {memberID, "member"}} {
		if _, err := st.DB.Exec(`INSERT INTO group_members(group_id,user_id,role) VALUES(?,?,?)`, groupID, row.userID, row.role); err != nil {
			t.Fatalf("insert group member: %v", err)
		}
	}
	if _, err := st.DB.Exec(`INSERT INTO group_roles(group_id,name,permissions_json,position,created_at) VALUES(?,?,?,?,?)`, groupID, "member", `{"manage_messages":false}`, 3, now); err != nil {
		t.Fatalf("insert member role: %v", err)
	}
	manager := auth.New(time.Hour)
	ownerToken, err := manager.Issue(st, ownerID)
	if err != nil {
		t.Fatalf("issue owner token: %v", err)
	}
	memberToken, err := manager.Issue(st, memberID)
	if err != nil {
		t.Fatalf("issue member token: %v", err)
	}
	return groupContentFixture{store: st, auth: manager, groupID: groupID, ownerID: ownerID, memberID: memberID, owner: ownerToken, member: memberToken}
}

func groupContentRequest(handler http.HandlerFunc, method, path, token, body string, groupID int64) *httptest.ResponseRecorder {
	req := httptest.NewRequest(method, path, strings.NewReader(body))
	if token != "" {
		req.Header.Set("Authorization", "Bearer "+token)
	}
	if body != "" {
		req.Header.Set("Content-Type", "application/json")
	}
	req.SetPathValue("id", strconv.FormatInt(groupID, 10))
	response := httptest.NewRecorder()
	handler.ServeHTTP(response, req)
	return response
}

func TestGroupWallRequiresMembershipAndPersistsPosts(t *testing.T) {
	f := newGroupContentFixture(t)
	create := groupContentRequest(GroupWall(f.store, f.auth), http.MethodPost, "/groups/1/wall", f.owner, `{"body":"Welcome to the group"}`, f.groupID)
	if create.Code != http.StatusOK {
		t.Fatalf("owner wall post returned %d: %s", create.Code, create.Body.String())
	}
	var created struct {
		Data struct {
			ID int64 `json:"id"`
		} `json:"data"`
	}
	if err := json.Unmarshal(create.Body.Bytes(), &created); err != nil || created.Data.ID <= 0 {
		t.Fatalf("invalid wall post response: %s (%v)", create.Body.String(), err)
	}

	list := groupContentRequest(GroupWall(f.store, f.auth), http.MethodGet, "/groups/1/wall", "", "", f.groupID)
	if list.Code != http.StatusOK {
		t.Fatalf("wall list returned %d: %s", list.Code, list.Body.String())
	}
	var posts struct {
		Data []struct {
			ID     int64  `json:"id"`
			Body   string `json:"body"`
			Author struct {
				Username string `json:"username"`
			} `json:"author"`
		} `json:"data"`
	}
	if err := json.Unmarshal(list.Body.Bytes(), &posts); err != nil {
		t.Fatal(err)
	}
	if len(posts.Data) != 1 || posts.Data[0].ID != created.Data.ID || posts.Data[0].Body != "Welcome to the group" || posts.Data[0].Author.Username != "wall-owner" {
		t.Fatalf("unexpected wall result: %#v", posts.Data)
	}

	// The authenticated member check is also exercised by a known account that
	// is not in this group.
	res, err := f.store.DB.Exec(`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`, "wall-outsider", "wall-outsider@example.test", "unused", 0, time.Now().Unix())
	if err != nil {
		t.Fatal(err)
	}
	outsiderID, _ := res.LastInsertId()
	outsiderToken, err := f.auth.Issue(f.store, outsiderID)
	if err != nil {
		t.Fatal(err)
	}
	denied := groupContentRequest(GroupWall(f.store, f.auth), http.MethodPost, "/groups/1/wall", outsiderToken, `{"body":"Not a member"}`, f.groupID)
	if denied.Code != http.StatusForbidden {
		t.Fatalf("non-member wall post returned %d: %s", denied.Code, denied.Body.String())
	}
}

func TestGroupAnnouncementsRequireManageMessagesAndPersist(t *testing.T) {
	f := newGroupContentFixture(t)
	handler := GroupAnnouncements(f.store, f.auth)
	denied := groupContentRequest(handler, http.MethodPost, "/groups/1/announcements", f.member, `{"title":"Update","body":"New rules"}`, f.groupID)
	if denied.Code != http.StatusForbidden {
		t.Fatalf("member without manage_messages returned %d: %s", denied.Code, denied.Body.String())
	}

	// Promote the member's role by granting only the announcement permission.
	if _, err := f.store.DB.Exec(`UPDATE group_members SET role='moderator' WHERE group_id=? AND user_id=?`, f.groupID, f.memberID); err != nil {
		t.Fatal(err)
	}
	if _, err := f.store.DB.Exec(`INSERT INTO group_roles(group_id,name,permissions_json,position,created_at) VALUES(?,?,?,?,?)`, f.groupID, "moderator", `{"manage_messages":true}`, 2, time.Now().Unix()); err != nil {
		t.Fatal(err)
	}
	created := groupContentRequest(handler, http.MethodPost, "/groups/1/announcements", f.member, `{"title":"Maintenance","body":"Servers restart tonight."}`, f.groupID)
	if created.Code != http.StatusOK {
		t.Fatalf("moderator announcement returned %d: %s", created.Code, created.Body.String())
	}
	list := groupContentRequest(handler, http.MethodGet, "/groups/1/announcements", "", "", f.groupID)
	if list.Code != http.StatusOK {
		t.Fatalf("announcement list returned %d: %s", list.Code, list.Body.String())
	}
	var response struct {
		Data []struct {
			Title  string `json:"title"`
			Body   string `json:"body"`
			Author struct {
				Username string `json:"username"`
			} `json:"author"`
		} `json:"data"`
	}
	if err := json.Unmarshal(list.Body.Bytes(), &response); err != nil {
		t.Fatal(err)
	}
	if len(response.Data) != 1 || response.Data[0].Title != "Maintenance" || response.Data[0].Body != "Servers restart tonight." || response.Data[0].Author.Username != "wall-member" {
		t.Fatalf("unexpected announcements: %#v", response.Data)
	}
}

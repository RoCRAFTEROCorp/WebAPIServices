package handlers

import (
	"net/http"
	"testing"
	"time"
)

func TestPublicProfileExposesViewerSpecificFriendshipStatus(t *testing.T) {
	st, am, token := newPresenceTestFixture(t)
	now := time.Now().Unix()
	if _, err := st.DB.Exec(
		`INSERT INTO users(username,email,password_hash,presence,created_at) VALUES(?,?,?,?,?)`,
		"profile_target", "target@example.test", "not-used", 0, now,
	); err != nil {
		t.Fatalf("insert target user: %v", err)
	}

	handler := GetUserProfile(st, am)
	getStatus := func() map[string]any {
		t.Helper()
		return responseData(t, servePresencePath(
			handler, http.MethodGet, "/altoriaplay-service/users/2/profile", token, "id", "2",
		))
	}

	profile := getStatus()
	if got := profile["friendship_status"]; got != "none" {
		t.Fatalf("initial friendship status = %#v, want none", got)
	}

	requestResult, err := st.DB.Exec(
		`INSERT INTO friend_requests(from_user_id,to_user_id,status,created_at) VALUES(1,2,'pending',?)`, now,
	)
	if err != nil {
		t.Fatalf("insert outgoing request: %v", err)
	}
	requestID, err := requestResult.LastInsertId()
	if err != nil {
		t.Fatalf("read outgoing request ID: %v", err)
	}
	profile = getStatus()
	if got := profile["friendship_status"]; got != "outgoing_pending" {
		t.Fatalf("outgoing friendship status = %#v, want outgoing_pending", got)
	}
	if got := profile["friend_request_id"]; got != float64(requestID) {
		t.Fatalf("outgoing request ID = %#v, want %d", got, requestID)
	}

	if _, err := st.DB.Exec(`UPDATE friend_requests SET status='declined' WHERE id=?`, requestID); err != nil {
		t.Fatalf("close outgoing request: %v", err)
	}
	incomingResult, err := st.DB.Exec(
		`INSERT INTO friend_requests(from_user_id,to_user_id,status,created_at) VALUES(2,1,'pending',?)`, now,
	)
	if err != nil {
		t.Fatalf("insert incoming request: %v", err)
	}
	incomingID, err := incomingResult.LastInsertId()
	if err != nil {
		t.Fatalf("read incoming request ID: %v", err)
	}
	profile = getStatus()
	if got := profile["friendship_status"]; got != "incoming_pending" {
		t.Fatalf("incoming friendship status = %#v, want incoming_pending", got)
	}
	if got := profile["friend_request_id"]; got != float64(incomingID) {
		t.Fatalf("incoming request ID = %#v, want %d", got, incomingID)
	}

	if _, err := st.DB.Exec(`UPDATE friend_requests SET status='accepted' WHERE id=?`, incomingID); err != nil {
		t.Fatalf("accept incoming request: %v", err)
	}
	if _, err := st.DB.Exec(`INSERT INTO friends(user_id,friend_id,created_at) VALUES(1,2,?)`, now); err != nil {
		t.Fatalf("insert viewer friendship: %v", err)
	}
	if _, err := st.DB.Exec(`INSERT INTO friends(user_id,friend_id,created_at) VALUES(2,1,?)`, now); err != nil {
		t.Fatalf("insert reciprocal friendship: %v", err)
	}
	profile = getStatus()
	if got := profile["friendship_status"]; got != "friends" {
		t.Fatalf("accepted friendship status = %#v, want friends", got)
	}

	// Relationship information must never be exposed to anonymous visitors.
	anonymous := responseData(t, servePresencePath(
		handler, http.MethodGet, "/altoriaplay-service/users/2/profile", "", "id", "2",
	))
	if _, exists := anonymous["friendship_status"]; exists {
		t.Fatalf("anonymous profile unexpectedly contains viewer-specific friendship status: %#v", anonymous["friendship_status"])
	}
}

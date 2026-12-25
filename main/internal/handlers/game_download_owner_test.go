package handlers

import (
	"fmt"
	"net/http"
	"net/http/httptest"
	"testing"
	"time"
)

func performGameDownload(stHandler http.Handler, gameID int64, token string) *httptest.ResponseRecorder {
	req := httptest.NewRequest(http.MethodGet, fmt.Sprintf("/altoriaplay-service/games/%d/download", gameID), nil)
	req.SetPathValue("id", fmt.Sprint(gameID))
	if token != "" {
		req.Header.Set("Authorization", "Bearer "+token)
	}
	rec := httptest.NewRecorder()
	stHandler.ServeHTTP(rec, req)
	return rec
}

func TestDownloadGameIsOwnerOnlyForPublishedAndUnpublishedGames(t *testing.T) {
	st, manager, ownerID, ownerToken := newAssetUploadTestContext(t)

	otherResult, err := st.DB.Exec(
		`INSERT INTO users(username,email,password_hash,created_at) VALUES(?,?,?,?)`,
		"game-download-other", "game-download-other@example.test", "test-hash", time.Now().Unix(),
	)
	if err != nil {
		t.Fatalf("insert non-owner user: %v", err)
	}
	otherID, err := otherResult.LastInsertId()
	if err != nil {
		t.Fatalf("get non-owner id: %v", err)
	}
	otherToken, err := manager.Issue(st, otherID)
	if err != nil {
		t.Fatalf("issue non-owner session: %v", err)
	}

	insertGame := func(name string, published bool) (int64, []byte) {
		t.Helper()
		blob := []byte("ATPF-project-" + name)
		result, insertErr := st.DB.Exec(
			`INSERT INTO games(owner_id,name,description,published,atpf_blob,created_at,updated_at) VALUES(?,?,?,?,?,?,?)`,
			ownerID, name, "owner-only source download test", published, blob, time.Now().Unix(), time.Now().Unix(),
		)
		if insertErr != nil {
			t.Fatalf("insert %s game: %v", name, insertErr)
		}
		id, idErr := result.LastInsertId()
		if idErr != nil {
			t.Fatalf("get %s game id: %v", name, idErr)
		}
		return id, blob
	}

	publishedID, publishedBlob := insertGame("published", true)
	draftID, draftBlob := insertGame("draft", false)
	handler := DownloadGame(st, manager)

	for _, tc := range []struct {
		name       string
		id         int64
		token      string
		wantStatus int
		wantBody   string
	}{
		{"anonymous published download", publishedID, "", http.StatusUnauthorized, ""},
		{"anonymous draft download", draftID, "", http.StatusUnauthorized, ""},
		{"non-owner published download", publishedID, otherToken, http.StatusNotFound, ""},
		{"non-owner draft download", draftID, otherToken, http.StatusNotFound, ""},
		{"owner published download", publishedID, ownerToken, http.StatusOK, string(publishedBlob)},
		{"owner draft download", draftID, ownerToken, http.StatusOK, string(draftBlob)},
	} {
		t.Run(tc.name, func(t *testing.T) {
			response := performGameDownload(handler, tc.id, tc.token)
			if response.Code != tc.wantStatus {
				t.Fatalf("download returned HTTP %d, want %d: %s", response.Code, tc.wantStatus, response.Body.String())
			}
			if tc.wantBody != "" && response.Body.String() != tc.wantBody {
				t.Fatalf("download body = %q, want %q", response.Body.String(), tc.wantBody)
			}
			if response.Code == http.StatusOK {
				if got := response.Header().Get("Content-Type"); got != "application/atpf" {
					t.Fatalf("Content-Type = %q, want application/atpf", got)
				}
				if got := response.Header().Get("Content-Disposition"); got != `attachment; filename="place.atpf"` {
					t.Fatalf("Content-Disposition = %q", got)
				}
			}
		})
	}
}

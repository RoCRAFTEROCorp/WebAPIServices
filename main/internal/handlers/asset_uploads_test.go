package handlers

import (
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func newAssetUploadTestContext(t *testing.T) (*store.Store, *auth.Manager, int64, string) {
	t.Helper()
	st, err := store.OpenWithConfig(store.DatabaseConfig{Driver: "sqlite", DSN: ":memory:", MaxOpenConns: 1})
	if err != nil {
		t.Fatalf("open test store: %v", err)
	}
	t.Cleanup(func() { _ = st.Close() })
	result, err := st.DB.Exec(`INSERT INTO users(username,email,password_hash,created_at) VALUES(?,?,?,?)`, "asset-owner", "asset-owner@example.test", "test-hash", time.Now().Unix())
	if err != nil {
		t.Fatalf("insert owner: %v", err)
	}
	ownerID, err := result.LastInsertId()
	if err != nil {
		t.Fatalf("read owner id: %v", err)
	}
	manager := auth.New(time.Hour)
	token, err := manager.Issue(st, ownerID)
	if err != nil {
		t.Fatalf("issue owner token: %v", err)
	}
	return st, manager, ownerID, token
}

func TestChunkedAssetUploadAndImmutableVersions(t *testing.T) {
	st, manager, ownerID, token := newAssetUploadTestContext(t)
	data := make([]byte, int(minimumAssetChunkBytes)+37)
	for i := range data {
		data[i] = byte((i * 31) % 251)
	}
	sum := sha256.Sum256(data)
	requestBody, _ := json.Marshal(map[string]any{
		"name": "Chunked model", "description": "resumable test", "asset_type": "model", "format": "bin",
		"visibility": "private", "total_bytes": len(data), "chunk_size": minimumAssetChunkBytes,
		"sha256": hex.EncodeToString(sum[:]),
	})
	request := httptest.NewRequest("POST", "/altoriaplay-service/assets/uploads", bytes.NewReader(requestBody))
	request.Header.Set("Authorization", "Bearer "+token)
	response := httptest.NewRecorder()
	CreateAssetUploadSession(st, manager, 2<<20).ServeHTTP(response, request)
	if response.Code != 200 {
		t.Fatalf("create session returned %d: %s", response.Code, response.Body.String())
	}
	var created struct {
		Data struct {
			UploadID   string `json:"upload_id"`
			ChunkCount int64  `json:"chunk_count"`
		} `json:"data"`
	}
	if err := json.Unmarshal(response.Body.Bytes(), &created); err != nil {
		t.Fatal(err)
	}
	uploadID := created.Data.UploadID
	if len(uploadID) != 64 || created.Data.ChunkCount != 2 {
		t.Fatalf("unexpected upload session: %#v", created.Data)
	}

	// A second user must not be able to inspect or append to the owner's session.
	other, err := st.DB.Exec(`INSERT INTO users(username,email,password_hash,created_at) VALUES(?,?,?,?)`, "other-user", "other@example.test", "hash", time.Now().Unix())
	if err != nil {
		t.Fatal(err)
	}
	otherID, _ := other.LastInsertId()
	otherToken, err := manager.Issue(st, otherID)
	if err != nil {
		t.Fatal(err)
	}
	statusReq := httptest.NewRequest("GET", "/altoriaplay-service/assets/uploads/"+uploadID, nil)
	statusReq.SetPathValue("upload_id", uploadID)
	statusReq.Header.Set("Authorization", "Bearer "+otherToken)
	statusResponse := httptest.NewRecorder()
	GetAssetUploadStatus(st, manager).ServeHTTP(statusResponse, statusReq)
	if statusResponse.Code != 404 {
		t.Fatalf("foreign upload status returned %d, want 404", statusResponse.Code)
	}

	// Completion must reject a partial session and leave it resumable.
	completeReq := httptest.NewRequest("POST", "/", nil)
	completeReq.SetPathValue("upload_id", uploadID)
	completeReq.Header.Set("Authorization", "Bearer "+token)
	completeResponse := httptest.NewRecorder()
	CompleteAssetUpload(st, manager, 2<<20).ServeHTTP(completeResponse, completeReq)
	if completeResponse.Code != 409 {
		t.Fatalf("incomplete upload returned %d, want 409", completeResponse.Code)
	}

	putChunk := func(index int, chunk []byte) *httptest.ResponseRecorder {
		req := httptest.NewRequest("PUT", "/", bytes.NewReader(chunk))
		req.SetPathValue("upload_id", uploadID)
		req.SetPathValue("index", fmt.Sprint(index))
		req.Header.Set("Authorization", "Bearer "+token)
		w := httptest.NewRecorder()
		PutAssetUploadChunk(st, manager).ServeHTTP(w, req)
		return w
	}
	first := data[:minimumAssetChunkBytes]
	last := data[minimumAssetChunkBytes:]
	if w := putChunk(1, last); w.Code != 200 {
		t.Fatalf("upload last chunk returned %d: %s", w.Code, w.Body.String())
	}
	if w := putChunk(0, first); w.Code != 200 {
		t.Fatalf("upload first chunk returned %d: %s", w.Code, w.Body.String())
	}
	if w := putChunk(0, first); w.Code != 200 || !strings.Contains(w.Body.String(), `"duplicate":true`) {
		t.Fatalf("idempotent chunk retry failed: %d %s", w.Code, w.Body.String())
	}

	statusReq = httptest.NewRequest("GET", "/", nil)
	statusReq.SetPathValue("upload_id", uploadID)
	statusReq.Header.Set("Authorization", "Bearer "+token)
	statusResponse = httptest.NewRecorder()
	GetAssetUploadStatus(st, manager).ServeHTTP(statusResponse, statusReq)
	if statusResponse.Code != 200 || !strings.Contains(statusResponse.Body.String(), `"received_count":2`) {
		t.Fatalf("unexpected chunk status: %d %s", statusResponse.Code, statusResponse.Body.String())
	}

	completeResponse = httptest.NewRecorder()
	CompleteAssetUpload(st, manager, 2<<20).ServeHTTP(completeResponse, completeReq)
	if completeResponse.Code != 200 {
		t.Fatalf("complete upload returned %d: %s", completeResponse.Code, completeResponse.Body.String())
	}
	var completeBody struct {
		Data struct {
			ID     int64  `json:"id"`
			SHA256 string `json:"sha256"`
		} `json:"data"`
	}
	if err := json.Unmarshal(completeResponse.Body.Bytes(), &completeBody); err != nil {
		t.Fatal(err)
	}
	if completeBody.Data.ID <= 0 || completeBody.Data.SHA256 != hex.EncodeToString(sum[:]) {
		t.Fatalf("unexpected completed asset response: %#v", completeBody.Data)
	}

	versionsReq := httptest.NewRequest("GET", "/", nil)
	versionsReq.SetPathValue("id", fmt.Sprint(completeBody.Data.ID))
	versionsReq.Header.Set("Authorization", "Bearer "+token)
	versionsResponse := httptest.NewRecorder()
	ListDevelopmentAssetVersions(st, manager).ServeHTTP(versionsResponse, versionsReq)
	if versionsResponse.Code != 200 {
		t.Fatalf("list versions returned %d: %s", versionsResponse.Code, versionsResponse.Body.String())
	}
	var versionList struct {
		Data []struct {
			ID            int64  `json:"id"`
			VersionNumber int64  `json:"version_number"`
			SHA256        string `json:"sha256"`
			Bytes         int    `json:"bytes"`
		} `json:"data"`
	}
	if err := json.Unmarshal(versionsResponse.Body.Bytes(), &versionList); err != nil {
		t.Fatal(err)
	}
	if len(versionList.Data) != 1 || versionList.Data[0].VersionNumber != 1 || versionList.Data[0].Bytes != len(data) {
		t.Fatalf("unexpected initial asset versions: %#v", versionList.Data)
	}

	versionReq := httptest.NewRequest("POST", "/", strings.NewReader(`{"comment":"manual immutable snapshot"}`))
	versionReq.SetPathValue("id", fmt.Sprint(completeBody.Data.ID))
	versionReq.Header.Set("Authorization", "Bearer "+token)
	versionResponse := httptest.NewRecorder()
	CreateDevelopmentAssetVersion(st, manager).ServeHTTP(versionResponse, versionReq)
	if versionResponse.Code != 200 || !strings.Contains(versionResponse.Body.String(), `"version_number":2`) {
		t.Fatalf("create asset version failed: %d %s", versionResponse.Code, versionResponse.Body.String())
	}

	var downloaded []byte
	versionDownloadReq := httptest.NewRequest("GET", "/", nil)
	versionDownloadReq.SetPathValue("id", fmt.Sprint(completeBody.Data.ID))
	versionDownloadReq.SetPathValue("version_id", fmt.Sprint(versionList.Data[0].ID))
	versionDownloadReq.Header.Set("Authorization", "Bearer "+token)
	versionDownloadResponse := httptest.NewRecorder()
	DownloadDevelopmentAssetVersion(st, manager).ServeHTTP(versionDownloadResponse, versionDownloadReq)
	downloaded = versionDownloadResponse.Body.Bytes()
	if versionDownloadResponse.Code != 200 || !bytes.Equal(downloaded, data) {
		t.Fatalf("version download failed: status=%d bytes=%d", versionDownloadResponse.Code, len(downloaded))
	}

	// Uploading to an existing asset id must create a new immutable version,
	// replace the current payload, and keep the previous version byte-for-byte.
	updatedData := make([]byte, int(minimumAssetChunkBytes))
	for i := range updatedData {
		updatedData[i] = byte((i*17 + 3) % 253)
	}
	updatedSum := sha256.Sum256(updatedData)
	foreignVersionBody, _ := json.Marshal(map[string]any{
		"asset_id": completeBody.Data.ID, "name": "Chunked model", "description": "forbidden replacement",
		"asset_type": "model", "format": "bin", "visibility": "private",
		"total_bytes": len(updatedData), "chunk_size": minimumAssetChunkBytes,
		"sha256": hex.EncodeToString(updatedSum[:]),
	})
	foreignVersionReq := httptest.NewRequest("POST", "/altoriaplay-service/assets/uploads", bytes.NewReader(foreignVersionBody))
	foreignVersionReq.Header.Set("Authorization", "Bearer "+otherToken)
	foreignVersionResponse := httptest.NewRecorder()
	CreateAssetUploadSession(st, manager, 2<<20).ServeHTTP(foreignVersionResponse, foreignVersionReq)
	if foreignVersionResponse.Code != 404 {
		t.Fatalf("non-owner created asset version session: %d %s", foreignVersionResponse.Code, foreignVersionResponse.Body.String())
	}
	updateSessionBody, _ := json.Marshal(map[string]any{
		"asset_id": completeBody.Data.ID, "name": "Chunked model", "description": "new version",
		"asset_type": "model", "format": "bin", "visibility": "private",
		"total_bytes": len(updatedData), "chunk_size": minimumAssetChunkBytes,
		"sha256": hex.EncodeToString(updatedSum[:]),
	})
	updateSessionReq := httptest.NewRequest("POST", "/altoriaplay-service/assets/uploads", bytes.NewReader(updateSessionBody))
	updateSessionReq.Header.Set("Authorization", "Bearer "+token)
	updateSessionResponse := httptest.NewRecorder()
	CreateAssetUploadSession(st, manager, 2<<20).ServeHTTP(updateSessionResponse, updateSessionReq)
	if updateSessionResponse.Code != 200 {
		t.Fatalf("create version upload session: %d %s", updateSessionResponse.Code, updateSessionResponse.Body.String())
	}
	var updateSession struct {
		Data struct {
			UploadID string `json:"upload_id"`
		} `json:"data"`
	}
	if err := json.Unmarshal(updateSessionResponse.Body.Bytes(), &updateSession); err != nil {
		t.Fatal(err)
	}
	updateChunkReq := httptest.NewRequest("PUT", "/", bytes.NewReader(updatedData))
	updateChunkReq.SetPathValue("upload_id", updateSession.Data.UploadID)
	updateChunkReq.SetPathValue("index", "0")
	updateChunkReq.Header.Set("Authorization", "Bearer "+token)
	updateChunkResponse := httptest.NewRecorder()
	PutAssetUploadChunk(st, manager).ServeHTTP(updateChunkResponse, updateChunkReq)
	if updateChunkResponse.Code != 200 {
		t.Fatalf("upload replacement chunk: %d %s", updateChunkResponse.Code, updateChunkResponse.Body.String())
	}
	updateCompleteReq := httptest.NewRequest("POST", "/", nil)
	updateCompleteReq.SetPathValue("upload_id", updateSession.Data.UploadID)
	updateCompleteReq.Header.Set("Authorization", "Bearer "+token)
	updateCompleteResponse := httptest.NewRecorder()
	CompleteAssetUpload(st, manager, 2<<20).ServeHTTP(updateCompleteResponse, updateCompleteReq)
	if updateCompleteResponse.Code != 200 || !strings.Contains(updateCompleteResponse.Body.String(), `"version":3`) {
		t.Fatalf("complete version upload failed: %d %s", updateCompleteResponse.Code, updateCompleteResponse.Body.String())
	}
	var currentHash string
	if err := st.DB.QueryRow(`SELECT sha256 FROM development_assets WHERE id=?`, completeBody.Data.ID).Scan(&currentHash); err != nil {
		t.Fatal(err)
	}
	if currentHash != hex.EncodeToString(updatedSum[:]) {
		t.Fatalf("asset current payload hash not updated: %s", currentHash)
	}
	version3Req := httptest.NewRequest("GET", "/", nil)
	version3Req.SetPathValue("id", fmt.Sprint(completeBody.Data.ID))
	version3Req.SetPathValue("version_id", "3")
	version3Req.Header.Set("Authorization", "Bearer "+token)
	version3Response := httptest.NewRecorder()
	DownloadDevelopmentAssetVersion(st, manager).ServeHTTP(version3Response, version3Req)
	if version3Response.Code != 200 || !bytes.Equal(version3Response.Body.Bytes(), updatedData) {
		t.Fatalf("new immutable version download failed: status=%d bytes=%d", version3Response.Code, version3Response.Body.Len())
	}
	version1AfterUpdateReq := httptest.NewRequest("GET", "/", nil)
	version1AfterUpdateReq.SetPathValue("id", fmt.Sprint(completeBody.Data.ID))
	version1AfterUpdateReq.SetPathValue("version_id", fmt.Sprint(versionList.Data[0].ID))
	version1AfterUpdateReq.Header.Set("Authorization", "Bearer "+token)
	version1AfterUpdateResponse := httptest.NewRecorder()
	DownloadDevelopmentAssetVersion(st, manager).ServeHTTP(version1AfterUpdateResponse, version1AfterUpdateReq)
	if version1AfterUpdateResponse.Code != 200 || !bytes.Equal(version1AfterUpdateResponse.Body.Bytes(), data) {
		t.Fatalf("previous immutable version changed after replacement: status=%d bytes=%d", version1AfterUpdateResponse.Code, version1AfterUpdateResponse.Body.Len())
	}

	// Owner ID is checked server-side; asset creation did not change ownership.
	var storedOwner int64
	if err := st.DB.QueryRow(`SELECT owner_id FROM development_assets WHERE id=?`, completeBody.Data.ID).Scan(&storedOwner); err != nil {
		t.Fatal(err)
	}
	if storedOwner != ownerID {
		t.Fatalf("asset owner changed: %d", storedOwner)
	}
}

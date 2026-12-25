package handlers

import (
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	"altoriaplay/internal/store"
)

func seedAssetAuthFixture(t *testing.T, st *store.Store, ownerID int64) (assetID, versionID, gameID, catalogID int64) {
	t.Helper()
	blob := []byte("authenticated-development-asset")
	sum := sha256.Sum256(blob)
	digest := hex.EncodeToString(sum[:])
	now := time.Now().Unix()
	result, err := st.DB.Exec(`INSERT INTO development_assets(owner_id,name,description,asset_type,format,asset_blob,sha256,visibility,created_at,updated_at) VALUES(?,?,?,?,?,?,?,?,?,?)`,
		ownerID, "Fixture asset", "asset auth fixture", "model", "bin", blob, digest, "public", now, now)
	if err != nil {
		t.Fatalf("insert development asset: %v", err)
	}
	assetID, err = result.LastInsertId()
	if err != nil {
		t.Fatal(err)
	}
	result, err = st.DB.Exec(`INSERT INTO development_asset_versions(asset_id,owner_id,version_number,asset_blob,sha256,comment,created_at) VALUES(?,?,?,?,?,?,?)`,
		assetID, ownerID, 1, blob, digest, "initial", now)
	if err != nil {
		t.Fatalf("insert asset version: %v", err)
	}
	versionID, err = result.LastInsertId()
	if err != nil {
		t.Fatal(err)
	}
	result, err = st.DB.Exec(`INSERT INTO games(owner_id,name,description,published,created_at,updated_at) VALUES(?,?,?,?,?,?)`,
		ownerID, "Fixture game", "game auth fixture", 1, now, now)
	if err != nil {
		t.Fatalf("insert game: %v", err)
	}
	gameID, err = result.LastInsertId()
	if err != nil {
		t.Fatal(err)
	}
	if _, err := st.DB.Exec(`INSERT INTO game_assets(game_id,asset_id,required,created_at) VALUES(?,?,?,?)`, gameID, assetID, 1, now); err != nil {
		t.Fatalf("insert game dependency: %v", err)
	}
	result, err = st.DB.Exec(`INSERT INTO catalog_items(name,description,price_bricks,asset_type,asset_blob,creator_id,published,created_at) VALUES(?,?,?,?,?,?,?,?)`,
		"Fixture catalog asset", "catalog auth fixture", 0, "model", blob, ownerID, 1, now)
	if err != nil {
		t.Fatalf("insert catalog item: %v", err)
	}
	catalogID, err = result.LastInsertId()
	if err != nil {
		t.Fatal(err)
	}
	return
}

func TestDevelopmentAssetsAndDependenciesRequireAuthentication(t *testing.T) {
	st, manager, ownerID, _ := newAssetUploadTestContext(t)
	assetID, versionID, gameID, catalogID := seedAssetAuthFixture(t, st, ownerID)

	cases := []struct {
		name       string
		handler    http.HandlerFunc
		method     string
		pathValues map[string]string
	}{
		{"list development assets", ListDevelopmentAssets(st, manager), http.MethodGet, nil},
		{"create development asset", CreateDevelopmentAsset(st, manager, 1<<20), http.MethodPost, nil},
		{"create upload session", CreateAssetUploadSession(st, manager, 1<<20), http.MethodPost, nil},
		{"upload chunk", PutAssetUploadChunk(st, manager), http.MethodPut, map[string]string{"upload_id": strings.Repeat("a", 64), "index": "0"}},
		{"get upload status", GetAssetUploadStatus(st, manager), http.MethodGet, map[string]string{"upload_id": strings.Repeat("a", 64)}},
		{"complete upload", CompleteAssetUpload(st, manager, 1<<20), http.MethodPost, map[string]string{"upload_id": strings.Repeat("a", 64)}},
		{"cancel upload", CancelAssetUpload(st, manager), http.MethodDelete, map[string]string{"upload_id": strings.Repeat("a", 64)}},
		{"get development asset", GetDevelopmentAsset(st, manager), http.MethodGet, map[string]string{"id": fmt.Sprint(assetID)}},
		{"download development asset", DownloadDevelopmentAsset(st, manager), http.MethodGet, map[string]string{"id": fmt.Sprint(assetID)}},
		{"update development asset", UpdateDevelopmentAsset(st, manager), http.MethodPatch, map[string]string{"id": fmt.Sprint(assetID)}},
		{"delete development asset", DeleteDevelopmentAsset(st, manager), http.MethodDelete, map[string]string{"id": fmt.Sprint(assetID)}},
		{"list asset versions", ListDevelopmentAssetVersions(st, manager), http.MethodGet, map[string]string{"id": fmt.Sprint(assetID)}},
		{"create asset version", CreateDevelopmentAssetVersion(st, manager), http.MethodPost, map[string]string{"id": fmt.Sprint(assetID)}},
		{"download asset version", DownloadDevelopmentAssetVersion(st, manager), http.MethodGet, map[string]string{"id": fmt.Sprint(assetID), "version_id": fmt.Sprint(versionID)}},
		{"replace game dependencies", SetGameAssets(st, manager), http.MethodPut, map[string]string{"id": fmt.Sprint(gameID)}},
		{"list game dependencies", ListGameAssets(st, manager), http.MethodGet, map[string]string{"id": fmt.Sprint(gameID)}},
		{"download game dependency", DownloadGameAsset(st, manager), http.MethodGet, map[string]string{"id": fmt.Sprint(gameID), "asset_id": fmt.Sprint(assetID)}},
		{"download catalog asset", DownloadCatalogAsset(st, manager), http.MethodGet, map[string]string{"id": fmt.Sprint(catalogID)}},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			req := httptest.NewRequest(tc.method, "/", strings.NewReader(`{}`))
			for key, value := range tc.pathValues {
				req.SetPathValue(key, value)
			}
			response := httptest.NewRecorder()
			tc.handler.ServeHTTP(response, req)
			if response.Code != http.StatusUnauthorized {
				t.Fatalf("unauthenticated request returned %d, want %d: %s", response.Code, http.StatusUnauthorized, response.Body.String())
			}
		})
	}
}

func TestDevelopmentAssetListingIsScopedToAuthenticatedAccount(t *testing.T) {
	st, manager, ownerID, ownerToken := newAssetUploadTestContext(t)
	otherResult, err := st.DB.Exec(`INSERT INTO users(username,email,password_hash,created_at) VALUES(?,?,?,?)`, "asset-second", "asset-second@example.test", "test-hash", time.Now().Unix())
	if err != nil {
		t.Fatal(err)
	}
	otherID, err := otherResult.LastInsertId()
	if err != nil {
		t.Fatal(err)
	}

	insertAsset := func(owner int64, name, visibility string) {
		t.Helper()
		blob := []byte(name)
		sum := sha256.Sum256(blob)
		_, insertErr := st.DB.Exec(`INSERT INTO development_assets(owner_id,name,description,asset_type,format,asset_blob,sha256,visibility,created_at,updated_at) VALUES(?,?,?,?,?,?,?,?,?,?)`,
			owner, name, "", "model", "bin", blob, hex.EncodeToString(sum[:]), visibility, time.Now().Unix(), time.Now().Unix())
		if insertErr != nil {
			t.Fatalf("insert %s asset: %v", name, insertErr)
		}
	}
	insertAsset(ownerID, "owner-private", "private")
	insertAsset(otherID, "other-private", "private")
	insertAsset(otherID, "public-shared", "public")

	req := httptest.NewRequest(http.MethodGet, "/altoriaplay-service/assets", nil)
	req.Header.Set("Authorization", "Bearer "+ownerToken)
	response := httptest.NewRecorder()
	ListDevelopmentAssets(st, manager).ServeHTTP(response, req)
	if response.Code != http.StatusOK {
		t.Fatalf("authenticated asset listing returned %d: %s", response.Code, response.Body.String())
	}
	var payload struct {
		Data []struct {
			Name    string `json:"name"`
			OwnerID int64  `json:"owner_id"`
		} `json:"data"`
	}
	if err := json.Unmarshal(response.Body.Bytes(), &payload); err != nil {
		t.Fatalf("decode asset listing: %v", err)
	}
	found := map[string]bool{}
	for _, asset := range payload.Data {
		found[asset.Name] = true
	}
	if !found["owner-private"] || !found["public-shared"] {
		t.Fatalf("listing should include own private and public assets, got %#v", found)
	}
	if found["other-private"] {
		t.Fatalf("listing exposed another account's private asset: %#v", found)
	}
}

func TestPublishedGameDependencyDownloadRequiresLoginButAllowsAuthenticatedViewer(t *testing.T) {
	st, manager, ownerID, _ := newAssetUploadTestContext(t)
	assetID, _, gameID, _ := seedAssetAuthFixture(t, st, ownerID)
	if _, err := st.DB.Exec(`UPDATE development_assets SET visibility='private' WHERE id=?`, assetID); err != nil {
		t.Fatal(err)
	}

	anonymousReq := httptest.NewRequest(http.MethodGet, "/", nil)
	anonymousReq.SetPathValue("id", fmt.Sprint(gameID))
	anonymousReq.SetPathValue("asset_id", fmt.Sprint(assetID))
	anonymousResponse := httptest.NewRecorder()
	DownloadGameAsset(st, manager).ServeHTTP(anonymousResponse, anonymousReq)
	if anonymousResponse.Code != http.StatusUnauthorized {
		t.Fatalf("anonymous dependency download returned %d, want 401", anonymousResponse.Code)
	}

	otherResult, err := st.DB.Exec(`INSERT INTO users(username,email,password_hash,created_at) VALUES(?,?,?,?)`, "asset-viewer", "asset-viewer@example.test", "test-hash", time.Now().Unix())
	if err != nil {
		t.Fatal(err)
	}
	viewerID, err := otherResult.LastInsertId()
	if err != nil {
		t.Fatal(err)
	}
	viewerToken, err := manager.Issue(st, viewerID)
	if err != nil {
		t.Fatal(err)
	}

	// The same private asset must remain inaccessible through its standalone
	// route to a non-owner, even though its owner attached it to a published game.
	standaloneReq := httptest.NewRequest(http.MethodGet, "/", nil)
	standaloneReq.SetPathValue("id", fmt.Sprint(assetID))
	standaloneReq.Header.Set("Authorization", "Bearer "+viewerToken)
	standaloneResponse := httptest.NewRecorder()
	DownloadDevelopmentAsset(st, manager).ServeHTTP(standaloneResponse, standaloneReq)
	if standaloneResponse.Code != http.StatusNotFound {
		t.Fatalf("non-owner standalone download returned %d, want 404", standaloneResponse.Code)
	}

	req := httptest.NewRequest(http.MethodGet, "/", nil)
	req.SetPathValue("id", fmt.Sprint(gameID))
	req.SetPathValue("asset_id", fmt.Sprint(assetID))
	req.Header.Set("Authorization", "Bearer "+viewerToken)
	response := httptest.NewRecorder()
	DownloadGameAsset(st, manager).ServeHTTP(response, req)
	if response.Code != http.StatusOK || response.Body.String() != "authenticated-development-asset" {
		t.Fatalf("authenticated dependency download returned %d, body=%q", response.Code, response.Body.String())
	}
}

func TestNonOwnerCannotInferPrivateAssetDependencyState(t *testing.T) {
	st, manager, viewerID, viewerToken := newAssetUploadTestContext(t)
	ownerResult, err := st.DB.Exec(`INSERT INTO users(username,email,password_hash,created_at) VALUES(?,?,?,?)`, "asset-dependency-owner", "dependency-owner@example.test", "test-hash", time.Now().Unix())
	if err != nil {
		t.Fatal(err)
	}
	ownerID, err := ownerResult.LastInsertId()
	if err != nil {
		t.Fatal(err)
	}
	assetID, _, _, _ := seedAssetAuthFixture(t, st, ownerID)
	if _, err := st.DB.Exec(`UPDATE development_assets SET visibility='private' WHERE id=?`, assetID); err != nil {
		t.Fatal(err)
	}

	req := httptest.NewRequest(http.MethodDelete, "/", nil)
	req.SetPathValue("id", fmt.Sprint(assetID))
	req.Header.Set("Authorization", "Bearer "+viewerToken)
	response := httptest.NewRecorder()
	DeleteDevelopmentAsset(st, manager).ServeHTTP(response, req)
	if response.Code != http.StatusNotFound {
		t.Fatalf("non-owner delete returned %d, want 404: %s", response.Code, response.Body.String())
	}
	var count int
	if err := st.DB.QueryRow(`SELECT COUNT(*) FROM development_assets WHERE id=? AND owner_id=?`, assetID, ownerID).Scan(&count); err != nil {
		t.Fatal(err)
	}
	if count != 1 {
		t.Fatalf("non-owner request changed the other user's asset (viewer=%d)", viewerID)
	}
}

func TestWornAvatarAssetIsPublicOnlyWhilePublishedAndWorn(t *testing.T) {
	st, _, ownerID, _ := newAssetUploadTestContext(t)
	_, _, _, catalogID := seedAssetAuthFixture(t, st, ownerID)
	blob := []byte("public-worn-avatar-mesh")
	if _, err := st.DB.Exec(`UPDATE catalog_items SET asset_blob=?,published=1 WHERE id=?`, blob, catalogID); err != nil {
		t.Fatal(err)
	}

	call := func() *httptest.ResponseRecorder {
		req := httptest.NewRequest(http.MethodGet, "/", nil)
		req.SetPathValue("user_id", fmt.Sprint(ownerID))
		req.SetPathValue("item_id", fmt.Sprint(catalogID))
		response := httptest.NewRecorder()
		DownloadWornAvatarItemAsset(st).ServeHTTP(response, req)
		return response
	}

	// It is not enough for an item to be published: it must currently appear
	// in the requested user's public avatar.
	if response := call(); response.Code != http.StatusNotFound {
		t.Fatalf("unworn item returned %d, want 404", response.Code)
	}
	if _, err := st.DB.Exec(`INSERT INTO user_inventory(user_id,catalog_item_id,acquired_at,equipped) VALUES(?,?,?,1)`, ownerID, catalogID, time.Now().Unix()); err != nil {
		t.Fatal(err)
	}
	if _, err := st.DB.Exec(`INSERT INTO user_avatar_items(user_id,catalog_item_id,equipped_at) VALUES(?,?,?)`, ownerID, catalogID, time.Now().Unix()); err != nil {
		t.Fatal(err)
	}
	response := call()
	if response.Code != http.StatusOK || response.Body.String() != string(blob) {
		t.Fatalf("worn public item returned %d with body %q", response.Code, response.Body.String())
	}
	if response.Header().Get("X-Content-Type-Options") != "nosniff" || response.Header().Get("ETag") == "" {
		t.Fatal("public avatar asset response is missing content-safety or cache validators")
	}
	if _, err := st.DB.Exec(`DELETE FROM user_inventory WHERE user_id=? AND catalog_item_id=?`, ownerID, catalogID); err != nil {
		t.Fatal(err)
	}
	if response := call(); response.Code != http.StatusNotFound {
		t.Fatalf("stale worn record without inventory ownership returned %d, want 404", response.Code)
	}

	if _, err := st.DB.Exec(`INSERT INTO user_inventory(user_id,catalog_item_id,acquired_at,equipped) VALUES(?,?,?,1)`, ownerID, catalogID, time.Now().Unix()); err != nil {
		t.Fatal(err)
	}
	if _, err := st.DB.Exec(`UPDATE catalog_items SET published=0 WHERE id=?`, catalogID); err != nil {
		t.Fatal(err)
	}
	if response := call(); response.Code != http.StatusNotFound {
		t.Fatalf("unpublished worn item returned %d, want 404", response.Code)
	}
}

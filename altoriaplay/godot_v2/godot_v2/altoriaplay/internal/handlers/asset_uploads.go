package handlers

import (
	"crypto/rand"
	"crypto/sha256"
	"database/sql"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"net/http"
	"strconv"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/formats"
	"altoriaplay/internal/store"
)

const (
	minimumAssetChunkBytes   = int64(64 << 10)
	maximumAssetChunkBytes   = int64(4 << 20)
	defaultAssetChunkBytes   = int64(1 << 20)
	maximumAssetUploadChunks = int64(2048)
	assetUploadSessionTTL    = 24 * time.Hour
)

type assetUploadSession struct {
	UploadID       string `json:"upload_id"`
	AssetID        int64  `json:"asset_id,omitempty"`
	Name           string `json:"name"`
	Description    string `json:"description"`
	AssetType      string `json:"asset_type"`
	Format         string `json:"format"`
	Visibility     string `json:"visibility"`
	TotalBytes     int64  `json:"total_bytes"`
	ChunkSize      int64  `json:"chunk_size"`
	ChunkCount     int64  `json:"chunk_count"`
	ExpectedSHA256 string `json:"sha256"`
	ExpiresAt      int64  `json:"expires_at"`
}

type assetUploadRow struct {
	assetUploadSession
	OwnerID   int64
	CreatedAt int64
}

func newAssetUploadID() (string, error) {
	var bytes [32]byte
	if _, err := rand.Read(bytes[:]); err != nil {
		return "", err
	}
	return hex.EncodeToString(bytes[:]), nil
}

func normalizeUploadFormat(format, assetType, visibility string) (string, string, string, error) {
	assetType = strings.ToLower(strings.TrimSpace(assetType))
	if visibility == "" {
		visibility = "private"
	}
	if visibility != "private" && visibility != "public" {
		return "", "", "", errors.New("visibility must be private or public")
	}
	format, err := normalizeAssetFormat(format, assetType)
	if err != nil {
		return "", "", "", errors.New("unsupported asset format")
	}
	if assetType == "" {
		assetType = format
	}
	return assetType, format, visibility, nil
}

func readUploadSession(st *store.Store, ownerID int64, uploadID string) (assetUploadRow, error) {
	var session assetUploadRow
	err := st.DB.QueryRow(`SELECT upload_id,asset_id,owner_id,name,description,asset_type,format,visibility,total_bytes,chunk_size,expected_sha256,created_at,expires_at FROM asset_upload_sessions WHERE upload_id=? AND owner_id=? AND expires_at>?`, uploadID, ownerID, time.Now().Unix()).Scan(
		&session.UploadID, &session.AssetID, &session.OwnerID, &session.Name, &session.Description, &session.AssetType, &session.Format, &session.Visibility,
		&session.TotalBytes, &session.ChunkSize, &session.ExpectedSHA256, &session.CreatedAt, &session.ExpiresAt)
	return session, err
}

func CreateAssetUploadSession(st *store.Store, am *auth.Manager, maxBytes int64) http.HandlerFunc {
	if maxBytes <= 0 || maxBytes > formats.MaxAssetBytes {
		maxBytes = formats.MaxAssetBytes
	}
	return func(w http.ResponseWriter, r *http.Request) {
		uid, okAuth := requireAuth(st, am, w, r)
		if !okAuth {
			return
		}
		var body struct {
			AssetID     int64  `json:"asset_id"`
			Name        string `json:"name"`
			Description string `json:"description"`
			AssetType   string `json:"asset_type"`
			Format      string `json:"format"`
			Visibility  string `json:"visibility"`
			TotalBytes  int64  `json:"total_bytes"`
			ChunkSize   int64  `json:"chunk_size"`
			SHA256      string `json:"sha256"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid upload session JSON")
			return
		}
		body.Name = strings.TrimSpace(body.Name)
		if body.Name == "" || len(body.Name) > 128 || len(body.Description) > 4000 {
			errJSON(w, 400, "name (1-128 characters) and description (maximum 4000 characters) are required")
			return
		}
		if body.TotalBytes <= 0 || body.TotalBytes > maxBytes {
			errJSON(w, 413, "total_bytes is outside the configured asset size limit")
			return
		}
		if body.ChunkSize == 0 {
			body.ChunkSize = defaultAssetChunkBytes
		}
		if body.ChunkSize < minimumAssetChunkBytes || body.ChunkSize > maximumAssetChunkBytes {
			errJSON(w, 400, "chunk_size must be between 64 KiB and 4 MiB")
			return
		}
		chunks := (body.TotalBytes + body.ChunkSize - 1) / body.ChunkSize
		if chunks <= 0 || chunks > maximumAssetUploadChunks {
			errJSON(w, 400, "upload would exceed the maximum chunk count")
			return
		}
		body.SHA256 = strings.ToLower(strings.TrimSpace(body.SHA256))
		if len(body.SHA256) != 64 {
			errJSON(w, 400, "sha256 must be a 64-character hexadecimal digest")
			return
		}
		if _, err := hex.DecodeString(body.SHA256); err != nil {
			errJSON(w, 400, "sha256 must be hexadecimal")
			return
		}
		assetType, format, visibility, err := normalizeUploadFormat(body.Format, body.AssetType, body.Visibility)
		if err != nil {
			errJSON(w, 400, err.Error())
			return
		}
		if body.AssetID > 0 {
			var existingType, existingFormat, existingVisibility string
			if err := st.DB.QueryRow(`SELECT asset_type,format,visibility FROM development_assets WHERE id=? AND owner_id=?`, body.AssetID, uid).Scan(&existingType, &existingFormat, &existingVisibility); err != nil {
				if err == sql.ErrNoRows {
					http.NotFound(w, r)
				} else {
					errJSON(w, 500, "target asset lookup failed")
				}
				return
			}
			if assetType != existingType || format != existingFormat {
				errJSON(w, 400, "new asset version must use the existing asset type and format")
				return
			}
			assetType, format, visibility = existingType, existingFormat, existingVisibility
		}
		uploadID, err := newAssetUploadID()
		if err != nil {
			errJSON(w, 500, "could not generate upload identifier")
			return
		}
		now := time.Now()
		if _, err := st.DB.Exec(`DELETE FROM asset_upload_sessions WHERE expires_at<=?`, now.Unix()); err != nil {
			errJSON(w, 500, "could not clean expired upload sessions")
			return
		}
		_, err = st.DB.Exec(`INSERT INTO asset_upload_sessions(upload_id,asset_id,owner_id,name,description,asset_type,format,visibility,total_bytes,chunk_size,expected_sha256,created_at,expires_at) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)`,
			uploadID, body.AssetID, uid, body.Name, body.Description, assetType, format, visibility, body.TotalBytes, body.ChunkSize, body.SHA256, now.Unix(), now.Add(assetUploadSessionTTL).Unix())
		if err != nil {
			errJSON(w, 500, "could not create upload session")
			return
		}
		ok(w, map[string]any{"upload_id": uploadID, "chunk_size": body.ChunkSize, "chunk_count": chunks, "expires_at": now.Add(assetUploadSessionTTL).Unix()})
	}
}

func PutAssetUploadChunk(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, okAuth := requireAuth(st, am, w, r)
		if !okAuth {
			return
		}
		uploadID := strings.TrimSpace(r.PathValue("upload_id"))
		index, err := strconv.ParseInt(r.PathValue("index"), 10, 64)
		if uploadID == "" || len(uploadID) != 64 || err != nil || index < 0 {
			errJSON(w, 400, "invalid upload id or chunk index")
			return
		}
		session, err := readUploadSession(st, uid, uploadID)
		if err == sql.ErrNoRows {
			http.NotFound(w, r)
			return
		}
		if err != nil {
			errJSON(w, 500, "upload session lookup failed")
			return
		}
		chunkCount := (session.TotalBytes + session.ChunkSize - 1) / session.ChunkSize
		if index >= chunkCount {
			errJSON(w, 400, "chunk index is outside the upload range")
			return
		}
		expectedBytes := session.ChunkSize
		if remaining := session.TotalBytes - index*session.ChunkSize; remaining < expectedBytes {
			expectedBytes = remaining
		}
		data, err := io.ReadAll(io.LimitReader(r.Body, session.ChunkSize+1))
		if err != nil {
			errJSON(w, 400, "could not read upload chunk")
			return
		}
		if int64(len(data)) != expectedBytes {
			errJSON(w, 400, fmt.Sprintf("chunk %d must contain exactly %d bytes", index, expectedBytes))
			return
		}
		sum := sha256.Sum256(data)
		digest := hex.EncodeToString(sum[:])
		var existingDigest string
		var existingSize int
		err = st.DB.QueryRow(`SELECT sha256,LENGTH(chunk_blob) FROM asset_upload_chunks WHERE upload_id=? AND chunk_index=?`, uploadID, index).Scan(&existingDigest, &existingSize)
		if err == nil {
			if existingDigest == digest && existingSize == len(data) {
				ok(w, map[string]any{"upload_id": uploadID, "chunk_index": index, "received": true, "duplicate": true})
				return
			}
			errJSON(w, 409, "chunk index already contains different bytes")
			return
		}
		if err != sql.ErrNoRows {
			errJSON(w, 500, "could not check existing upload chunk")
			return
		}
		_, err = st.DB.Exec(`INSERT INTO asset_upload_chunks(upload_id,chunk_index,chunk_blob,sha256,created_at) VALUES(?,?,?,?,?)`, uploadID, index, data, digest, time.Now().Unix())
		if err != nil {
			errJSON(w, 409, "chunk could not be stored; retry only if the previous upload result is unknown")
			return
		}
		ok(w, map[string]any{"upload_id": uploadID, "chunk_index": index, "received": true, "sha256": digest})
	}
}

func GetAssetUploadStatus(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, okAuth := requireAuth(st, am, w, r)
		if !okAuth {
			return
		}
		uploadID := strings.TrimSpace(r.PathValue("upload_id"))
		session, err := readUploadSession(st, uid, uploadID)
		if err == sql.ErrNoRows {
			http.NotFound(w, r)
			return
		}
		if err != nil {
			errJSON(w, 500, "upload session lookup failed")
			return
		}
		rows, err := st.DB.Query(`SELECT chunk_index FROM asset_upload_chunks WHERE upload_id=? ORDER BY chunk_index`, uploadID)
		if err != nil {
			errJSON(w, 500, "upload chunk status failed")
			return
		}
		defer rows.Close()
		indices := make([]int64, 0)
		for rows.Next() {
			var index int64
			if err := rows.Scan(&index); err != nil {
				errJSON(w, 500, "upload chunk status failed")
				return
			}
			indices = append(indices, index)
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "upload chunk status failed")
			return
		}
		ok(w, map[string]any{"upload_id": uploadID, "total_bytes": session.TotalBytes, "chunk_size": session.ChunkSize,
			"chunk_count": (session.TotalBytes + session.ChunkSize - 1) / session.ChunkSize, "received_chunks": indices, "received_count": len(indices), "expires_at": session.ExpiresAt})
	}
}

func CompleteAssetUpload(st *store.Store, am *auth.Manager, maxBytes int64) http.HandlerFunc {
	if maxBytes <= 0 || maxBytes > formats.MaxAssetBytes {
		maxBytes = formats.MaxAssetBytes
	}
	return func(w http.ResponseWriter, r *http.Request) {
		uid, okAuth := requireAuth(st, am, w, r)
		if !okAuth {
			return
		}
		uploadID := strings.TrimSpace(r.PathValue("upload_id"))
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "upload completion is temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var session assetUploadRow
		err = tx.QueryRow(`SELECT upload_id,asset_id,owner_id,name,description,asset_type,format,visibility,total_bytes,chunk_size,expected_sha256,created_at,expires_at FROM asset_upload_sessions WHERE upload_id=? AND owner_id=? AND expires_at>?`, uploadID, uid, time.Now().Unix()).Scan(
			&session.UploadID, &session.AssetID, &session.OwnerID, &session.Name, &session.Description, &session.AssetType, &session.Format, &session.Visibility,
			&session.TotalBytes, &session.ChunkSize, &session.ExpectedSHA256, &session.CreatedAt, &session.ExpiresAt)
		if err == sql.ErrNoRows {
			http.NotFound(w, r)
			return
		}
		if err != nil {
			errJSON(w, 500, "upload session lookup failed")
			return
		}
		chunkCount := (session.TotalBytes + session.ChunkSize - 1) / session.ChunkSize
		rows, err := tx.Query(`SELECT chunk_index,chunk_blob,sha256 FROM asset_upload_chunks WHERE upload_id=? ORDER BY chunk_index`, uploadID)
		if err != nil {
			errJSON(w, 500, "upload chunks could not be read")
			return
		}
		data := make([]byte, 0, session.TotalBytes)
		expectedIndex := int64(0)
		for rows.Next() {
			var index int64
			var chunk []byte
			var chunkDigest string
			if err := rows.Scan(&index, &chunk, &chunkDigest); err != nil {
				rows.Close()
				errJSON(w, 500, "upload chunk data could not be read")
				return
			}
			if index != expectedIndex {
				rows.Close()
				errJSON(w, 409, "upload has missing or out-of-order chunks")
				return
			}
			sum := sha256.Sum256(chunk)
			if hex.EncodeToString(sum[:]) != chunkDigest {
				rows.Close()
				errJSON(w, 500, "stored upload chunk checksum mismatch")
				return
			}
			data = append(data, chunk...)
			expectedIndex++
		}
		if err := rows.Err(); err != nil {
			rows.Close()
			errJSON(w, 500, "upload chunks could not be enumerated")
			return
		}
		rows.Close()
		if expectedIndex != chunkCount || int64(len(data)) != session.TotalBytes {
			errJSON(w, 409, "upload is incomplete; send all chunks before completing")
			return
		}
		if int64(len(data)) > maxBytes {
			errJSON(w, 413, "completed upload exceeds the configured asset size limit")
			return
		}
		sum := sha256.Sum256(data)
		digest := hex.EncodeToString(sum[:])
		if digest != session.ExpectedSHA256 {
			errJSON(w, 400, "completed asset checksum does not match the declared sha256")
			return
		}
		if err := validDevelopmentBlob(session.AssetType, session.Format, data); err != nil {
			errJSON(w, 400, "asset format validation failed: "+err.Error())
			return
		}
		now := time.Now().Unix()
		assetID := session.AssetID
		versionNumber := int64(1)
		if assetID > 0 {
			update, err := tx.Exec(`UPDATE development_assets SET asset_blob=?,sha256=?,updated_at=? WHERE id=? AND owner_id=?`, data, digest, now, assetID, uid)
			if err != nil {
				errJSON(w, 500, "could not update development asset payload")
				return
			}
			changed, _ := update.RowsAffected()
			if changed == 0 {
				http.NotFound(w, r)
				return
			}
			if err := tx.QueryRow(`SELECT COALESCE(MAX(version_number),0)+1 FROM development_asset_versions WHERE asset_id=?`, assetID).Scan(&versionNumber); err != nil {
				errJSON(w, 500, "could not allocate immutable asset version number")
				return
			}
		} else {
			result, err := tx.Exec(`INSERT INTO development_assets(owner_id,name,description,asset_type,format,asset_blob,sha256,visibility,created_at,updated_at) VALUES(?,?,?,?,?,?,?,?,?,?)`, uid, session.Name, session.Description, session.AssetType, session.Format, data, digest, session.Visibility, now, now)
			if err != nil {
				errJSON(w, 500, "could not create development asset from upload")
				return
			}
			assetID, err = result.LastInsertId()
			if err != nil {
				errJSON(w, 500, "asset created but identifier could not be read")
				return
			}
		}
		comment := "Initial chunked upload"
		if session.AssetID > 0 {
			comment = "Uploaded new asset version"
		}
		if _, err := tx.Exec(`INSERT INTO development_asset_versions(asset_id,owner_id,version_number,asset_blob,sha256,comment,created_at) VALUES(?,?,?,?,?,?,?)`, assetID, uid, versionNumber, data, digest, comment, now); err != nil {
			errJSON(w, 500, "asset payload stored but immutable version could not be recorded")
			return
		}
		if _, err := tx.Exec(`DELETE FROM asset_upload_sessions WHERE upload_id=? AND owner_id=?`, uploadID, uid); err != nil {
			errJSON(w, 500, "asset created but upload session could not be removed")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "could not commit completed asset upload")
			return
		}
		ok(w, map[string]any{"id": assetID, "sha256": digest, "bytes": len(data), "format": session.Format, "version": versionNumber})
	}
}

func CancelAssetUpload(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, okAuth := requireAuth(st, am, w, r)
		if !okAuth {
			return
		}
		uploadID := strings.TrimSpace(r.PathValue("upload_id"))
		if uploadID == "" {
			errJSON(w, 400, "upload_id is required")
			return
		}
		result, err := st.DB.Exec(`DELETE FROM asset_upload_sessions WHERE upload_id=? AND owner_id=?`, uploadID, uid)
		if err != nil {
			errJSON(w, 500, "upload cancellation failed")
			return
		}
		count, _ := result.RowsAffected()
		if count == 0 {
			http.NotFound(w, r)
			return
		}
		ok(w, map[string]any{"cancelled": true})
	}
}

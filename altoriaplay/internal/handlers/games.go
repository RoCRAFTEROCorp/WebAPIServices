package handlers

import (
	"crypto/sha256"
	"database/sql"
	"encoding/base64"
	"encoding/hex"
	"errors"
	"io"
	"net/http"
	"strconv"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/formats"
	"altoriaplay/internal/store"
)

func ListGames(st *store.Store, managers ...*auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var am *auth.Manager
		if len(managers) > 0 {
			am = managers[0]
		}
		rows, err := st.DB.Query(`SELECT id,owner_id,name,description,published,created_at,updated_at FROM games WHERE published=1 ORDER BY updated_at DESC LIMIT 500`)
		if err != nil {
			errJSON(w, 500, "games lookup failed")
			return
		}
		games := make([]store.Game, 0)
		for rows.Next() {
			var game store.Game
			if err := rows.Scan(&game.ID, &game.OwnerID, &game.Name, &game.Description, &game.Published, &game.CreatedAt, &game.UpdatedAt); err != nil {
				rows.Close()
				errJSON(w, 500, "game data could not be read")
				return
			}
			games = append(games, game)
		}
		if err := rows.Err(); err != nil {
			rows.Close()
			errJSON(w, 500, "game data could not be read")
			return
		}
		rows.Close() // Release the single SQLite connection before privacy lookups.
		out := make([]store.Game, 0, len(games))
		for _, game := range games {
			visible, visibilityErr := userFeatureVisible(st, am, r, game.OwnerID, "games_visibility")
			if visibilityErr != nil {
				errJSON(w, 500, "game privacy settings could not be read")
				return
			}
			if visible {
				out = append(out, game)
			}
		}
		ok(w, out)
	}
}

// ListOwnedGames returns every game owned by the authenticated Studio user,
// including unpublished drafts. The public ListGames endpoint intentionally
// remains limited to public games.
func ListOwnedGames(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		rows, err := st.DB.Query(`SELECT id,owner_id,name,description,published,created_at,updated_at FROM games WHERE owner_id=? ORDER BY updated_at DESC LIMIT 500`, uid)
		if err != nil {
			errJSON(w, 500, "owned games lookup failed")
			return
		}
		defer rows.Close()
		out := make([]store.Game, 0)
		for rows.Next() {
			var game store.Game
			if err := rows.Scan(&game.ID, &game.OwnerID, &game.Name, &game.Description, &game.Published, &game.CreatedAt, &game.UpdatedAt); err != nil {
				errJSON(w, 500, "owned game data could not be read")
				return
			}
			out = append(out, game)
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "owned game data could not be read")
			return
		}
		ok(w, out)
	}
}

func CreateGame(st *store.Store, am *auth.Manager, maxGames int) http.HandlerFunc {
	configuredMaxGames := maxGames
	if configuredMaxGames <= 0 {
		configuredMaxGames = 50
	}
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			Name        string `json:"name"`
			Description string `json:"description"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		body.Name = strings.TrimSpace(body.Name)
		if body.Name == "" || len(body.Name) > 100 || len(body.Description) > 4000 {
			errJSON(w, 400, "name (1-100 chars) and description (max 4000 chars) required")
			return
		}
		gameLimit := configuredMaxGames
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "game creation temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var count int
		if err := tx.QueryRow(`SELECT COUNT(*) FROM games WHERE owner_id=?`, uid).Scan(&count); err != nil {
			errJSON(w, 500, "could not check game limit")
			return
		}
		var configuredLimit string
		if err := tx.QueryRow(`SELECT value FROM platform_settings WHERE key='max_games_per_user'`).Scan(&configuredLimit); err == nil {
			parsed, parseErr := strconv.Atoi(configuredLimit)
			if parseErr != nil || parsed <= 0 {
				errJSON(w, 500, "max games setting is invalid")
				return
			}
			gameLimit = parsed
		} else if err != sql.ErrNoRows {
			errJSON(w, 500, "could not load game creation settings")
			return
		}
		if count >= gameLimit {
			errJSON(w, 409, "you have reached your game creation limit")
			return
		}
		now := time.Now().Unix()
		res, err := tx.Exec(`INSERT INTO games(owner_id,name,description,published,created_at,updated_at) VALUES(?,?,?,0,?,?)`, uid, body.Name, body.Description, now, now)
		if err != nil {
			errJSON(w, 500, "could not create game")
			return
		}
		id, err := res.LastInsertId()
		if err != nil {
			errJSON(w, 500, "could not read created game id")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "could not complete game creation")
			return
		}
		ok(w, map[string]any{"id": id})
	}
}

func GetGame(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid game id")
			return
		}
		var game store.Game
		err = st.DB.QueryRow(`SELECT id,owner_id,name,description,published,created_at,updated_at FROM games WHERE id=?`, id).
			Scan(&game.ID, &game.OwnerID, &game.Name, &game.Description, &game.Published, &game.CreatedAt, &game.UpdatedAt)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "game not found")
			return
		}
		if err != nil {
			errJSON(w, 500, "lookup failed")
			return
		}
		if game.Published {
			visible, visibilityErr := userFeatureVisible(st, am, r, game.OwnerID, "games_visibility")
			if visibilityErr != nil {
				errJSON(w, 500, "game privacy settings could not be read")
				return
			}
			if !visible {
				errJSON(w, 404, "game not found")
				return
			}
		}
		if !game.Published {
			uid, authenticated := requireAuth(st, am, w, r)
			if !authenticated {
				return
			}
			if uid != game.OwnerID {
				admin, adminErr := isAdmin(st, uid)
				if adminErr != nil {
					errJSON(w, 500, "permission check failed")
					return
				}
				if !admin {
					errJSON(w, 404, "game not found")
					return
				}
			}
		}
		ok(w, game)
	}
}

func UpdateGame(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid game id")
			return
		}
		var body struct {
			Name        string `json:"name"`
			Description string `json:"description"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		body.Name = strings.TrimSpace(body.Name)
		if len(body.Name) > 100 || len(body.Description) > 4000 {
			errJSON(w, 400, "name or description is too long")
			return
		}
		res, err := st.DB.Exec(`UPDATE games SET name=COALESCE(NULLIF(?,''),name), description=COALESCE(NULLIF(?,''),description), updated_at=? WHERE id=? AND owner_id=?`, body.Name, body.Description, time.Now().Unix(), id, uid)
		if err != nil {
			errJSON(w, 500, "update failed")
			return
		}
		n, err := res.RowsAffected()
		if err != nil {
			errJSON(w, 500, "could not verify update")
			return
		}
		if n == 0 {
			errJSON(w, 404, "not found or not owned")
			return
		}
		ok(w, map[string]any{"updated": true})
	}
}

// SaveGameDraft stores an owned ATPF document without making the game public.
// This lets Studio save an unpublished place to the platform before publication.
func SaveGameDraft(st *store.Store, am *auth.Manager, maxBytes int64) http.HandlerFunc {
	limit := maxBytes
	if limit <= 0 {
		limit = 100 << 20
	}
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, http.StatusBadRequest, "invalid game id")
			return
		}
		contentType := strings.ToLower(strings.TrimSpace(strings.Split(r.Header.Get("Content-Type"), ";")[0]))
		if contentType != "application/atpf" && contentType != "application/octet-stream" {
			errJSON(w, http.StatusUnsupportedMediaType, "content type must be application/atpf or application/octet-stream")
			return
		}
		raw, err := io.ReadAll(io.LimitReader(r.Body, limit+1))
		if err != nil {
			errJSON(w, http.StatusBadRequest, "could not read ATPF draft")
			return
		}
		if int64(len(raw)) == 0 {
			errJSON(w, http.StatusBadRequest, "ATPF draft is empty")
			return
		}
		if int64(len(raw)) > limit {
			errJSON(w, http.StatusRequestEntityTooLarge, "ATPF exceeds allowed size")
			return
		}
		if err := formats.ValidateATPF(raw); err != nil {
			errJSON(w, http.StatusBadRequest, "invalid .ATPF: "+err.Error())
			return
		}
		// Keep this endpoint for private drafts only. Replacing a published
		// version must go through PublishGame so the public update is explicit.
		var ownerID int64
		var published bool
		err = st.DB.QueryRow(`SELECT owner_id,published FROM games WHERE id=?`, id).Scan(&ownerID, &published)
		if err == sql.ErrNoRows || (err == nil && ownerID != uid) {
			errJSON(w, http.StatusNotFound, "game not found or not owned by you")
			return
		}
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "game lookup failed")
			return
		}
		if published {
			errJSON(w, http.StatusConflict, "game is already published; use Publish Game to replace its public version")
			return
		}
		digest := sha256.Sum256(raw)
		_, err = st.DB.Exec(`UPDATE games SET atpf_blob=?,updated_at=? WHERE id=? AND owner_id=? AND published=0`, raw, time.Now().Unix(), id, uid)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "game draft save failed")
			return
		}
		ok(w, map[string]any{"saved": true, "game_id": id, "bytes": len(raw), "sha256": hex.EncodeToString(digest[:])})
	}
}

func PublishGame(st *store.Store, am *auth.Manager, maxBytes int64) http.HandlerFunc {
	uploadLimit := maxBytes
	if uploadLimit <= 0 {
		uploadLimit = 100 << 20
	}
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid game id")
			return
		}
		// Check existence and ownership before accepting and parsing a potentially
		// large upload. Keep the final ownership predicate on UPDATE as well.
		var ownerID int64
		if err := st.DB.QueryRow(`SELECT owner_id FROM games WHERE id=?`, id).Scan(&ownerID); err == sql.ErrNoRows {
			errJSON(w, http.StatusNotFound, "game not found or not owned by you")
			return
		} else if err != nil {
			errJSON(w, http.StatusInternalServerError, "game lookup failed")
			return
		}
		if ownerID != uid {
			errJSON(w, http.StatusNotFound, "game not found or not owned by you")
			return
		}
		if r.ContentLength > uploadLimit {
			errJSON(w, http.StatusRequestEntityTooLarge, "ATPF exceeds allowed size")
			return
		}
		contentType := strings.ToLower(strings.TrimSpace(strings.Split(r.Header.Get("Content-Type"), ";")[0]))
		var raw []byte
		switch contentType {
		case "application/octet-stream", "application/atpf":
			limited := io.LimitReader(r.Body, uploadLimit+1)
			raw, err = io.ReadAll(limited)
			if err != nil {
				var tooLarge *http.MaxBytesError
				if errors.As(err, &tooLarge) {
					errJSON(w, http.StatusRequestEntityTooLarge, "request body exceeds the configured size limit")
				} else {
					errJSON(w, 400, "could not read ATPF upload")
				}
				return
			}
			if int64(len(raw)) > uploadLimit {
				errJSON(w, 413, "ATPF exceeds allowed size")
				return
			}
		case "application/json", "":
			var body struct {
				ATPFB64 string `json:"atpf_b64"`
			}
			if err := decode(r, &body); err != nil || body.ATPFB64 == "" {
				decodeFailure(w, err, `provide raw .ATPF body or {"atpf_b64":"..."}`)
				return
			}
			if int64(base64.StdEncoding.DecodedLen(len(body.ATPFB64))) > uploadLimit {
				errJSON(w, 413, "ATPF exceeds allowed size")
				return
			}
			raw, err = base64.StdEncoding.DecodeString(body.ATPFB64)
			if err != nil {
				errJSON(w, 400, "atpf_b64 must contain valid standard base64")
				return
			}
		default:
			errJSON(w, 415, "content type must be application/atpf, application/octet-stream, or application/json")
			return
		}
		if int64(len(raw)) > uploadLimit {
			errJSON(w, 413, "ATPF exceeds allowed size")
			return
		}
		if err := formats.ValidateATPF(raw); err != nil {
			errJSON(w, 400, "invalid .ATPF: "+err.Error())
			return
		}
		// Serialize publishing with dependency edits. Both operations acquire a
		// write lock on the same game row before inspecting or mutating game_assets.
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "publishing temporarily unavailable")
			return
		}
		defer tx.Rollback()
		if _, err := tx.Exec(`UPDATE games SET published=0 WHERE id=? AND owner_id=?`, id, uid); err != nil {
			errJSON(w, 500, "could not lock game for publishing")
			return
		}
		var lockedOwner int64
		if err := tx.QueryRow(`SELECT owner_id FROM games WHERE id=?`, id).Scan(&lockedOwner); err == sql.ErrNoRows {
			errJSON(w, 404, "not found or not owned")
			return
		} else if err != nil {
			errJSON(w, 500, "could not verify game ownership")
			return
		}
		if lockedOwner != uid {
			errJSON(w, 404, "not found or not owned")
			return
		}
		// Validate every declared dependency before making the game public.
		depRows, depErr := tx.Query(`SELECT a.asset_blob,a.sha256 FROM game_assets ga JOIN development_assets a ON a.id=ga.asset_id WHERE ga.game_id=?`, id)
		if depErr != nil {
			errJSON(w, 500, "could not verify game dependencies")
			return
		}
		for depRows.Next() {
			var depBlob []byte
			var expected string
			if scanErr := depRows.Scan(&depBlob, &expected); scanErr != nil {
				depRows.Close()
				errJSON(w, 500, "could not read game dependency")
				return
			}
			sum := sha256.Sum256(depBlob)
			if hex.EncodeToString(sum[:]) != expected {
				depRows.Close()
				errJSON(w, 409, "a game dependency failed its integrity check")
				return
			}
		}
		if depErr = depRows.Err(); depErr != nil {
			depRows.Close()
			errJSON(w, 500, "could not verify game dependencies")
			return
		}
		depRows.Close()
		publishedAt := time.Now().Unix()
		digest := sha256.Sum256(raw)
		checksum := hex.EncodeToString(digest[:])
		var nextVersion int64
		if err := tx.QueryRow(`SELECT COALESCE(MAX(version_number),0)+1 FROM game_versions WHERE game_id=?`, id).Scan(&nextVersion); err != nil {
			errJSON(w, 500, "could not allocate the next game version")
			return
		}
		if _, err := tx.Exec(`INSERT INTO game_versions(game_id,owner_id,version_number,atpf_blob,sha256,created_at) VALUES(?,?,?,?,?,?)`,
			id, uid, nextVersion, raw, checksum, publishedAt); err != nil {
			errJSON(w, 500, "could not save game version history")
			return
		}
		if _, err := tx.Exec(`UPDATE games SET atpf_blob=?,published=1,updated_at=? WHERE id=? AND owner_id=?`, raw, publishedAt, id, uid); err != nil {
			errJSON(w, 500, "publish failed")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "could not commit publication")
			return
		}
		ok(w, map[string]any{
			"published":  true,
			"game_id":    id,
			"version":    nextVersion,
			"bytes":      len(raw),
			"sha256":     checksum,
			"updated_at": publishedAt,
		})
	}
}

func DownloadGame(st *store.Store, managers ...*auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var am *auth.Manager
		if len(managers) > 0 {
			am = managers[0]
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid game id")
			return
		}
		var blob []byte
		var published bool
		var ownerID int64
		err = st.DB.QueryRow(`SELECT atpf_blob,published,owner_id FROM games WHERE id=?`, id).Scan(&blob, &published, &ownerID)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "game not published")
			return
		}
		if err != nil {
			errJSON(w, 500, "game download failed")
			return
		}
		if len(blob) == 0 {
			errJSON(w, 404, "game has no saved place file")
			return
		}
		if !published {
			// Unpublished drafts are only downloadable by their owner.
			uid, authenticated := requireAuth(st, am, w, r)
			if !authenticated {
				return
			}
			if uid != ownerID {
				errJSON(w, 404, "game not found")
				return
			}
		} else {
			visible, visibilityErr := userFeatureVisible(st, am, r, ownerID, "games_visibility")
			if visibilityErr != nil {
				errJSON(w, 500, "game privacy settings could not be read")
				return
			}
			if !visible {
				uid, authenticated := requireAuth(st, am, w, r)
				if !authenticated {
					return
				}
				if uid != ownerID {
					errJSON(w, 404, "game not found")
					return
				}
			}
		}
		w.Header().Set("Content-Type", "application/atpf")
		w.Header().Set("Content-Disposition", `attachment; filename="place.atpf"`)
		w.Header().Set("Content-Length", itoa(int64(len(blob))))
		_, _ = w.Write(blob)
	}
}

// GetGamePublishStatus allows Studio to reconcile a publish request after a
// network timeout without blindly uploading the same project again.
func GetGamePublishStatus(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, http.StatusBadRequest, "invalid game id")
			return
		}
		var ownerID int64
		var blob []byte
		var published bool
		var updatedAt int64
		err = st.DB.QueryRow(`SELECT owner_id,atpf_blob,published,updated_at FROM games WHERE id=?`, id).Scan(&ownerID, &blob, &published, &updatedAt)
		if err == sql.ErrNoRows || (err == nil && ownerID != uid) {
			errJSON(w, http.StatusNotFound, "game not found or not owned by you")
			return
		}
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "publish status lookup failed")
			return
		}
		payload := map[string]any{"game_id": id, "published": published, "bytes": len(blob), "updated_at": updatedAt}
		if published && len(blob) > 0 {
			sum := sha256.Sum256(blob)
			payload["sha256"] = hex.EncodeToString(sum[:])
		} else {
			payload["sha256"] = ""
		}
		ok(w, payload)
	}
}

// ListGameVersions returns immutable, published ATPF snapshots owned by the caller.
func ListGameVersions(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid game id")
			return
		}
		var owner int64
		if err := st.DB.QueryRow(`SELECT owner_id FROM games WHERE id=?`, id).Scan(&owner); err == sql.ErrNoRows {
			errJSON(w, 404, "game not found or not owned by you")
			return
		} else if err != nil {
			errJSON(w, 500, "game lookup failed")
			return
		}
		if owner != uid {
			errJSON(w, 404, "game not found or not owned by you")
			return
		}
		rows, err := st.DB.Query(`SELECT id,version_number,LENGTH(atpf_blob),sha256,created_at FROM game_versions WHERE game_id=? AND owner_id=? ORDER BY version_number DESC LIMIT 100`, id, uid)
		if err != nil {
			errJSON(w, 500, "game version history lookup failed")
			return
		}
		defer rows.Close()
		out := make([]map[string]any, 0)
		for rows.Next() {
			var versionID, number, size, createdAt int64
			var digest string
			if err := rows.Scan(&versionID, &number, &size, &digest, &createdAt); err != nil {
				errJSON(w, 500, "game version data could not be read")
				return
			}
			out = append(out, map[string]any{"id": versionID, "version": number, "bytes": size, "sha256": digest, "created_at": createdAt})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "game version history lookup failed")
			return
		}
		ok(w, out)
	}
}

// DownloadGameVersion serves immutable version snapshots to the game owner and
// to users who can see the currently published game. Matchmaking returns this
// exact version ID so a publication racing with a join cannot swap the build.
func DownloadGameVersion(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		gameID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid game id")
			return
		}
		versionID, err := pathInt(r, "version_id")
		if err != nil {
			errJSON(w, 400, "invalid version id")
			return
		}
		var blob []byte
		var number, versionOwner int64
		var expectedDigest string
		err = st.DB.QueryRow(`SELECT atpf_blob,version_number,sha256,owner_id FROM game_versions WHERE id=? AND game_id=?`, versionID, gameID).Scan(&blob, &number, &expectedDigest, &versionOwner)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "game version not found")
			return
		}
		if err != nil {
			errJSON(w, 500, "game version download failed")
			return
		}
		if uid != versionOwner {
			var gameOwner int64
			var published bool
			if err := st.DB.QueryRow(`SELECT owner_id,published FROM games WHERE id=?`, gameID).Scan(&gameOwner, &published); err != nil || !published {
				errJSON(w, 404, "game version not found")
				return
			}
			visible, visibilityErr := userFeatureVisible(st, am, r, gameOwner, "games_visibility")
			if visibilityErr != nil {
				errJSON(w, 500, "game privacy settings could not be read")
				return
			}
			if !visible {
				errJSON(w, 404, "game version not found")
				return
			}
		}
		digest := sha256.Sum256(blob)
		if hex.EncodeToString(digest[:]) != expectedDigest {
			errJSON(w, 409, "game version failed its integrity check")
			return
		}
		w.Header().Set("Content-Type", "application/atpf")
		w.Header().Set("Content-Disposition", `attachment; filename="game-version-`+strconv.FormatInt(number, 10)+`.atpf"`)
		w.Header().Set("Content-Length", strconv.Itoa(len(blob)))
		_, _ = w.Write(blob)
	}
}

// DeleteGame permanently deletes a game owned by the authenticated creator.
func DeleteGame(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid game id")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "game deletion temporarily unavailable")
			return
		}
		defer tx.Rollback()
		if _, err := tx.Exec(`DELETE FROM game_assets WHERE game_id=?`, id); err != nil {
			errJSON(w, 500, "could not delete game dependencies")
			return
		}
		if _, err := tx.Exec(`DELETE FROM game_versions WHERE game_id=? AND owner_id=?`, id, uid); err != nil {
			errJSON(w, 500, "could not delete game versions")
			return
		}
		result, err := tx.Exec(`DELETE FROM games WHERE id=? AND owner_id=?`, id, uid)
		if err != nil {
			errJSON(w, 500, "game deletion failed")
			return
		}
		count, _ := result.RowsAffected()
		if count == 0 {
			errJSON(w, 404, "game not found or not owned by you")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "game deletion could not be committed")
			return
		}
		ok(w, map[string]any{"deleted": true, "game_id": id})
	}
}

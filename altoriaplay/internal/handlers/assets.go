package handlers

import (
	"crypto/sha256"
	"database/sql"
	"encoding/base64"
	"encoding/hex"
	"net/http"
	"path/filepath"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/formats"
	"altoriaplay/internal/store"
)

type developmentAsset struct {
	ID          int64  `json:"id"`
	OwnerID     int64  `json:"owner_id"`
	Name        string `json:"name"`
	Description string `json:"description"`
	AssetType   string `json:"asset_type"`
	Format      string `json:"format"`
	SHA256      string `json:"sha256"`
	Visibility  string `json:"visibility"`
	Bytes       int    `json:"bytes,omitempty"`
	CreatedAt   int64  `json:"created_at"`
	UpdatedAt   int64  `json:"updated_at"`
}

type gameAssetDependency struct {
	Asset    developmentAsset `json:"asset"`
	Required bool             `json:"required"`
}

func normalizeAssetFormat(format, kind string) (string, error) {
	f := strings.ToLower(strings.TrimSpace(format))
	if f == "" {
		f = strings.TrimPrefix(strings.ToLower(filepath.Ext(kind)), ".")
		if f == "" {
			switch strings.ToLower(strings.TrimSpace(kind)) {
			case "model", "mesh", "atpm":
				f = "atpm"
			case "xml", "atxm":
				f = "atxm"
			case "game", "place", "atpf":
				f = "atpf"
			}
		}
	}
	switch f {
	case "atpf", "atpm", "atxm", "png", "jpg", "jpeg", "webp", "gif", "obj", "glb", "gltf", "wav", "ogg", "mp3", "mp4", "bin":
		return f, nil
	default:
		return "", sql.ErrNoRows
	}
}

func validDevelopmentBlob(kind, format string, raw []byte) error {
	switch format {
	case "atpf":
		return formats.ValidateATPF(raw)
	case "atpm":
		_, err := formats.DecodeATPM(raw)
		return err
	case "atxm":
		_, err := formats.DecodeATXM(raw)
		return err
	default:
		if len(raw) == 0 || len(raw) > formats.MaxAssetBytes {
			return sql.ErrNoRows
		}
		// Opaque media formats are stored as bytes; the declared MIME/extension is metadata only.
		return nil
	}
}

func CreateDevelopmentAsset(st *store.Store, am *auth.Manager, maxBytes int64) http.HandlerFunc {
	if maxBytes <= 0 || maxBytes > formats.MaxAssetBytes {
		maxBytes = formats.MaxAssetBytes
	}
	return func(w http.ResponseWriter, r *http.Request) {
		uid, okAuth := requireAuth(st, am, w, r)
		if !okAuth {
			return
		}
		var b struct {
			Name        string `json:"name"`
			Description string `json:"description"`
			AssetType   string `json:"asset_type"`
			Format      string `json:"format"`
			Data        string `json:"data_b64"`
			Visibility  string `json:"visibility"`
		}
		if err := decode(r, &b); err != nil {
			decodeFailure(w, err, "invalid asset JSON")
			return
		}
		b.Name = strings.TrimSpace(b.Name)
		b.AssetType = strings.ToLower(strings.TrimSpace(b.AssetType))
		if b.Name == "" || len(b.Name) > 128 || len(b.Description) > 4000 {
			errJSON(w, 400, "name (1-128 characters) and description (maximum 4000 characters) are required")
			return
		}
		if b.Visibility == "" {
			b.Visibility = "private"
		}
		if b.Visibility != "private" && b.Visibility != "public" {
			errJSON(w, 400, "visibility must be private or public")
			return
		}
		format, err := normalizeAssetFormat(b.Format, b.AssetType)
		if err != nil {
			errJSON(w, 400, "unsupported asset format")
			return
		}
		if b.AssetType == "" {
			b.AssetType = format
		}
		if b.Data == "" || int64(base64.StdEncoding.DecodedLen(len(b.Data))) > maxBytes {
			errJSON(w, 413, "asset data is missing or exceeds the configured limit")
			return
		}
		raw, err := base64.StdEncoding.DecodeString(b.Data)
		if err != nil || int64(len(raw)) == 0 || int64(len(raw)) > maxBytes {
			errJSON(w, 400, "data_b64 must contain a non-empty, size-limited base64 payload")
			return
		}
		if err := validDevelopmentBlob(b.AssetType, format, raw); err != nil {
			errJSON(w, 400, "asset format validation failed: "+err.Error())
			return
		}
		sum := sha256.Sum256(raw)
		digest := hex.EncodeToString(sum[:])
		now := time.Now().Unix()
		res, err := st.DB.Exec(`INSERT INTO development_assets(owner_id,name,description,asset_type,format,asset_blob,sha256,visibility,created_at,updated_at) VALUES(?,?,?,?,?,?,?,?,?,?)`, uid, b.Name, b.Description, b.AssetType, format, raw, digest, b.Visibility, now, now)
		if err != nil {
			errJSON(w, 500, "could not store development asset")
			return
		}
		id, err := res.LastInsertId()
		if err != nil {
			errJSON(w, 500, "asset stored but identifier could not be read")
			return
		}
		ok(w, map[string]any{"id": id, "sha256": digest, "bytes": len(raw), "format": format})
	}
}

func ListDevelopmentAssets(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := authUserID(st, am, r)
		rows, err := st.DB.Query(`SELECT id,owner_id,name,description,asset_type,format,sha256,visibility,created_at,updated_at FROM development_assets WHERE visibility='public' OR owner_id=? ORDER BY updated_at DESC LIMIT 200`, func() int64 {
			if authenticated {
				return uid
			}
			return -1
		}())
		if err != nil {
			errJSON(w, 500, "asset listing failed")
			return
		}
		defer rows.Close()
		out := []developmentAsset{}
		for rows.Next() {
			var a developmentAsset
			if err := rows.Scan(&a.ID, &a.OwnerID, &a.Name, &a.Description, &a.AssetType, &a.Format, &a.SHA256, &a.Visibility, &a.CreatedAt, &a.UpdatedAt); err != nil {
				errJSON(w, 500, "asset data could not be read")
				return
			}
			out = append(out, a)
		}
		if rows.Err() != nil {
			errJSON(w, 500, "asset listing failed")
			return
		}
		ok(w, out)
	}
}

// authUserID is deliberately non-failing for public asset listings.
func authUserID(st *store.Store, am *auth.Manager, r *http.Request) (int64, bool) {
	if am == nil {
		return 0, false
	}
	header := strings.TrimSpace(r.Header.Get("Authorization"))
	if len(header) < 7 || !strings.EqualFold(header[:7], "Bearer ") {
		return 0, false
	}
	uid, err := am.Resolve(st, strings.TrimSpace(header[7:]))
	if err != nil || uid <= 0 {
		return 0, false
	}
	return uid, true
}

func GetDevelopmentAsset(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid asset id")
			return
		}
		var a developmentAsset
		var blob []byte
		err = st.DB.QueryRow(`SELECT id,owner_id,name,description,asset_type,format,sha256,visibility,created_at,updated_at,asset_blob FROM development_assets WHERE id=?`, id).Scan(&a.ID, &a.OwnerID, &a.Name, &a.Description, &a.AssetType, &a.Format, &a.SHA256, &a.Visibility, &a.CreatedAt, &a.UpdatedAt, &blob)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "asset not found")
			return
		}
		if err != nil {
			errJSON(w, 500, "asset lookup failed")
			return
		}
		uid, authd := authUserID(st, am, r)
		if a.Visibility != "public" && (!authd || uid != a.OwnerID) {
			errJSON(w, 404, "asset not found")
			return
		}
		a.Bytes = len(blob)
		ok(w, a)
	}
}

func DownloadDevelopmentAsset(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid asset id")
			return
		}
		var owner int64
		var visibility, format string
		var blob []byte
		var digest string
		err = st.DB.QueryRow(`SELECT owner_id,visibility,format,asset_blob,sha256 FROM development_assets WHERE id=?`, id).Scan(&owner, &visibility, &format, &blob, &digest)
		if err == sql.ErrNoRows {
			http.NotFound(w, r)
			return
		}
		if err != nil {
			errJSON(w, 500, "asset download failed")
			return
		}
		uid, authd := authUserID(st, am, r)
		if visibility != "public" && (!authd || uid != owner) {
			http.NotFound(w, r)
			return
		}
		sum := sha256.Sum256(blob)
		if hex.EncodeToString(sum[:]) != digest {
			errJSON(w, 500, "stored asset checksum mismatch")
			return
		}
		w.Header().Set("Content-Type", "application/octet-stream")
		w.Header().Set("Content-Disposition", `attachment; filename="asset.`+format+`"`)
		w.Header().Set("ETag", `"`+digest+`"`)
		w.Header().Set("X-Content-Type-Options", "nosniff")
		_, _ = w.Write(blob)
	}
}

func UpdateDevelopmentAsset(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, okAuth := requireAuth(st, am, w, r)
		if !okAuth {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid asset id")
			return
		}
		var b struct {
			Name        string `json:"name"`
			Description string `json:"description"`
			Visibility  string `json:"visibility"`
		}
		if err := decode(r, &b); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		if len(b.Name) > 128 || len(b.Description) > 4000 || (b.Visibility != "" && b.Visibility != "private" && b.Visibility != "public") {
			errJSON(w, 400, "invalid asset metadata")
			return
		}
		res, err := st.DB.Exec(`UPDATE development_assets SET name=COALESCE(NULLIF(?,''),name),description=COALESCE(NULLIF(?,''),description),visibility=COALESCE(NULLIF(?,''),visibility),updated_at=? WHERE id=? AND owner_id=?`, strings.TrimSpace(b.Name), b.Description, b.Visibility, time.Now().Unix(), id, uid)
		if err != nil {
			errJSON(w, 500, "asset update failed")
			return
		}
		n, _ := res.RowsAffected()
		if n == 0 {
			errJSON(w, 404, "asset not found or not owned")
			return
		}
		ok(w, map[string]any{"updated": true})
	}
}

func DeleteDevelopmentAsset(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, okAuth := requireAuth(st, am, w, r)
		if !okAuth {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid asset id")
			return
		}
		var refs int
		if err := st.DB.QueryRow(`SELECT COUNT(*) FROM game_assets WHERE asset_id=?`, id).Scan(&refs); err != nil {
			errJSON(w, 500, "dependency lookup failed")
			return
		}
		if refs > 0 {
			errJSON(w, 409, "asset is referenced by one or more games; remove dependencies first")
			return
		}
		res, err := st.DB.Exec(`DELETE FROM development_assets WHERE id=? AND owner_id=?`, id, uid)
		if err != nil {
			errJSON(w, 500, "asset deletion failed")
			return
		}
		n, _ := res.RowsAffected()
		if n == 0 {
			errJSON(w, 404, "asset not found or not owned")
			return
		}
		ok(w, map[string]any{"deleted": true})
	}
}

func SetGameAssets(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, okAuth := requireAuth(st, am, w, r)
		if !okAuth {
			return
		}
		gid, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid game id")
			return
		}
		var owner int64
		if err := st.DB.QueryRow(`SELECT owner_id FROM games WHERE id=?`, gid).Scan(&owner); err == sql.ErrNoRows {
			errJSON(w, 404, "game not found")
			return
		} else if err != nil {
			errJSON(w, 500, "game lookup failed")
			return
		}
		if owner != uid {
			errJSON(w, 404, "game not found")
			return
		}
		var b struct {
			Assets []struct {
				ID       int64 `json:"asset_id"`
				Required *bool `json:"required"`
			} `json:"assets"`
		}
		if err := decode(r, &b); err != nil {
			decodeFailure(w, err, "expected assets array")
			return
		}
		if len(b.Assets) > 1000 {
			errJSON(w, 400, "maximum 1000 dependencies per game")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "dependency update unavailable")
			return
		}
		defer tx.Rollback()
		// Lock the game row before changing its dependency set. This serializes
		// dependency edits with publishing on SQLite, PostgreSQL, and MySQL.
		now := time.Now().Unix()
		if _, err := tx.Exec(`UPDATE games SET published=0,updated_at=? WHERE id=? AND owner_id=?`, now, gid, uid); err != nil {
			errJSON(w, 500, "could not lock game for dependency update")
			return
		}
		var lockedOwner int64
		if err := tx.QueryRow(`SELECT owner_id FROM games WHERE id=?`, gid).Scan(&lockedOwner); err == sql.ErrNoRows {
			errJSON(w, 404, "game not found")
			return
		} else if err != nil {
			errJSON(w, 500, "could not verify game ownership")
			return
		}
		if lockedOwner != uid {
			errJSON(w, 404, "game not found")
			return
		}
		if _, err := tx.Exec(`DELETE FROM game_assets WHERE game_id=?`, gid); err != nil {
			errJSON(w, 500, "could not replace dependencies")
			return
		}
		for _, dep := range b.Assets {
			if dep.ID <= 0 {
				errJSON(w, 400, "invalid asset_id")
				return
			}
			var assetOwner int64
			if err := tx.QueryRow(`SELECT owner_id FROM development_assets WHERE id=?`, dep.ID).Scan(&assetOwner); err != nil {
				errJSON(w, 400, "development asset does not exist")
				return
			}
			if assetOwner != uid {
				errJSON(w, 403, "all game dependencies must be owned by the game owner")
				return
			}
			required := 1
			if dep.Required != nil && !*dep.Required {
				required = 0
			}
			if _, err := tx.Exec(`INSERT INTO game_assets(game_id,asset_id,required,created_at) VALUES(?,?,?,?)`, gid, dep.ID, required, now); err != nil {
				errJSON(w, 500, "could not save game dependency")
				return
			}
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "could not commit dependencies")
			return
		}
		ok(w, map[string]any{"game_id": gid, "dependencies": len(b.Assets), "republish_required": true})
	}
}

func ListGameAssets(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		gid, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid game id")
			return
		}
		var owner int64
		var published bool
		if err := st.DB.QueryRow(`SELECT owner_id,published FROM games WHERE id=?`, gid).Scan(&owner, &published); err == sql.ErrNoRows {
			errJSON(w, 404, "game not found")
			return
		} else if err != nil {
			errJSON(w, 500, "game lookup failed")
			return
		}
		if !published {
			uid, okAuth := requireAuth(st, am, w, r)
			if !okAuth {
				return
			}
			if uid != owner {
				errJSON(w, 404, "game not found")
				return
			}
		} else {
			visible, visibilityErr := userFeatureVisible(st, am, r, owner, "games_visibility")
			if visibilityErr != nil {
				errJSON(w, 500, "game privacy settings could not be read")
				return
			}
			if !visible {
				errJSON(w, 404, "game not found")
				return
			}
		}
		rows, err := st.DB.Query(`SELECT a.id,a.owner_id,a.name,a.description,a.asset_type,a.format,a.sha256,a.visibility,a.created_at,a.updated_at,ga.required FROM game_assets ga JOIN development_assets a ON a.id=ga.asset_id WHERE ga.game_id=? ORDER BY a.id`, gid)
		if err != nil {
			errJSON(w, 500, "dependency lookup failed")
			return
		}
		defer rows.Close()
		out := make([]gameAssetDependency, 0)
		for rows.Next() {
			var a developmentAsset
			var required int
			if err := rows.Scan(&a.ID, &a.OwnerID, &a.Name, &a.Description, &a.AssetType, &a.Format, &a.SHA256, &a.Visibility, &a.CreatedAt, &a.UpdatedAt, &required); err != nil {
				errJSON(w, 500, "dependency data could not be read")
				return
			}
			out = append(out, gameAssetDependency{Asset: a, Required: required != 0})
		}
		if rows.Err() != nil {
			errJSON(w, 500, "dependency lookup failed")
			return
		}
		ok(w, out)
	}
}

func DownloadCatalogAsset(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid catalog item id")
			return
		}
		var owner, price int64
		var published bool
		var kind string
		var blob []byte
		err = st.DB.QueryRow(`SELECT creator_id,price_bricks,published,asset_type,asset_blob FROM catalog_items WHERE id=?`, id).Scan(&owner, &price, &published, &kind, &blob)
		if err == sql.ErrNoRows {
			http.NotFound(w, r)
			return
		}
		if err != nil {
			errJSON(w, 500, "catalog asset lookup failed")
			return
		}
		if !published {
			uid, okAuth := requireAuth(st, am, w, r)
			if !okAuth {
				return
			}
			if uid != owner {
				http.NotFound(w, r)
				return
			}
		} else if price > 0 {
			uid, okAuth := requireAuth(st, am, w, r)
			if !okAuth {
				return
			}
			if uid != owner {
				var owns int
				if err := st.DB.QueryRow(`SELECT COUNT(*) FROM user_inventory WHERE user_id=? AND catalog_item_id=?`, uid, id).Scan(&owns); err != nil {
					errJSON(w, 500, "catalog ownership lookup failed")
					return
				}
				if owns == 0 {
					http.Error(w, "purchase required", http.StatusForbidden)
					return
				}
			}
		}
		if len(blob) == 0 {
			errJSON(w, 404, "catalog asset has no content")
			return
		}
		ext := strings.ToLower(kind)
		switch ext {
		case "model", "mesh":
			ext = "atpm"
		case "xml":
			ext = "atxm"
		case "game", "place":
			ext = "atpf"
		}
		if ext == "" {
			ext = "bin"
		}
		sum := sha256.Sum256(blob)
		w.Header().Set("Content-Type", "application/octet-stream")
		w.Header().Set("Content-Disposition", `attachment; filename="catalog-asset.`+ext+`"`)
		w.Header().Set("X-Asset-Type", kind)
		w.Header().Set("ETag", `"`+hex.EncodeToString(sum[:])+`"`)
		w.Header().Set("X-Content-Type-Options", "nosniff")
		_, _ = w.Write(blob)
	}
}

// DownloadGameAsset serves a dependency through a published game. A private
// development asset remains private everywhere else, but a game owner may
// intentionally publish it as a dependency of that game.
func DownloadGameAsset(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		gid, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid game id")
			return
		}
		aid, err := pathInt(r, "asset_id")
		if err != nil {
			errJSON(w, 400, "invalid asset id")
			return
		}
		var owner int64
		var published bool
		if err := st.DB.QueryRow(`SELECT owner_id,published FROM games WHERE id=?`, gid).Scan(&owner, &published); err == sql.ErrNoRows {
			http.NotFound(w, r)
			return
		} else if err != nil {
			errJSON(w, 500, "game lookup failed")
			return
		}
		if !published {
			uid, authenticated := requireAuth(st, am, w, r)
			if !authenticated {
				return
			}
			if uid != owner {
				http.NotFound(w, r)
				return
			}
		} else {
			visible, visibilityErr := userFeatureVisible(st, am, r, owner, "games_visibility")
			if visibilityErr != nil {
				errJSON(w, 500, "game privacy settings could not be read")
				return
			}
			if !visible {
				http.NotFound(w, r)
				return
			}
		}
		var format, digest string
		var blob []byte
		err = st.DB.QueryRow(`SELECT a.format,a.sha256,a.asset_blob FROM game_assets ga JOIN development_assets a ON a.id=ga.asset_id WHERE ga.game_id=? AND ga.asset_id=?`, gid, aid).Scan(&format, &digest, &blob)
		if err == sql.ErrNoRows {
			http.NotFound(w, r)
			return
		}
		if err != nil {
			errJSON(w, 500, "game dependency lookup failed")
			return
		}
		sum := sha256.Sum256(blob)
		if hex.EncodeToString(sum[:]) != digest {
			errJSON(w, 500, "stored asset checksum mismatch")
			return
		}
		w.Header().Set("Content-Type", "application/octet-stream")
		w.Header().Set("Content-Disposition", `attachment; filename="asset.`+format+`"`)
		w.Header().Set("ETag", `"`+digest+`"`)
		w.Header().Set("X-Content-Type-Options", "nosniff")
		_, _ = w.Write(blob)
	}
}

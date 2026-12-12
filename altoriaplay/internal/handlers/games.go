package handlers

import (
	"database/sql"
	"encoding/base64"
	"io"
	"net/http"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/formats"
	"altoriaplay/internal/store"
)

func ListGames(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, err := st.DB.Query(
			`SELECT id,owner_id,name,description,published,created_at,updated_at
			 FROM games WHERE published=1 ORDER BY updated_at DESC LIMIT 200`)
		if err != nil {
			errJSON(w, 500, "games lookup failed")
			return
		}
		defer rows.Close()
		out := []store.Game{}
		for rows.Next() {
			var g store.Game
			_ = rows.Scan(&g.ID, &g.OwnerID, &g.Name, &g.Description, &g.Published, &g.CreatedAt, &g.UpdatedAt)
			out = append(out, g)
		}
		ok(w, out)
	}
}

func CreateGame(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		var body struct{ Name, Description string }
		if err := decode(r, &body); err != nil || body.Name == "" {
			errJSON(w, 400, "name required")
			return
		}
		now := time.Now().Unix()
		res, _ := st.DB.Exec(
			`INSERT INTO games(owner_id,name,description,published,created_at,updated_at) VALUES(?,?,?,0,?,?)`,
			uid, body.Name, body.Description, now, now)
		id, _ := res.LastInsertId()
		ok(w, map[string]any{"id": id})
	}
}

func GetGame(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, _ := pathInt(r, "id")
		var g store.Game
		err := st.DB.QueryRow(
			`SELECT id,owner_id,name,description,published,created_at,updated_at FROM games WHERE id=?`, id).
			Scan(&g.ID, &g.OwnerID, &g.Name, &g.Description, &g.Published, &g.CreatedAt, &g.UpdatedAt)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "game not found")
			return
		}
		if err != nil {
			errJSON(w, 500, "lookup failed")
			return
		}
		ok(w, g)
	}
}

func UpdateGame(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		id, _ := pathInt(r, "id")
		var body struct{ Name, Description string }
		if err := decode(r, &body); err != nil {
			errJSON(w, 400, "invalid JSON body")
			return
		}
		res, err := st.DB.Exec(
			`UPDATE games SET name=COALESCE(NULLIF(?,''),name),
			                  description=COALESCE(NULLIF(?,''),description),
			                  updated_at=? WHERE id=? AND owner_id=?`,
			body.Name, body.Description, time.Now().Unix(), id, uid)
		if err != nil {
			errJSON(w, 500, "update failed")
			return
		}
		n, _ := res.RowsAffected()
		if n == 0 {
			errJSON(w, 404, "not found or not owned")
			return
		}
		ok(w, map[string]any{"updated": true})
	}
}

func PublishGame(st *store.Store, am *auth.Manager, maxBytes int64) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, ok2 := requireAuth(st, am, w, r)
		if !ok2 {
			return
		}
		id, _ := pathInt(r, "id")

		var raw []byte
		ct := r.Header.Get("Content-Type")
		if ct == "application/octet-stream" || ct == "application/atpf" {
			raw, _ = io.ReadAll(io.LimitReader(r.Body, maxBytes))
		} else {
			var body struct {
				AtpfB64 string `json:"atpf_b64"`
			}
			if err := decode(r, &body); err != nil || body.AtpfB64 == "" {
				errJSON(w, 400, `provide raw .ATPF body or {"atpf_b64":"..."}`)
				return
			}
			raw, _ = base64.StdEncoding.DecodeString(body.AtpfB64)
			if int64(len(raw)) > maxBytes {
				errJSON(w, 413, "ATPF exceeds allowed size")
				return
			}
		}
		if err := formats.ValidateATPF(raw); err != nil {
			errJSON(w, 400, "invalid .ATPF: "+err.Error())
			return
		}
		res, err := st.DB.Exec(
			`UPDATE games SET atpf_blob=?, published=1, updated_at=? WHERE id=? AND owner_id=?`,
			raw, time.Now().Unix(), id, uid)
		if err != nil {
			errJSON(w, 500, "publish failed")
			return
		}
		n, _ := res.RowsAffected()
		if n == 0 {
			errJSON(w, 404, "not found or not owned")
			return
		}
		ok(w, map[string]any{"published": true, "bytes": len(raw)})
	}
}

func DownloadGame(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, _ := pathInt(r, "id")
		var blob []byte
		var published bool
		err := st.DB.QueryRow(`SELECT atpf_blob,published FROM games WHERE id=?`, id).Scan(&blob, &published)
		if err != nil || !published || blob == nil {
			errJSON(w, 404, "game not published")
			return
		}
		w.Header().Set("Content-Type", "application/atpf")
		w.Header().Set("Content-Disposition", "attachment; filename=place.atpf")
		_, _ = w.Write(blob)
	}
}

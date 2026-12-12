package handlers

import (
	"database/sql"
	"encoding/json"
	"net/http"
	"net/url"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func ListGroups(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		rows, err := st.DB.Query(`SELECT id,name,description,owner_id,config_json,created_at,icon_url,cover_url FROM groups ORDER BY id DESC LIMIT 200`)
		if err != nil {
			errJSON(w, 500, "groups lookup failed")
			return
		}
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id, ownerID, createdAt int64
			var name, description, configJSON, iconURL, coverURL string
			if err := rows.Scan(&id, &name, &description, &ownerID, &configJSON, &createdAt, &iconURL, &coverURL); err != nil {
				errJSON(w, 500, "group data could not be read")
				return
			}
			var cfg any
			if json.Unmarshal([]byte(configJSON), &cfg) != nil {
				cfg = map[string]any{}
			}
			out = append(out, map[string]any{"id": id, "name": name, "description": description, "owner_id": ownerID, "config": cfg, "created_at": createdAt, "icon_url": iconURL, "cover_url": coverURL})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "group data could not be read")
			return
		}
		ok(w, out)
	}
}

func CreateGroup(st *store.Store, am *auth.Manager, defaultConfig map[string]any, maxGroupsPerUser int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			Name        string `json:"name"`
			Description string `json:"description"`
			IconURL     string `json:"icon_url"`
			CoverURL    string `json:"cover_url"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		body.Name = strings.TrimSpace(body.Name)
		if maxGroupsPerUser > 0 {
			var count int
			if err := st.DB.QueryRow(`SELECT COUNT(*) FROM groups WHERE owner_id=?`, uid).Scan(&count); err != nil {
				errJSON(w, 500, "Could not check group ownership limit")
				return
			}
			if count >= maxGroupsPerUser {
				errJSON(w, 409, "You have reached the group creation limit")
				return
			}
		}
		if body.Name == "" || len(body.Name) > 64 || len(body.Description) > 1000 || !validGroupImageURL(body.IconURL) || !validGroupImageURL(body.CoverURL) {
			errJSON(w, 400, "Name (1-64 characters), description (max 1000 characters), and valid HTTP(S) icon/cover URLs are required")
			return
		}
		groupConfig := defaultConfig
		if groupConfig == nil {
			groupConfig = map[string]any{"join_policy": "open", "max_members": 500}
		}
		configBytes, err := json.Marshal(groupConfig)
		if err != nil {
			errJSON(w, 500, "default group configuration is invalid")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "group creation temporarily unavailable")
			return
		}
		defer tx.Rollback()
		res, err := tx.Exec(`INSERT INTO groups(name,description,owner_id,config_json,created_at,icon_url,cover_url) VALUES(?,?,?,?,?,?,?)`, body.Name, body.Description, uid, string(configBytes), time.Now().Unix(), body.IconURL, body.CoverURL)
		if err != nil {
			errJSON(w, 500, "could not create group")
			return
		}
		id, err := res.LastInsertId()
		if err != nil {
			errJSON(w, 500, "could not read group id")
			return
		}
		if _, err := tx.Exec(`INSERT INTO group_members(group_id,user_id,role) VALUES(?,?,'owner')`, id, uid); err != nil {
			errJSON(w, 500, "could not initialize group owner")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "could not complete group creation")
			return
		}
		ok(w, map[string]any{"id": id})
	}
}

func GetGroup(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid group id")
			return
		}
		var gid, ownerID, createdAt int64
		var name, description, configJSON, iconURL, coverURL string
		err = st.DB.QueryRow(`SELECT id,name,description,owner_id,config_json,created_at,icon_url,cover_url FROM groups WHERE id=?`, id).Scan(&gid, &name, &description, &ownerID, &configJSON, &createdAt, &iconURL, &coverURL)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "group not found")
			return
		}
		if err != nil {
			errJSON(w, 500, "group lookup failed")
			return
		}
		rows, err := st.DB.Query(`SELECT gm.user_id,gm.role,u.username,u.display_name FROM group_members gm JOIN users u ON u.id=gm.user_id WHERE gm.group_id=? ORDER BY CASE gm.role WHEN 'owner' THEN 0 ELSE 1 END,gm.user_id LIMIT 500`, id)
		if err != nil {
			errJSON(w, 500, "group members lookup failed")
			return
		}
		defer rows.Close()
		members := []map[string]any{}
		for rows.Next() {
			var userID int64
			var role, username, displayName string
			if err := rows.Scan(&userID, &role, &username, &displayName); err != nil {
				errJSON(w, 500, "group member data could not be read")
				return
			}
			members = append(members, map[string]any{"user_id": userID, "role": role, "username": username, "display_name": displayName})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "group member data could not be read")
			return
		}
		var cfg any
		if json.Unmarshal([]byte(configJSON), &cfg) != nil {
			cfg = map[string]any{}
		}
		ok(w, map[string]any{"id": gid, "name": name, "description": description, "owner_id": ownerID, "config": cfg, "created_at": createdAt, "icon_url": iconURL, "cover_url": coverURL, "members": members})
	}
}

func UpdateGroupConfig(st *store.Store, am *auth.Manager, maxMembersLimit int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid group id")
			return
		}
		var body struct {
			ConfigJSON json.RawMessage `json:"config_json"`
		}
		if err := decode(r, &body); err != nil || len(body.ConfigJSON) == 0 || len(body.ConfigJSON) > 16<<10 {
			decodeFailure(w, err, "config_json must be valid JSON (maximum 16 KiB)")
			return
		}
		var fields map[string]json.RawMessage
		var cfg struct {
			JoinPolicy string `json:"join_policy"`
			MaxMembers int    `json:"max_members"`
		}
		if !isJSONObject(body.ConfigJSON) || json.Unmarshal(body.ConfigJSON, &fields) != nil || json.Unmarshal(body.ConfigJSON, &cfg) != nil {
			errJSON(w, 400, "config_json must be a valid group configuration object")
			return
		}
		for key, raw := range fields {
			if strings.TrimSpace(string(raw)) == "null" {
				errJSON(w, 400, "group settings must not be null")
				return
			}
			if key != "join_policy" && key != "max_members" {
				errJSON(w, 400, "unsupported group setting: "+key)
				return
			}
		}
		if (cfg.JoinPolicy != "" && cfg.JoinPolicy != "open" && cfg.JoinPolicy != "invite_only" && cfg.JoinPolicy != "closed") || cfg.MaxMembers < 0 || cfg.MaxMembers > maxMembersLimit {
			errJSON(w, 400, "config_json has an invalid join_policy or max_members")
			return
		}
		res, err := st.DB.Exec(`UPDATE groups SET config_json=? WHERE id=? AND owner_id=?`, string(body.ConfigJSON), id, uid)
		if err != nil {
			errJSON(w, 500, "group configuration update failed")
			return
		}
		n, err := res.RowsAffected()
		if err != nil {
			errJSON(w, 500, "could not verify group update")
			return
		}
		if n == 0 {
			errJSON(w, 404, "group not found or you are not its owner")
			return
		}
		ok(w, map[string]any{"updated": true})
	}
}

func JoinGroup(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid group id")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "group service temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var ownerID int64
		var cfgJSON string
		if err := tx.QueryRow(`SELECT owner_id,config_json FROM groups WHERE id=?`, id).Scan(&ownerID, &cfgJSON); err == sql.ErrNoRows {
			errJSON(w, 404, "group not found")
			return
		} else if err != nil {
			errJSON(w, 500, "group lookup failed")
			return
		}
		var cfg struct {
			JoinPolicy string `json:"join_policy"`
			MaxMembers int    `json:"max_members"`
		}
		if err := json.Unmarshal([]byte(cfgJSON), &cfg); err != nil {
			errJSON(w, 500, "group configuration is invalid")
			return
		}
		if cfg.JoinPolicy == "" {
			cfg.JoinPolicy = "open"
		}
		if cfg.JoinPolicy != "open" && uid != ownerID {
			errJSON(w, 403, "this group does not allow open joining")
			return
		}
		var existing int
		if err := tx.QueryRow(`SELECT 1 FROM group_members WHERE group_id=? AND user_id=?`, id, uid).Scan(&existing); err == nil {
			if err := tx.Commit(); err != nil {
				errJSON(w, 500, "could not complete membership lookup")
				return
			}
			ok(w, map[string]any{"joined": true, "already_member": true})
			return
		} else if err != sql.ErrNoRows {
			errJSON(w, 500, "could not check group membership")
			return
		}
		maxMembers := cfg.MaxMembers
		if maxMembers <= 0 {
			maxMembers = 500
		}
		var count int
		if err := tx.QueryRow(`SELECT COUNT(*) FROM group_members WHERE group_id=?`, id).Scan(&count); err != nil {
			errJSON(w, 500, "could not check group capacity")
			return
		}
		if count >= maxMembers {
			errJSON(w, 409, "group has reached its member limit")
			return
		}
		if _, err := tx.Exec(`INSERT INTO group_members(group_id,user_id,role) VALUES(?,?,'member')`, id, uid); err != nil {
			errJSON(w, 500, "group join failed")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "could not complete group join")
			return
		}
		ok(w, map[string]any{"joined": true, "already_member": false})
	}
}

// UpdateGroupSettings lets the group owner edit its public identity and imagery.
func UpdateGroupSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		var body struct {
			Name        string `json:"name"`
			Description string `json:"description"`
			IconURL     string `json:"icon_url"`
			CoverURL    string `json:"cover_url"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "Invalid JSON body")
			return
		}
		body.Name = strings.TrimSpace(body.Name)
		if body.Name == "" || len(body.Name) > 64 || len(body.Description) > 1000 || !validGroupImageURL(body.IconURL) || !validGroupImageURL(body.CoverURL) {
			errJSON(w, 400, "Name (1-64 characters), description (max 1000 characters), and valid HTTP(S) icon/cover URLs are required")
			return
		}
		res, err := st.DB.Exec(`UPDATE groups SET name=?,description=?,icon_url=?,cover_url=? WHERE id=? AND owner_id=?`, body.Name, body.Description, body.IconURL, body.CoverURL, id, uid)
		if err != nil {
			errJSON(w, 500, "Group settings update failed")
			return
		}
		n, err := res.RowsAffected()
		if err != nil {
			errJSON(w, 500, "Could not verify group update")
			return
		}
		if n == 0 {
			errJSON(w, 404, "Group not found or you are not its owner")
			return
		}
		ok(w, map[string]any{"updated": true})
	}
}

// LeaveGroup removes the authenticated user from a group. Owners must transfer
// ownership or delete the group through an administrative workflow first.
func LeaveGroup(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		var role string
		err = st.DB.QueryRow(`SELECT role FROM group_members WHERE group_id=? AND user_id=?`, id, uid).Scan(&role)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "Group membership not found")
			return
		}
		if err != nil {
			errJSON(w, 500, "Could not look up group membership")
			return
		}
		if role == "owner" {
			errJSON(w, 409, "Group owners cannot leave without transferring ownership")
			return
		}
		if _, err := st.DB.Exec(`DELETE FROM group_members WHERE group_id=? AND user_id=?`, id, uid); err != nil {
			errJSON(w, 500, "Could not leave group")
			return
		}
		ok(w, map[string]any{"left": true})
	}
}

func validGroupImageURL(value string) bool {
	if len(value) > 2048 {
		return false
	}
	value = strings.TrimSpace(value)
	if value == "" {
		return true
	}
	parsed, err := url.ParseRequestURI(value)
	if err != nil || parsed.Host == "" || (strings.ToLower(parsed.Scheme) != "https" && strings.ToLower(parsed.Scheme) != "http") {
		return false
	}
	return true
}

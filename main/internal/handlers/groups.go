package handlers

import (
	"database/sql"
	"encoding/json"
	"net/http"
	"net/url"
	"strconv"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/config"
	"altoriaplay/internal/store"
)

func ListGroups(st *store.Store, managers ...*auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var am *auth.Manager
		if len(managers) > 0 {
			am = managers[0]
		}
		rows, err := st.DB.Query(`SELECT id,name,description,owner_id,config_json,created_at,icon_url,cover_url FROM groups ORDER BY id DESC LIMIT 500`)
		if err != nil {
			errJSON(w, 500, "groups lookup failed")
			return
		}
		type groupRow struct {
			id, ownerID, createdAt                           int64
			name, description, configJSON, iconURL, coverURL string
		}
		groups := make([]groupRow, 0)
		for rows.Next() {
			var g groupRow
			if err := rows.Scan(&g.id, &g.name, &g.description, &g.ownerID, &g.configJSON, &g.createdAt, &g.iconURL, &g.coverURL); err != nil {
				rows.Close()
				errJSON(w, 500, "group data could not be read")
				return
			}
			groups = append(groups, g)
		}
		if err := rows.Err(); err != nil {
			rows.Close()
			errJSON(w, 500, "group data could not be read")
			return
		}
		rows.Close() // Avoid nested queries while the single SQLite connection is occupied.
		out := make([]map[string]any, 0, len(groups))
		for _, g := range groups {
			visible, visibilityErr := userFeatureVisible(st, am, r, g.ownerID, "groups_visibility")
			if visibilityErr != nil {
				errJSON(w, 500, "group privacy settings could not be read")
				return
			}
			if !visible {
				continue
			}
			var cfg any
			if json.Unmarshal([]byte(g.configJSON), &cfg) != nil {
				cfg = map[string]any{}
			}
			out = append(out, map[string]any{"id": g.id, "name": g.name, "description": g.description, "owner_id": g.ownerID, "config": cfg, "created_at": g.createdAt, "icon_url": g.iconURL, "cover_url": g.coverURL})
		}
		ok(w, out)
	}
}

func CreateGroup(st *store.Store, am *auth.Manager, defaultConfig map[string]any, maxGroupsPerUser int) http.HandlerFunc {
	return CreateGroupWithStorage(st, am, defaultConfig, maxGroupsPerUser, config.GroupAssetsConfig{StorageDir: "./data/group-assets", URLPrefix: "/altoriaplay-service/media/groups", MaxImageBytes: 5 << 20})
}

func CreateGroupWithStorage(st *store.Store, am *auth.Manager, defaultConfig map[string]any, maxGroupsPerUser int, assets config.GroupAssetsConfig) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		body, err := parseGroupRequest(r)
		if err != nil {
			closeGroupRequest(&body)
			decodeFailure(w, err, "Invalid group creation request")
			return
		}
		defer closeGroupRequest(&body)
		name, description := "", ""
		if body.Name != nil {
			name = strings.TrimSpace(*body.Name)
		}
		if body.Description != nil {
			description = *body.Description
		}
		if err := validateGroupText(name, description); err != nil {
			errJSON(w, 400, err.Error())
			return
		}
		iconURL, coverURL := "", ""
		if body.IconURL != nil {
			iconURL = strings.TrimSpace(*body.IconURL)
		}
		if body.CoverURL != nil {
			coverURL = strings.TrimSpace(*body.CoverURL)
		}
		if !validGroupImageURL(iconURL) || !validGroupImageURL(coverURL) {
			errJSON(w, 400, "Icon and cover URLs must be valid HTTP(S) URLs; use icon_file and cover_file for local uploads")
			return
		}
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
		groupConfig := defaultConfig
		if groupConfig == nil {
			groupConfig = map[string]any{"join_policy": "open", "max_members": 500}
		}
		configBytes, err := json.Marshal(groupConfig)
		if err != nil {
			errJSON(w, 500, "Default group configuration is invalid")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "Group creation temporarily unavailable")
			return
		}
		defer tx.Rollback()
		res, err := tx.Exec(`INSERT INTO groups(name,description,owner_id,config_json,created_at,icon_url,cover_url) VALUES(?,?,?,?,?,?,?)`, name, description, uid, string(configBytes), time.Now().Unix(), iconURL, coverURL)
		if err != nil {
			errJSON(w, 500, "Could not create group")
			return
		}
		id, err := res.LastInsertId()
		if err != nil || id <= 0 {
			errJSON(w, 500, "Could not read group ID")
			return
		}
		if _, err := tx.Exec(`INSERT INTO group_members(group_id,user_id,role) VALUES(?,?,'owner')`, id, uid); err != nil {
			errJSON(w, 500, "Could not initialize group owner")
			return
		}
		if err := seedGroupRoles(tx, id); err != nil {
			errJSON(w, 500, "Could not initialize group roles")
			return
		}
		if body.IconFile != nil {
			iconURL, err = saveGroupImage(assets, id, "icon", body.IconFile)
			if err != nil {
				cleanupGroupDirectory(assets, id)
				errJSON(w, 400, err.Error())
				return
			}
		}
		if body.CoverFile != nil {
			coverURL, err = saveGroupImage(assets, id, "cover", body.CoverFile)
			if err != nil {
				cleanupGroupDirectory(assets, id)
				errJSON(w, 400, err.Error())
				return
			}
		}
		if _, err := tx.Exec(`UPDATE groups SET icon_url=?,cover_url=? WHERE id=?`, iconURL, coverURL, id); err != nil {
			cleanupGroupDirectory(assets, id)
			errJSON(w, 500, "Could not save group images")
			return
		}
		if err := tx.Commit(); err != nil {
			cleanupGroupDirectory(assets, id)
			errJSON(w, 500, "Could not complete group creation")
			return
		}
		ok(w, map[string]any{"id": id, "icon_url": iconURL, "cover_url": coverURL})
	}
}

func seedGroupRoles(tx *store.Tx, groupID int64) error {
	roles := []struct {
		name, permissions string
		position          int
	}{
		{"owner", `{"manage_group":true,"manage_roles":true,"manage_members":true,"kick_members":true,"ban_members":true,"invite_members":true,"manage_messages":true}`, 0},
		{"admin", `{"manage_group":true,"manage_roles":false,"manage_members":true,"kick_members":true,"ban_members":true,"invite_members":true,"manage_messages":true}`, 1},
		{"moderator", `{"manage_group":false,"manage_roles":false,"manage_members":false,"kick_members":true,"ban_members":false,"invite_members":true,"manage_messages":true}`, 2},
		{"member", `{"manage_group":false,"manage_roles":false,"manage_members":false,"kick_members":false,"ban_members":false,"invite_members":false,"manage_messages":false}`, 3},
	}
	for _, role := range roles {
		if _, err := tx.Exec(`INSERT OR IGNORE INTO group_roles(group_id,name,permissions_json,position,created_at) VALUES(?,?,?,?,?)`, groupID, role.name, role.permissions, role.position, time.Now().Unix()); err != nil {
			return err
		}
	}
	return nil
}

func GetGroup(st *store.Store, managers ...*auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		var am *auth.Manager
		if len(managers) > 0 {
			am = managers[0]
		}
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
		visible, visibilityErr := userFeatureVisible(st, am, r, ownerID, "groups_visibility")
		if visibilityErr != nil {
			errJSON(w, 500, "group privacy settings could not be read")
			return
		}
		if !visible {
			errJSON(w, 404, "group not found")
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
			errJSON(w, 400, "Invalid group ID")
			return
		}
		if !requireGroupPermission(st, id, uid, "manage_group", w) {
			return
		}
		var body struct {
			ConfigJSON json.RawMessage `json:"config_json"`
		}
		if err := decode(r, &body); err != nil || len(body.ConfigJSON) == 0 || len(body.ConfigJSON) > 16<<10 {
			decodeFailure(w, err, "config_json must be valid JSON (maximum 16 KiB)")
			return
		}
		if !isJSONObject(body.ConfigJSON) {
			errJSON(w, 400, "config_json must be a JSON object")
			return
		}
		var fields map[string]json.RawMessage
		if err := json.Unmarshal(body.ConfigJSON, &fields); err != nil || len(fields) == 0 {
			errJSON(w, 400, "config_json must contain at least one group setting")
			return
		}
		for key, raw := range fields {
			if strings.TrimSpace(string(raw)) == "null" {
				errJSON(w, 400, "Group settings must not be null")
				return
			}
			if key != "join_policy" && key != "max_members" {
				errJSON(w, 400, "Unsupported group setting: "+key)
				return
			}
		}
		var cfg struct {
			JoinPolicy string `json:"join_policy"`
			MaxMembers int    `json:"max_members"`
		}
		// Fetch current configuration so omitted fields retain their existing value.
		var currentJSON string
		if err := st.DB.QueryRow(`SELECT config_json FROM groups WHERE id=?`, id).Scan(&currentJSON); err != nil {
			errJSON(w, 500, "Could not reload current group configuration")
			return
		}
		if err := json.Unmarshal([]byte(currentJSON), &cfg); err != nil {
			errJSON(w, 500, "Stored group configuration is invalid")
			return
		}
		if cfg.JoinPolicy == "" {
			cfg.JoinPolicy = "open"
		}
		if cfg.MaxMembers <= 0 {
			cfg.MaxMembers = 500
		}
		if raw, exists := fields["join_policy"]; exists {
			if err := json.Unmarshal(raw, &cfg.JoinPolicy); err != nil || (cfg.JoinPolicy != "open" && cfg.JoinPolicy != "invite_only" && cfg.JoinPolicy != "closed") {
				errJSON(w, 400, "join_policy must be open, invite_only, or closed")
				return
			}
		}
		if raw, exists := fields["max_members"]; exists {
			if err := json.Unmarshal(raw, &cfg.MaxMembers); err != nil || cfg.MaxMembers < 0 || cfg.MaxMembers > maxMembersLimit {
				errJSON(w, 400, "max_members must be between 0 and the configured maximum")
				return
			}
		}
		encoded, err := json.Marshal(cfg)
		if err != nil {
			errJSON(w, 500, "Could not encode group configuration")
			return
		}
		res, err := st.DB.Exec(`UPDATE groups SET config_json=? WHERE id=?`, string(encoded), id)
		if err != nil {
			errJSON(w, 500, "Group configuration update failed")
			return
		}
		n, err := res.RowsAffected()
		if err != nil {
			errJSON(w, 500, "Could not verify group configuration update")
			return
		}
		if n == 0 {
			errJSON(w, 404, "Group not found")
			return
		}
		ok(w, map[string]any{"updated": true, "config": cfg})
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
		var banned int
		if err := tx.QueryRow(`SELECT 1 FROM group_bans WHERE group_id=? AND user_id=?`, id, uid).Scan(&banned); err == nil {
			errJSON(w, 403, "You are banned from this group")
			return
		} else if err != sql.ErrNoRows {
			errJSON(w, 500, "Could not verify group access")
			return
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
	return UpdateGroupSettingsWithStorage(st, am, config.GroupAssetsConfig{StorageDir: "./data/group-assets", URLPrefix: "/altoriaplay-service/media/groups", MaxImageBytes: 5 << 20})
}

func UpdateGroupSettingsWithStorage(st *store.Store, am *auth.Manager, assets config.GroupAssetsConfig) http.HandlerFunc {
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
		body, err := parseGroupRequest(r)
		if err != nil {
			closeGroupRequest(&body)
			decodeFailure(w, err, "Invalid group settings request")
			return
		}
		defer closeGroupRequest(&body)
		if !requireGroupPermission(st, id, uid, "manage_group", w) {
			return
		}
		var name, description, oldIcon, oldCover string
		if err := st.DB.QueryRow(`SELECT name,description,icon_url,cover_url FROM groups WHERE id=?`, id).Scan(&name, &description, &oldIcon, &oldCover); err == sql.ErrNoRows {
			errJSON(w, 404, "Group not found")
			return
		} else if err != nil {
			errJSON(w, 500, "Group settings lookup failed")
			return
		}
		if body.Name != nil {
			name = strings.TrimSpace(*body.Name)
		}
		if body.Description != nil {
			description = *body.Description
		}
		iconURL, coverURL := oldIcon, oldCover
		if body.IconURL != nil {
			iconURL = strings.TrimSpace(*body.IconURL)
		}
		if body.CoverURL != nil {
			coverURL = strings.TrimSpace(*body.CoverURL)
		}
		if err := validateGroupText(name, description); err != nil {
			errJSON(w, 400, err.Error())
			return
		}
		if !validGroupImageValue(iconURL, assets) || !validGroupImageValue(coverURL, assets) || !validLocalGroupImageForID(iconURL, assets, id) || !validLocalGroupImageForID(coverURL, assets, id) {
			errJSON(w, 400, "Icon and cover must be valid HTTP(S) URLs, empty, or existing local images belonging to this group")
			return
		}
		if body.IconFile == nil && body.CoverFile == nil && body.Name == nil && body.Description == nil && body.IconURL == nil && body.CoverURL == nil {
			errJSON(w, 400, "At least one group setting or image must be provided")
			return
		}
		newFiles := []string{}
		if body.IconFile != nil {
			iconURL, err = saveGroupImage(assets, id, "icon", body.IconFile)
			if err != nil {
				errJSON(w, 400, err.Error())
				return
			}
			newFiles = append(newFiles, iconURL)
		}
		if body.CoverFile != nil {
			coverURL, err = saveGroupImage(assets, id, "cover", body.CoverFile)
			if err != nil {
				for _, file := range newFiles {
					removeGroupImage(assets, file)
				}
				errJSON(w, 400, err.Error())
				return
			}
			newFiles = append(newFiles, coverURL)
		}
		res, err := st.DB.Exec(`UPDATE groups SET name=?,description=?,icon_url=?,cover_url=? WHERE id=?`, name, description, iconURL, coverURL, id)
		if err != nil {
			for _, file := range newFiles {
				removeGroupImage(assets, file)
			}
			errJSON(w, 500, "Group settings update failed")
			return
		}
		n, err := res.RowsAffected()
		if err != nil || n == 0 {
			for _, file := range newFiles {
				removeGroupImage(assets, file)
			}
			errJSON(w, 404, "Group not found or you are not its owner")
			return
		}
		if oldIcon != iconURL {
			removeGroupImage(assets, oldIcon)
		}
		if oldCover != coverURL {
			removeGroupImage(assets, oldCover)
		}
		ok(w, map[string]any{"updated": true, "icon_url": iconURL, "cover_url": coverURL})
	}
}

func validLocalGroupImageForID(value string, cfg config.GroupAssetsConfig, groupID int64) bool {
	prefix := strings.TrimRight(cfg.URLPrefix, "/") + "/" + strconv.FormatInt(groupID, 10) + "/"
	if strings.HasPrefix(value, strings.TrimRight(cfg.URLPrefix, "/")+"/") {
		return strings.HasPrefix(value, prefix) && !strings.Contains(value[len(prefix):], "..")
	}
	return true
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

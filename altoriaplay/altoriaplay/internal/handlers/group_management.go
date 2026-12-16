package handlers

import (
	"database/sql"
	"encoding/json"
	"errors"
	"net/http"
	"regexp"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/config"
	"altoriaplay/internal/store"
)

var groupRoleNamePattern = regexp.MustCompile(`^[a-z][a-z0-9_]{1,31}$`)
var groupPermissionNames = map[string]bool{
	"manage_group": true, "manage_roles": true, "manage_members": true,
	"kick_members": true, "ban_members": true, "invite_members": true,
	"manage_messages": true,
}

type groupRolePermissions map[string]bool

func normalizeGroupRoleName(value string) (string, error) {
	value = strings.ToLower(strings.TrimSpace(value))
	value = strings.ReplaceAll(value, "-", "_")
	value = strings.ReplaceAll(value, " ", "_")
	if !groupRoleNamePattern.MatchString(value) {
		return "", errors.New("role name must be 2-32 characters and contain lowercase letters, numbers, underscores, or hyphens")
	}
	return value, nil
}

func validateGroupPermissions(input map[string]bool) (groupRolePermissions, error) {
	out := make(groupRolePermissions, len(groupPermissionNames))
	for name := range groupPermissionNames {
		out[name] = false
	}
	for name, enabled := range input {
		if !groupPermissionNames[name] {
			return nil, errors.New("unsupported role permission: " + name)
		}
		out[name] = enabled
	}
	return out, nil
}

func hasGroupPermission(st *store.Store, groupID, userID int64, permission string) (bool, error) {
	var ownerID int64
	if err := st.DB.QueryRow(`SELECT owner_id FROM groups WHERE id=?`, groupID).Scan(&ownerID); err != nil {
		return false, err
	}
	if ownerID == userID {
		return true, nil
	}
	var role, permissionsJSON string
	if err := st.DB.QueryRow(`SELECT role FROM group_members WHERE group_id=? AND user_id=?`, groupID, userID).Scan(&role); err != nil {
		if errors.Is(err, sql.ErrNoRows) {
			return false, nil
		}
		return false, err
	}
	if err := st.DB.QueryRow(`SELECT permissions_json FROM group_roles WHERE group_id=? AND name=?`, groupID, role).Scan(&permissionsJSON); err != nil {
		if errors.Is(err, sql.ErrNoRows) {
			return false, nil
		}
		return false, err
	}
	var permissions map[string]bool
	if err := json.Unmarshal([]byte(permissionsJSON), &permissions); err != nil {
		return false, errors.New("group role permissions are invalid")
	}
	return permissions[permission], nil
}

func requireGroupPermission(st *store.Store, groupID, userID int64, permission string, w http.ResponseWriter) bool {
	var exists int
	if err := st.DB.QueryRow(`SELECT 1 FROM groups WHERE id=?`, groupID).Scan(&exists); err == sql.ErrNoRows {
		errJSON(w, 404, "Group not found")
		return false
	} else if err != nil {
		errJSON(w, 500, "Group lookup failed")
		return false
	}
	allowed, err := hasGroupPermission(st, groupID, userID, permission)
	if err != nil {
		errJSON(w, 500, "Group permission check failed")
		return false
	}
	if !allowed {
		errJSON(w, 403, "You do not have permission to perform this group action")
		return false
	}
	return true
}

func requireGroupAnyPermission(st *store.Store, groupID, userID int64, w http.ResponseWriter, requested ...string) bool {
	var exists int
	if err := st.DB.QueryRow(`SELECT 1 FROM groups WHERE id=?`, groupID).Scan(&exists); err == sql.ErrNoRows {
		errJSON(w, 404, "Group not found")
		return false
	} else if err != nil {
		errJSON(w, 500, "Group lookup failed")
		return false
	}
	permissions, err := groupPermissionsForUser(st, groupID, userID)
	if err == sql.ErrNoRows {
		errJSON(w, 403, "You are not a member of this group")
		return false
	} else if err != nil {
		errJSON(w, 500, "Group permission check failed")
		return false
	}
	for _, permission := range requested {
		if permissions[permission] {
			return true
		}
	}
	errJSON(w, 403, "You do not have permission to perform this group action")
	return false
}

func groupPermissionsForUser(st *store.Store, groupID, userID int64) (groupRolePermissions, error) {
	permissions := make(groupRolePermissions, len(groupPermissionNames))
	for name := range groupPermissionNames {
		permissions[name] = false
	}
	var ownerID int64
	if err := st.DB.QueryRow(`SELECT owner_id FROM groups WHERE id=?`, groupID).Scan(&ownerID); err != nil {
		return nil, err
	}
	if ownerID == userID {
		for name := range permissions {
			permissions[name] = true
		}
		return permissions, nil
	}
	var role, raw string
	if err := st.DB.QueryRow(`SELECT role FROM group_members WHERE group_id=? AND user_id=?`, groupID, userID).Scan(&role); err != nil {
		return nil, err
	}
	if err := st.DB.QueryRow(`SELECT permissions_json FROM group_roles WHERE group_id=? AND name=?`, groupID, role).Scan(&raw); err != nil {
		return nil, err
	}
	var actual map[string]bool
	if err := json.Unmarshal([]byte(raw), &actual); err != nil {
		return nil, errors.New("group role permissions are invalid")
	}
	for name, enabled := range actual {
		if _, supported := permissions[name]; supported {
			permissions[name] = enabled
		}
	}
	return permissions, nil
}

func permissionsWithinActor(requested, actor groupRolePermissions) bool {
	for permission, enabled := range requested {
		if enabled && !actor[permission] {
			return false
		}
	}
	return true
}

func ListGroupRoles(st *store.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		var exists int
		if err := st.DB.QueryRow(`SELECT 1 FROM groups WHERE id=?`, groupID).Scan(&exists); err == sql.ErrNoRows {
			errJSON(w, 404, "Group not found")
			return
		} else if err != nil {
			errJSON(w, 500, "Group lookup failed")
			return
		}
		rows, err := st.DB.Query(`SELECT gr.name,gr.permissions_json,gr.position,gr.created_at,(SELECT COUNT(*) FROM group_members gm WHERE gm.group_id=gr.group_id AND gm.role=gr.name) FROM group_roles gr WHERE gr.group_id=? ORDER BY gr.position,gr.name`, groupID)
		if err != nil {
			errJSON(w, 500, "Group roles lookup failed")
			return
		}
		defer rows.Close()
		roles := []map[string]any{}
		for rows.Next() {
			var name, permissionsJSON string
			var position, members int
			var createdAt int64
			if err := rows.Scan(&name, &permissionsJSON, &position, &createdAt, &members); err != nil {
				errJSON(w, 500, "Group role data could not be read")
				return
			}
			var permissions map[string]bool
			if json.Unmarshal([]byte(permissionsJSON), &permissions) != nil {
				permissions = map[string]bool{}
			}
			roles = append(roles, map[string]any{"name": name, "permissions": permissions, "position": position, "created_at": createdAt, "member_count": members, "protected": name == "owner" || name == "member"})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "Group role data could not be read")
			return
		}
		ok(w, roles)
	}
}

func CreateGroupRole(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		var body struct {
			Name        string          `json:"name"`
			Permissions map[string]bool `json:"permissions"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "Invalid role request")
			return
		}
		name, err := normalizeGroupRoleName(body.Name)
		if err != nil {
			errJSON(w, 400, err.Error())
			return
		}
		if !requireGroupPermission(st, groupID, uid, "manage_roles", w) {
			return
		}
		permissions, err := validateGroupPermissions(body.Permissions)
		if err != nil {
			errJSON(w, 400, err.Error())
			return
		}
		actorPermissions, err := groupPermissionsForUser(st, groupID, uid)
		if err != nil {
			errJSON(w, 500, "Could not read your group role permissions")
			return
		}
		if !permissionsWithinActor(permissions, actorPermissions) {
			errJSON(w, 403, "You cannot grant permissions that your own role does not have")
			return
		}
		encoded, _ := json.Marshal(permissions)
		if _, err := st.DB.Exec(`INSERT INTO group_roles(group_id,name,permissions_json,position,created_at) VALUES(?,?,?,(SELECT COALESCE(MAX(position),3)+1 FROM group_roles WHERE group_id=?),?)`, groupID, name, string(encoded), groupID, time.Now().Unix()); err != nil {
			if strings.Contains(strings.ToLower(err.Error()), "unique") {
				errJSON(w, 409, "A role with that name already exists")
			} else {
				errJSON(w, 500, "Could not create group role")
			}
			return
		}
		ok(w, map[string]any{"created": true, "name": name, "permissions": permissions})
	}
}

func UpdateGroupRole(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		roleName, err := normalizeGroupRoleName(r.PathValue("role"))
		if err != nil {
			errJSON(w, 400, "Invalid role name")
			return
		}
		if !requireGroupPermission(st, groupID, uid, "manage_roles", w) {
			return
		}
		if roleName == "owner" {
			errJSON(w, 409, "The owner role is protected and cannot be renamed or modified")
			return
		}
		var body struct {
			Name        *string          `json:"name"`
			Permissions *map[string]bool `json:"permissions"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "Invalid role update request")
			return
		}
		newName := roleName
		if body.Name != nil {
			newName, err = normalizeGroupRoleName(*body.Name)
			if err != nil {
				errJSON(w, 400, err.Error())
				return
			}
		}
		if newName == "owner" {
			errJSON(w, 409, "The owner role name is reserved")
			return
		}
		if roleName == "member" && newName != roleName {
			errJSON(w, 409, "The member role cannot be renamed")
			return
		}
		var permissionsJSON string
		if err := st.DB.QueryRow(`SELECT permissions_json FROM group_roles WHERE group_id=? AND name=?`, groupID, roleName).Scan(&permissionsJSON); err == sql.ErrNoRows {
			errJSON(w, 404, "Group role not found")
			return
		} else if err != nil {
			errJSON(w, 500, "Group role lookup failed")
			return
		}
		actorPermissions, err := groupPermissionsForUser(st, groupID, uid)
		if err != nil {
			errJSON(w, 500, "Could not read your group role permissions")
			return
		}
		var existingPermissions groupRolePermissions
		if err := json.Unmarshal([]byte(permissionsJSON), &existingPermissions); err != nil {
			errJSON(w, 500, "Group role permissions are invalid")
			return
		}
		if !permissionsWithinActor(existingPermissions, actorPermissions) {
			errJSON(w, 403, "You cannot manage a role with permissions above your own")
			return
		}
		if body.Permissions != nil {
			permissions, err := validateGroupPermissions(*body.Permissions)
			if err != nil {
				errJSON(w, 400, err.Error())
				return
			}
			if !permissionsWithinActor(permissions, actorPermissions) {
				errJSON(w, 403, "You cannot grant permissions that your own role does not have")
				return
			}
			encoded, _ := json.Marshal(permissions)
			permissionsJSON = string(encoded)
		}
		if body.Name == nil && body.Permissions == nil {
			errJSON(w, 400, "Role name or permissions must be provided")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "Group role service temporarily unavailable")
			return
		}
		defer tx.Rollback()
		if _, err := tx.Exec(`UPDATE group_roles SET name=?,permissions_json=? WHERE group_id=? AND name=?`, newName, permissionsJSON, groupID, roleName); err != nil {
			errJSON(w, 409, "Could not rename group role; the new name may already exist")
			return
		}
		if newName != roleName {
			if _, err := tx.Exec(`UPDATE group_members SET role=? WHERE group_id=? AND role=?`, newName, groupID, roleName); err != nil {
				errJSON(w, 500, "Could not update members using this role")
				return
			}
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "Could not complete group role update")
			return
		}
		var permissions map[string]bool
		_ = json.Unmarshal([]byte(permissionsJSON), &permissions)
		ok(w, map[string]any{"updated": true, "name": newName, "permissions": permissions})
	}
}

func DeleteGroupRole(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		roleName, err := normalizeGroupRoleName(r.PathValue("role"))
		if err != nil {
			errJSON(w, 400, "Invalid role name")
			return
		}
		if !requireGroupPermission(st, groupID, uid, "manage_roles", w) {
			return
		}
		if roleName == "owner" || roleName == "member" {
			errJSON(w, 409, "The owner and member roles are protected")
			return
		}
		var body struct {
			ReassignTo string `json:"reassign_to"`
		}
		if r.Body != nil && r.ContentLength != 0 {
			if err := decode(r, &body); err != nil {
				decodeFailure(w, err, "Invalid role deletion request")
				return
			}
		}
		reassignTo := "member"
		if strings.TrimSpace(body.ReassignTo) != "" {
			reassignTo, err = normalizeGroupRoleName(body.ReassignTo)
			if err != nil {
				errJSON(w, 400, err.Error())
				return
			}
		}
		if reassignTo == roleName {
			errJSON(w, 400, "Members must be reassigned to a different role")
			return
		}
		actorPermissions, err := groupPermissionsForUser(st, groupID, uid)
		if err != nil {
			errJSON(w, 500, "Could not read your group role permissions")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "Group role service temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var deletingPermissionsJSON string
		if err := tx.QueryRow(`SELECT permissions_json FROM group_roles WHERE group_id=? AND name=?`, groupID, roleName).Scan(&deletingPermissionsJSON); err == sql.ErrNoRows {
			errJSON(w, 404, "Group role not found")
			return
		} else if err != nil {
			errJSON(w, 500, "Could not inspect role permissions")
			return
		}
		var deletingPermissions groupRolePermissions
		if json.Unmarshal([]byte(deletingPermissionsJSON), &deletingPermissions) != nil || !permissionsWithinActor(deletingPermissions, actorPermissions) {
			errJSON(w, 403, "You cannot delete a role with permissions above your own")
			return
		}
		var exists int
		if err := tx.QueryRow(`SELECT 1 FROM group_roles WHERE group_id=? AND name=?`, groupID, reassignTo).Scan(&exists); err == sql.ErrNoRows {
			errJSON(w, 400, "Reassignment role does not exist")
			return
		} else if err != nil {
			errJSON(w, 500, "Could not verify reassignment role")
			return
		}
		var reassignmentJSON string
		if err := tx.QueryRow(`SELECT permissions_json FROM group_roles WHERE group_id=? AND name=?`, groupID, reassignTo).Scan(&reassignmentJSON); err != nil {
			errJSON(w, 500, "Could not read reassignment role permissions")
			return
		}
		var reassignmentPermissions groupRolePermissions
		if json.Unmarshal([]byte(reassignmentJSON), &reassignmentPermissions) != nil || !permissionsWithinActor(reassignmentPermissions, actorPermissions) {
			errJSON(w, 403, "You cannot assign members to a role with permissions above your own")
			return
		}
		res, err := tx.Exec(`UPDATE group_members SET role=? WHERE group_id=? AND role=?`, reassignTo, groupID, roleName)
		if err != nil {
			errJSON(w, 500, "Could not reassign group members")
			return
		}
		if _, err := tx.Exec(`DELETE FROM group_roles WHERE group_id=? AND name=?`, groupID, roleName); err != nil {
			errJSON(w, 500, "Could not delete group role")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "Could not complete group role deletion")
			return
		}
		count, _ := res.RowsAffected()
		ok(w, map[string]any{"deleted": true, "reassigned_members": count, "reassigned_to": reassignTo})
	}
}

func SetGroupMemberRole(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		targetID, err := pathInt(r, "user_id")
		if err != nil {
			errJSON(w, 400, "Invalid user ID")
			return
		}
		if !requireGroupPermission(st, groupID, uid, "manage_roles", w) {
			return
		}
		var body struct {
			Role string `json:"role"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "Role is required")
			return
		}
		role, err := normalizeGroupRoleName(body.Role)
		if err != nil {
			errJSON(w, 400, err.Error())
			return
		}
		if role == "owner" {
			errJSON(w, 409, "The owner role can only be assigned through ownership transfer")
			return
		}
		var rolePermissionsJSON string
		if err := st.DB.QueryRow(`SELECT permissions_json FROM group_roles WHERE group_id=? AND name=?`, groupID, role).Scan(&rolePermissionsJSON); err == sql.ErrNoRows {
			errJSON(w, 400, "Group role does not exist")
			return
		} else if err != nil {
			errJSON(w, 500, "Could not verify group role")
			return
		}
		var targetPermissions groupRolePermissions
		if json.Unmarshal([]byte(rolePermissionsJSON), &targetPermissions) != nil {
			errJSON(w, 500, "Group role permissions are invalid")
			return
		}
		actorPermissions, err := groupPermissionsForUser(st, groupID, uid)
		if err != nil {
			errJSON(w, 500, "Could not read your group role permissions")
			return
		}
		currentTargetPermissions, targetErr := groupPermissionsForUser(st, groupID, targetID)
		if targetErr == sql.ErrNoRows {
			errJSON(w, 404, "Group member not found")
			return
		} else if targetErr != nil {
			errJSON(w, 500, "Could not read target member permissions")
			return
		}
		if !permissionsWithinActor(currentTargetPermissions, actorPermissions) {
			errJSON(w, 403, "You cannot manage a member whose role has permissions above your own")
			return
		}
		if !permissionsWithinActor(targetPermissions, actorPermissions) {
			errJSON(w, 403, "You cannot assign a role with permissions above your own")
			return
		}
		var ownerID int64
		if err := st.DB.QueryRow(`SELECT owner_id FROM groups WHERE id=?`, groupID).Scan(&ownerID); err != nil {
			errJSON(w, 404, "Group not found")
			return
		}
		if targetID == ownerID {
			errJSON(w, 409, "The group owner role can only be changed through ownership transfer")
			return
		}
		res, err := st.DB.Exec(`UPDATE group_members SET role=? WHERE group_id=? AND user_id=?`, role, groupID, targetID)
		if err != nil {
			errJSON(w, 500, "Could not update member role")
			return
		}
		n, _ := res.RowsAffected()
		if n == 0 {
			errJSON(w, 404, "Group member not found")
			return
		}
		ok(w, map[string]any{"updated": true, "user_id": targetID, "role": role})
	}
}

func RemoveGroupMember(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		targetID, err := pathInt(r, "user_id")
		if err != nil {
			errJSON(w, 400, "Invalid user ID")
			return
		}
		if !requireGroupAnyPermission(st, groupID, uid, w, "kick_members", "manage_members") {
			return
		}
		if targetID == uid {
			errJSON(w, 400, "Use the leave-group endpoint to remove yourself")
			return
		}
		var ownerID int64
		if err := st.DB.QueryRow(`SELECT owner_id FROM groups WHERE id=?`, groupID).Scan(&ownerID); err == sql.ErrNoRows {
			errJSON(w, 404, "Group not found")
			return
		} else if err != nil {
			errJSON(w, 500, "Group lookup failed")
			return
		}
		if targetID == ownerID {
			errJSON(w, 409, "The group owner cannot be removed")
			return
		}
		actorPermissions, err := groupPermissionsForUser(st, groupID, uid)
		if err != nil {
			errJSON(w, 500, "Could not read your group role permissions")
			return
		}
		targetPermissions, err := groupPermissionsForUser(st, groupID, targetID)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "Group member not found")
			return
		} else if err != nil {
			errJSON(w, 500, "Could not read target member permissions")
			return
		}
		if !permissionsWithinActor(targetPermissions, actorPermissions) {
			errJSON(w, 403, "You cannot remove a member whose role has permissions above your own")
			return
		}
		res, err := st.DB.Exec(`DELETE FROM group_members WHERE group_id=? AND user_id=?`, groupID, targetID)
		if err != nil {
			errJSON(w, 500, "Could not remove group member")
			return
		}
		n, _ := res.RowsAffected()
		if n == 0 {
			errJSON(w, 404, "Group member not found")
			return
		}
		ok(w, map[string]any{"removed": true})
	}
}

func BanGroupMember(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		targetID, err := pathInt(r, "user_id")
		if err != nil {
			errJSON(w, 400, "Invalid user ID")
			return
		}
		if !requireGroupAnyPermission(st, groupID, uid, w, "ban_members", "manage_members") {
			return
		}
		if targetID == uid {
			errJSON(w, 400, "You cannot ban yourself")
			return
		}
		var body struct {
			Reason string `json:"reason"`
		}
		if r.Body != nil && r.ContentLength != 0 {
			if err := decode(r, &body); err != nil {
				decodeFailure(w, err, "Invalid ban request")
				return
			}
		}
		body.Reason = strings.TrimSpace(body.Reason)
		if len(body.Reason) > 500 {
			errJSON(w, 400, "Ban reason exceeds 500 characters")
			return
		}
		var ownerID int64
		if err := st.DB.QueryRow(`SELECT owner_id FROM groups WHERE id=?`, groupID).Scan(&ownerID); err == sql.ErrNoRows {
			errJSON(w, 404, "Group not found")
			return
		} else if err != nil {
			errJSON(w, 500, "Group lookup failed")
			return
		}
		if targetID == ownerID {
			errJSON(w, 409, "The group owner cannot be banned")
			return
		}
		actorPermissions, err := groupPermissionsForUser(st, groupID, uid)
		if err != nil {
			errJSON(w, 500, "Could not read your group role permissions")
			return
		}
		targetPermissions, err := groupPermissionsForUser(st, groupID, targetID)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "Group member not found")
			return
		} else if err != nil {
			errJSON(w, 500, "Could not read target member permissions")
			return
		}
		if !permissionsWithinActor(targetPermissions, actorPermissions) {
			errJSON(w, 403, "You cannot ban a member whose role has permissions above your own")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "Group moderation temporarily unavailable")
			return
		}
		defer tx.Rollback()
		if _, err := tx.Exec(`DELETE FROM group_members WHERE group_id=? AND user_id=?`, groupID, targetID); err != nil {
			errJSON(w, 500, "Could not remove group member")
			return
		}
		if _, err := tx.Exec(`INSERT INTO group_bans(group_id,user_id,banned_by,reason,created_at) VALUES(?,?,?,?,?) ON CONFLICT(group_id,user_id) DO UPDATE SET banned_by=excluded.banned_by,reason=excluded.reason,created_at=excluded.created_at`, groupID, targetID, uid, body.Reason, time.Now().Unix()); err != nil {
			errJSON(w, 500, "Could not save group ban")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "Could not complete group ban")
			return
		}
		ok(w, map[string]any{"banned": true})
	}
}

func UnbanGroupMember(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		targetID, err := pathInt(r, "user_id")
		if err != nil {
			errJSON(w, 400, "Invalid user ID")
			return
		}
		if !requireGroupAnyPermission(st, groupID, uid, w, "ban_members", "manage_members") {
			return
		}
		res, err := st.DB.Exec(`DELETE FROM group_bans WHERE group_id=? AND user_id=?`, groupID, targetID)
		if err != nil {
			errJSON(w, 500, "Could not remove group ban")
			return
		}
		n, _ := res.RowsAffected()
		if n == 0 {
			errJSON(w, 404, "Group ban not found")
			return
		}
		ok(w, map[string]any{"unbanned": true})
	}
}

func InviteGroupMember(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		if !requireGroupAnyPermission(st, groupID, uid, w, "invite_members", "manage_members") {
			return
		}
		var cfgJSON string
		if err := st.DB.QueryRow(`SELECT config_json FROM groups WHERE id=?`, groupID).Scan(&cfgJSON); err != nil {
			errJSON(w, 500, "Group configuration lookup failed")
			return
		}
		var inviteConfig struct {
			JoinPolicy string `json:"join_policy"`
		}
		if json.Unmarshal([]byte(cfgJSON), &inviteConfig) != nil {
			errJSON(w, 500, "Group configuration is invalid")
			return
		}
		if inviteConfig.JoinPolicy == "closed" {
			errJSON(w, 403, "This group is closed and does not accept invitations")
			return
		}
		var body struct {
			UserID int64 `json:"user_id"`
		}
		if err := decode(r, &body); err != nil || body.UserID <= 0 {
			decodeFailure(w, err, "A valid user_id is required")
			return
		}
		if body.UserID == uid {
			errJSON(w, 400, "You are already a group member")
			return
		}
		if !requireUserExists(st, body.UserID, w, "Target user not found") {
			return
		}
		var alreadyMember int
		if err := st.DB.QueryRow(`SELECT 1 FROM group_members WHERE group_id=? AND user_id=?`, groupID, body.UserID).Scan(&alreadyMember); err == nil {
			errJSON(w, 409, "The user is already a group member")
			return
		} else if err != sql.ErrNoRows {
			errJSON(w, 500, "Could not verify group membership")
			return
		}
		var banned int
		if err := st.DB.QueryRow(`SELECT 1 FROM group_bans WHERE group_id=? AND user_id=?`, groupID, body.UserID).Scan(&banned); err == nil {
			errJSON(w, 409, "The user is banned from this group")
			return
		} else if err != sql.ErrNoRows {
			errJSON(w, 500, "Could not verify group access")
			return
		}
		inviteSettings, err := readUserSettings(st, body.UserID)
		if err != nil {
			errJSON(w, 500, "Could not read the user's group invitation settings")
			return
		}
		if inviteSettings["allow_group_invites"] == false {
			errJSON(w, 403, "The user has disabled group invitations")
			return
		}
		if _, err := st.DB.Exec(`INSERT INTO group_invites(group_id,invited_user_id,invited_by,created_at) VALUES(?,?,?,?)`, groupID, body.UserID, uid, time.Now().Unix()); err != nil {
			errJSON(w, 409, "Could not create invitation; the user may already be invited or a member")
			return
		}
		ok(w, map[string]any{"invited": true, "user_id": body.UserID})
	}
}

func ListMyGroupInvites(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		rows, err := st.DB.Query(`SELECT i.id,i.group_id,g.name,i.invited_by,u.username,i.created_at FROM group_invites i JOIN groups g ON g.id=i.group_id JOIN users u ON u.id=i.invited_by WHERE i.invited_user_id=? ORDER BY i.created_at DESC LIMIT 100`, uid)
		if err != nil {
			errJSON(w, 500, "Group invitations lookup failed")
			return
		}
		defer rows.Close()
		invites := []map[string]any{}
		for rows.Next() {
			var id, groupID, invitedBy, createdAt int64
			var groupName, inviter string
			if err := rows.Scan(&id, &groupID, &groupName, &invitedBy, &inviter, &createdAt); err != nil {
				errJSON(w, 500, "Group invitation data could not be read")
				return
			}
			invites = append(invites, map[string]any{"id": id, "group_id": groupID, "group_name": groupName, "invited_by": invitedBy, "inviter_username": inviter, "created_at": createdAt})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "Group invitation data could not be read")
			return
		}
		ok(w, invites)
	}
}

func AcceptGroupInvite(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "Group invitation service temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var inviteID int64
		if err := tx.QueryRow(`SELECT id FROM group_invites WHERE group_id=? AND invited_user_id=?`, groupID, uid).Scan(&inviteID); err == sql.ErrNoRows {
			errJSON(w, 404, "Group invitation not found")
			return
		} else if err != nil {
			errJSON(w, 500, "Group invitation lookup failed")
			return
		}
		var cfgJSON string
		if err := tx.QueryRow(`SELECT config_json FROM groups WHERE id=?`, groupID).Scan(&cfgJSON); err == sql.ErrNoRows {
			errJSON(w, 404, "Group not found")
			return
		} else if err != nil {
			errJSON(w, 500, "Group lookup failed")
			return
		}
		var cfg struct {
			JoinPolicy string `json:"join_policy"`
			MaxMembers int    `json:"max_members"`
		}
		if err := json.Unmarshal([]byte(cfgJSON), &cfg); err != nil {
			errJSON(w, 500, "Group configuration is invalid")
			return
		}
		if cfg.JoinPolicy == "closed" {
			errJSON(w, 403, "This group is closed and does not accept new members")
			return
		}
		if cfg.MaxMembers <= 0 {
			cfg.MaxMembers = 500
		}
		var banned int
		if err := tx.QueryRow(`SELECT 1 FROM group_bans WHERE group_id=? AND user_id=?`, groupID, uid).Scan(&banned); err == nil {
			errJSON(w, 403, "You are banned from this group")
			return
		} else if err != sql.ErrNoRows {
			errJSON(w, 500, "Could not verify group access")
			return
		}
		var count int
		if err := tx.QueryRow(`SELECT COUNT(*) FROM group_members WHERE group_id=?`, groupID).Scan(&count); err != nil {
			errJSON(w, 500, "Could not check group capacity")
			return
		}
		if count >= cfg.MaxMembers {
			errJSON(w, 409, "Group has reached its member limit")
			return
		}
		var alreadyMember int
		if err := tx.QueryRow(`SELECT 1 FROM group_members WHERE group_id=? AND user_id=?`, groupID, uid).Scan(&alreadyMember); err == sql.ErrNoRows {
			if _, err := tx.Exec(`INSERT INTO group_members(group_id,user_id,role) VALUES(?,?,'member')`, groupID, uid); err != nil {
				errJSON(w, 500, "Could not accept group invitation")
				return
			}
		} else if err != nil {
			errJSON(w, 500, "Could not verify group membership")
			return
		}
		if _, err := tx.Exec(`DELETE FROM group_invites WHERE id=?`, inviteID); err != nil {
			errJSON(w, 500, "Could not complete group invitation")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "Could not complete group invitation")
			return
		}
		ok(w, map[string]any{"joined": true, "group_id": groupID})
	}
}

func TransferGroupOwnership(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		var body struct {
			UserID int64 `json:"user_id"`
		}
		if err := decode(r, &body); err != nil || body.UserID <= 0 {
			decodeFailure(w, err, "A valid user_id is required")
			return
		}
		if body.UserID == uid {
			errJSON(w, 400, "Ownership already belongs to you")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "Group ownership service temporarily unavailable")
			return
		}
		defer tx.Rollback()
		var ownerID int64
		if err := tx.QueryRow(`SELECT owner_id FROM groups WHERE id=?`, groupID).Scan(&ownerID); err == sql.ErrNoRows {
			errJSON(w, 404, "Group not found")
			return
		} else if err != nil {
			errJSON(w, 500, "Group lookup failed")
			return
		}
		if ownerID != uid {
			errJSON(w, 403, "Only the current group owner can transfer ownership")
			return
		}
		var one int
		if err := tx.QueryRow(`SELECT 1 FROM group_members WHERE group_id=? AND user_id=?`, groupID, body.UserID).Scan(&one); err == sql.ErrNoRows {
			errJSON(w, 400, "The new owner must already be a group member")
			return
		} else if err != nil {
			errJSON(w, 500, "Could not verify new owner membership")
			return
		}
		if _, err := tx.Exec(`UPDATE group_members SET role='admin' WHERE group_id=? AND user_id=?`, groupID, uid); err != nil {
			errJSON(w, 500, "Could not update previous owner role")
			return
		}
		if _, err := tx.Exec(`UPDATE group_members SET role='owner' WHERE group_id=? AND user_id=?`, groupID, body.UserID); err != nil {
			errJSON(w, 500, "Could not update new owner role")
			return
		}
		if _, err := tx.Exec(`UPDATE groups SET owner_id=? WHERE id=? AND owner_id=?`, body.UserID, groupID, uid); err != nil {
			errJSON(w, 500, "Could not transfer group ownership")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "Could not complete ownership transfer")
			return
		}
		ok(w, map[string]any{"transferred": true, "owner_id": body.UserID})
	}
}

func DeleteGroup(st *store.Store, am *auth.Manager, assets config.GroupAssetsConfig) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		groupID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid group ID")
			return
		}
		var ownerID int64
		if err := st.DB.QueryRow(`SELECT owner_id FROM groups WHERE id=?`, groupID).Scan(&ownerID); err == sql.ErrNoRows {
			errJSON(w, 404, "Group not found")
			return
		} else if err != nil {
			errJSON(w, 500, "Group lookup failed")
			return
		}
		if ownerID != uid {
			errJSON(w, 403, "Only the group owner can delete this group")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "Group deletion temporarily unavailable")
			return
		}
		defer tx.Rollback()
		for _, table := range []string{"group_invites", "group_bans", "group_members", "group_roles"} {
			if _, err := tx.Exec(`DELETE FROM `+table+` WHERE group_id=?`, groupID); err != nil {
				errJSON(w, 500, "Could not delete group data")
				return
			}
		}
		deleteResult, err := tx.Exec(`DELETE FROM groups WHERE id=? AND owner_id=?`, groupID, uid)
		if err != nil {
			errJSON(w, 500, "Could not delete group")
			return
		}
		deleted, err := deleteResult.RowsAffected()
		if err != nil || deleted == 0 {
			errJSON(w, 409, "Group ownership changed before deletion; refresh and try again")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "Could not complete group deletion")
			return
		}
		cleanupGroupDirectory(assets, groupID)
		ok(w, map[string]any{"deleted": true})
	}
}

func requireGroupOwner(st *store.Store, groupID, userID int64, w http.ResponseWriter) bool {
	var ownerID int64
	err := st.DB.QueryRow(`SELECT owner_id FROM groups WHERE id=?`, groupID).Scan(&ownerID)
	if err == sql.ErrNoRows {
		errJSON(w, 404, "Group not found")
		return false
	}
	if err != nil {
		errJSON(w, 500, "Group lookup failed")
		return false
	}
	if ownerID != userID {
		errJSON(w, 403, "Only the group owner can manage group roles")
		return false
	}
	return true
}

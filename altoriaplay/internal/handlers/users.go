package handlers

import (
	"database/sql"
	"net/http"
	"net/url"
	"strings"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func GetUser(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid user id")
			return
		}
		allowed, privacyErr := profileVisibilityAllows(st, am, r, id)
		if privacyErr != nil {
			errJSON(w, 500, "Profile privacy settings could not be read")
			return
		}
		if !allowed {
			errJSON(w, 404, "User not found")
			return
		}
		u, err := scanUser(st, id)
		if err == sql.ErrNoRows {
			errJSON(w, 404, "user not found")
			return
		}
		if err != nil {
			errJSON(w, 500, "user lookup failed")
			return
		}
		profile := publicUser(u)
		showPresence, presenceErr := profilePresenceVisible(st, am, r, id)
		if presenceErr != nil {
			errJSON(w, 500, "Profile presence privacy check failed")
			return
		}
		if !showPresence {
			delete(profile, "presence")
		}
		ok(w, profile)
	}
}

func UpdateMe(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			DisplayName      *string `json:"display_name"`
			Bio              *string `json:"bio"`
			AvatarURL        *string `json:"avatar_url"`
			ProfileBannerURL *string `json:"profile_banner_url"`
			Website          *string `json:"website"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		var displayName, bio, avatarURL, bannerURL, website string
		var setDisplayName, setBio, setAvatarURL, setBannerURL, setWebsite int
		if body.DisplayName != nil {
			displayName = strings.TrimSpace(*body.DisplayName)
			setDisplayName = 1
			if len(displayName) > 64 {
				errJSON(w, 400, "display_name exceeds 64 characters")
				return
			}
		}
		if body.Bio != nil {
			bio = *body.Bio
			setBio = 1
			if len(bio) > 1000 {
				errJSON(w, 400, "bio exceeds 1000 characters")
				return
			}
		}
		if body.AvatarURL != nil {
			avatarURL = strings.TrimSpace(*body.AvatarURL)
			setAvatarURL = 1
			if !validProfileImageURL(avatarURL) {
				errJSON(w, 400, "avatar_url must be an HTTP(S) URL or a safe local absolute path")
				return
			}
		}
		if body.ProfileBannerURL != nil {
			bannerURL = strings.TrimSpace(*body.ProfileBannerURL)
			setBannerURL = 1
			if !validProfileImageURL(bannerURL) {
				errJSON(w, 400, "profile_banner_url must be an HTTP(S) URL or a local absolute path")
				return
			}
		}
		if body.Website != nil {
			website = strings.TrimSpace(*body.Website)
			setWebsite = 1
			if len(website) > 2048 || (website != "" && !validHTTPURL(website)) {
				errJSON(w, 400, "website must be a valid HTTP(S) URL")
				return
			}
		}
		if setDisplayName+setBio+setAvatarURL+setBannerURL+setWebsite == 0 {
			errJSON(w, 400, "at least one profile field must be provided")
			return
		}
		_, err := st.DB.Exec(`UPDATE users SET display_name=CASE WHEN ?=1 THEN ? ELSE display_name END,bio=CASE WHEN ?=1 THEN ? ELSE bio END,avatar_url=CASE WHEN ?=1 THEN ? ELSE avatar_url END,profile_banner_url=CASE WHEN ?=1 THEN ? ELSE profile_banner_url END,website=CASE WHEN ?=1 THEN ? ELSE website END WHERE id=?`, setDisplayName, displayName, setBio, bio, setAvatarURL, avatarURL, setBannerURL, bannerURL, setWebsite, website, uid)
		if err != nil {
			errJSON(w, 500, "profile update failed")
			return
		}
		u, err := scanUser(st, uid)
		if err != nil {
			errJSON(w, 500, "profile was updated but could not be reloaded")
			return
		}
		ok(w, u)
	}
}

func GetUserInventory(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid user id")
			return
		}
		if !requireUserExists(st, id, w, "user not found") {
			return
		}
		rows, err := st.DB.Query(`SELECT ui.id,ui.catalog_item_id,ui.acquired_at,ui.equipped,c.name,c.description,c.asset_type FROM user_inventory ui JOIN catalog_items c ON c.id=ui.catalog_item_id WHERE ui.user_id=? ORDER BY ui.acquired_at DESC,ui.id DESC LIMIT 500`, id)
		if err != nil {
			errJSON(w, 500, "inventory lookup failed")
			return
		}
		defer rows.Close()
		items := []map[string]any{}
		for rows.Next() {
			var inventoryID, catalogItemID, acquiredAt int64
			var equipped int
			var name, description, assetType string
			if err := rows.Scan(&inventoryID, &catalogItemID, &acquiredAt, &equipped, &name, &description, &assetType); err != nil {
				errJSON(w, 500, "inventory data could not be read")
				return
			}
			items = append(items, map[string]any{"inventory_id": inventoryID, "catalog_item_id": catalogItemID, "acquired_at": acquiredAt, "equipped": equipped == 1, "name": name, "description": description, "asset_type": assetType})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "inventory data could not be read")
			return
		}
		ok(w, items)
	}
}

func validPresenceStatus(status int, allowed map[int]struct{}) bool {
	_, ok := allowed[status]
	return ok
}

func SetPresence(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return SetPresenceWithCodes(st, am, map[string]int{"online": 1, "in_studio": 2, "in_game": 3})
}

// SetPresenceWithCodes validates status values against the configured presence
// codes. The map is copied when the handler is constructed so concurrent
// requests never read mutable application configuration.
func SetPresenceWithCodes(st *store.Store, am *auth.Manager, codes map[string]int) http.HandlerFunc {
	allowed := make(map[int]struct{}, len(codes))
	for _, code := range codes {
		if code > 0 {
			allowed[code] = struct{}{}
		}
	}
	if len(allowed) == 0 {
		allowed[1] = struct{}{}
		allowed[2] = struct{}{}
		allowed[3] = struct{}{}
	}
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			Status int `json:"status"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		if !validPresenceStatus(body.Status, allowed) {
			errJSON(w, 400, "status is not configured in altoriaplay.presence_codes")
			return
		}
		if _, err := st.DB.Exec(`UPDATE users SET presence=? WHERE id=?`, body.Status, uid); err != nil {
			errJSON(w, 500, "presence update failed")
			return
		}
		ok(w, map[string]any{"status": body.Status})
	}
}

func GetPresence(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		viewerID := optionalRequestUserID(st, am, r)
		rows, err := st.DB.Query(`SELECT u.id,u.username,u.presence,COALESCE(s.settings_json,'{}'),CASE WHEN EXISTS(SELECT 1 FROM friends f WHERE (f.user_id=? AND f.friend_id=u.id) OR (f.user_id=u.id AND f.friend_id=?)) THEN 1 ELSE 0 END FROM users u LEFT JOIN user_settings s ON s.user_id=u.id ORDER BY u.id DESC LIMIT 1000`, viewerID, viewerID)
		if err != nil {
			errJSON(w, 500, "presence lookup failed")
			return
		}
		defer rows.Close()
		out := []map[string]any{}
		for rows.Next() {
			var id int64
			var username string
			var presence int
			var settingsJSON string
			var isFriend int
			if err := rows.Scan(&id, &username, &presence, &settingsJSON, &isFriend); err != nil {
				errJSON(w, 500, "presence data could not be read")
				return
			}
			settings, err := mergeUserSettingsJSON(settingsJSON)
			if err != nil {
				errJSON(w, 500, "Presence privacy settings could not be read")
				return
			}
			visible := settings["show_online_status"] != false && settings["presence_visibility"] != "nobody"
			if visible && settings["presence_visibility"] == "friends" && viewerID != id {
				visible = isFriend == 1
			}
			entry := map[string]any{"user_id": id, "username": username}
			if visible {
				entry["presence"] = presence
			}
			out = append(out, entry)
		}
		if err := rows.Err(); err != nil {
			errJSON(w, 500, "presence data could not be read")
			return
		}
		ok(w, out)
	}
}

func validProfileImageURL(value string) bool {
	if len(value) > 2048 {
		return false
	}
	value = strings.TrimSpace(value)
	if value == "" {
		return true
	}
	parsed, err := url.ParseRequestURI(value)
	if err != nil {
		return false
	}
	if parsed.IsAbs() {
		return parsed.Host != "" && (parsed.Scheme == "http" || parsed.Scheme == "https")
	}
	return strings.HasPrefix(value, "/") && !strings.HasPrefix(value, "//") && !strings.Contains(value, "..")
}

func validHTTPURL(value string) bool {
	parsed, err := url.ParseRequestURI(value)
	return err == nil && parsed.Host != "" && (parsed.Scheme == "http" || parsed.Scheme == "https")
}

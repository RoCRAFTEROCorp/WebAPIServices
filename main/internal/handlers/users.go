package handlers

import (
	"database/sql"
	"net/http"
	"net/url"
	"strings"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

func GetUser(st *store.Store, am *auth.Manager, presenceCodes ...map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "invalid user id")
			return
		}
		// Resolve an optional bearer before refreshing the materialized state so
		// legacy sessions can be migrated before their activity leases are read.
		viewerID := optionalRequestUserID(st, am, r)
		allowed, privacyErr := profileVisibilityAllows(st, am, r, id)
		if privacyErr != nil {
			errJSON(w, 500, "Profile privacy settings could not be read")
			return
		}
		if !allowed {
			errJSON(w, 404, "User not found")
			return
		}
		if len(presenceCodes) > 0 {
			if _, err := refreshPresence(st, id, presenceCodes[0]); err != nil {
				errJSON(w, http.StatusInternalServerError, "user presence lookup failed")
				return
			}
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
		showPresence, presenceErr := profilePresenceVisibleForViewer(st, viewerID, id)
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
		if err := st.BackfillUserInventoryFromPurchaseTransactions(id); err != nil {
			errJSON(w, http.StatusInternalServerError, "inventory purchase history could not be reconciled")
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

func GetPresence(st *store.Store, am *auth.Manager, presenceCodes ...map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		// Resolve before refreshAllPresence so a legacy bearer session is
		// migrated to its digest before Studio/game lease joins are evaluated.
		viewerID := optionalRequestUserID(st, am, r)
		if len(presenceCodes) > 0 {
			if err := refreshAllPresence(st, presenceCodes[0]); err != nil {
				errJSON(w, http.StatusInternalServerError, "presence reconciliation failed")
				return
			}
		}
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
			visible := viewerID > 0 && viewerID == id
			if !visible {
				settings, settingsErr := mergeUserSettingsJSON(settingsJSON)
				if settingsErr != nil {
					errJSON(w, 500, "Presence privacy settings could not be read")
					return
				}
				visible = presenceVisibleWithSettings(settings, viewerID, id, isFriend == 1)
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

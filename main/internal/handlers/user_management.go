package handlers

import (
	"database/sql"
	"encoding/json"
	"errors"
	"net/http"
	"regexp"
	"strings"
	"time"

	"golang.org/x/crypto/bcrypt"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

var languageTagPattern = regexp.MustCompile(`^[a-z]{2}(-[A-Z]{2})?$`)

func defaultUserSettings() map[string]any {
	return map[string]any{
		"profile_visibility": "public",
		// Profiles remain directly accessible to everyone; this setting controls only discovery.
		"profile_search_visibility": "public",
		"games_visibility":          "public",
		"friends_visibility":        "public",
		"chat_visibility":           "friends",
		"inventory_visibility":      "public",
		"groups_visibility":         "public",
		"forums_visibility":         "public",
		"friend_request_privacy":    "everyone",
		"message_privacy":           "friends",
		"presence_visibility":       "everyone",
		"activity_visibility":       "friends",
		"show_online_status":        true,
		"allow_group_invites":       true,
		"email_notifications":       true,
		"push_notifications":        true,
		"theme":                     "system",
		"language":                  "en",
	}
}

func readUserSettings(st *store.Store, userID int64) (map[string]any, error) {
	var encoded string
	err := st.DB.QueryRow(`SELECT settings_json FROM user_settings WHERE user_id=?`, userID).Scan(&encoded)
	if err != nil && err != sql.ErrNoRows {
		return nil, err
	}
	if errors.Is(err, sql.ErrNoRows) {
		return defaultUserSettings(), nil
	}
	return mergeUserSettingsJSON(encoded)
}

func mergeUserSettingsJSON(encoded string) (map[string]any, error) {
	settings := defaultUserSettings()
	if strings.TrimSpace(encoded) == "" {
		return settings, nil
	}
	var saved map[string]any
	if json.Unmarshal([]byte(encoded), &saved) != nil {
		return nil, errors.New("stored user settings are invalid")
	}
	for key, value := range saved {
		if _, supported := settings[key]; supported && key != "profile_visibility" {
			settings[key] = value
		}
	}
	// Direct profile APIs are public by platform design, regardless of legacy settings.
	settings["profile_visibility"] = "public"
	return settings, nil
}

func GetUserSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		settings, err := readUserSettings(st, uid)
		if err != nil {
			errJSON(w, 500, "User settings lookup failed")
			return
		}
		ok(w, map[string]any{"settings": settings})
	}
}

func UpdateUserSettings(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var patch map[string]json.RawMessage
		if err := decode(r, &patch); err != nil || len(patch) == 0 {
			decodeFailure(w, err, "A non-empty JSON settings object is required")
			return
		}
		settings, err := readUserSettings(st, uid)
		if err != nil {
			errJSON(w, 500, "User settings lookup failed")
			return
		}
		for key, raw := range patch {
			switch key {
			case "friend_request_privacy", "message_privacy", "presence_visibility", "activity_visibility":
				value, err := decodeSettingString(raw)
				valid := oneOf(value, "everyone", "friends", "nobody")
				// "public" is accepted as a compatibility alias for "everyone"
				// because the other public-profile visibility settings use that term.
				if key == "presence_visibility" && value == "public" {
					value, valid = "everyone", true
				}
				if err != nil || !valid {
					errJSON(w, 400, key+" must be everyone (or public for presence), friends, or nobody")
					return
				}
				settings[key] = value
			case "profile_search_visibility", "games_visibility", "friends_visibility", "chat_visibility", "inventory_visibility", "groups_visibility", "forums_visibility":
				value, err := decodeSettingString(raw)
				if err != nil || !oneOf(value, "public", "friends", "nobody") {
					errJSON(w, 400, key+" must be public, friends, or nobody")
					return
				}
				settings[key] = value
			case "theme":
				value, err := decodeSettingString(raw)
				if err != nil || !oneOf(value, "system", "light", "dark") {
					errJSON(w, 400, "theme must be system, light, or dark")
					return
				}
				settings[key] = value
			case "language":
				value, err := decodeSettingString(raw)
				if err != nil || len(value) > 10 || !languageTagPattern.MatchString(value) {
					errJSON(w, 400, "language must be a language tag such as en or en-US")
					return
				}
				settings[key] = value
			case "show_online_status", "allow_group_invites", "email_notifications", "push_notifications":
				var value bool
				if err := json.Unmarshal(raw, &value); err != nil {
					errJSON(w, 400, key+" must be a boolean")
					return
				}
				settings[key] = value
			default:
				errJSON(w, 400, "Unsupported user setting: "+key)
				return
			}
		}
		encoded, err := json.Marshal(settings)
		if err != nil {
			errJSON(w, 500, "Could not encode user settings")
			return
		}
		if _, err := st.DB.Exec(`INSERT INTO user_settings(user_id,settings_json,updated_at) VALUES(?,?,?) ON CONFLICT(user_id) DO UPDATE SET settings_json=excluded.settings_json,updated_at=excluded.updated_at`, uid, string(encoded), time.Now().Unix()); err != nil {
			errJSON(w, 500, "User settings update failed")
			return
		}
		ok(w, map[string]any{"updated": true, "settings": settings})
	}
}

func decodeSettingString(raw json.RawMessage) (string, error) {
	var value string
	err := json.Unmarshal(raw, &value)
	return strings.TrimSpace(value), err
}

func oneOf(value string, choices ...string) bool {
	for _, choice := range choices {
		if value == choice {
			return true
		}
	}
	return false
}

func optionalRequestUserID(st *store.Store, am *auth.Manager, r *http.Request) int64 {
	if am == nil || bearer(r) == "" {
		return 0
	}
	uid, err := am.Resolve(st, bearer(r))
	if err != nil {
		return 0
	}
	return uid
}

func userIsFriend(st *store.Store, viewerID, profileID int64) (bool, error) {
	if viewerID <= 0 || profileID <= 0 || viewerID == profileID {
		return false, nil
	}
	var one int
	err := st.DB.QueryRow(`SELECT 1 FROM friends WHERE (user_id=? AND friend_id=?) OR (user_id=? AND friend_id=?) LIMIT 1`, viewerID, profileID, profileID, viewerID).Scan(&one)
	if errors.Is(err, sql.ErrNoRows) {
		return false, nil
	}
	return err == nil, err
}

// userFeatureVisible evaluates a feature-specific visibility policy. A user's
// own data is always visible to them; anonymous visitors only see public data.
func userFeatureVisible(st *store.Store, am *auth.Manager, r *http.Request, ownerID int64, settingKey string) (bool, error) {
	viewerID := optionalRequestUserID(st, am, r)
	if viewerID == ownerID {
		return true, nil
	}
	settings, err := readUserSettings(st, ownerID)
	if err != nil {
		return false, err
	}
	visibility, _ := settings[settingKey].(string)
	switch visibility {
	case "nobody":
		return false, nil
	case "friends":
		return userIsFriend(st, viewerID, ownerID)
	default:
		return true, nil
	}
}

func profileVisibilityAllows(st *store.Store, am *auth.Manager, r *http.Request, profileID int64) (bool, error) {
	// AltoriaPlay profiles are public. Privacy controls affect discoverability
	// and profile sections, never direct access to the public profile resource.
	var exists int
	err := st.DB.QueryRow(`SELECT 1 FROM users WHERE id=?`, profileID).Scan(&exists)
	if errors.Is(err, sql.ErrNoRows) {
		return false, nil
	}
	return err == nil, err
}

// presenceVisibleWithSettings applies the same privacy policy to every
// presence-bearing response. A user can always see their own state.
func presenceVisibleWithSettings(settings map[string]any, viewerID, profileID int64, isFriend bool) bool {
	// The account owner always sees their own status, regardless of privacy
	// preferences or malformed/missing optional settings.
	if viewerID > 0 && viewerID == profileID {
		return true
	}
	if settings["show_online_status"] != true {
		return false
	}
	visibility, _ := settings["presence_visibility"].(string)
	switch visibility {
	case "nobody":
		return false
	case "friends":
		return isFriend
	case "everyone", "public", "":
		// Empty is treated as the public default for older/incomplete settings.
		return true
	default:
		return false
	}
}

// profilePresenceVisibleForViewer applies presence privacy consistently across
// the compact user endpoint and the expanded profile endpoint.
func profilePresenceVisibleForViewer(st *store.Store, viewerID, profileID int64) (bool, error) {
	if viewerID > 0 && viewerID == profileID {
		return true, nil
	}
	settings, err := readUserSettings(st, profileID)
	if err != nil {
		return false, err
	}
	isFriend := false
	visibility, _ := settings["presence_visibility"].(string)
	if visibility == "friends" {
		isFriend, err = userIsFriend(st, viewerID, profileID)
		if err != nil {
			return false, err
		}
	}
	return presenceVisibleWithSettings(settings, viewerID, profileID, isFriend), nil
}

func GetUserProfile(st *store.Store, am *auth.Manager, presenceCodes ...map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, 400, "Invalid user ID")
			return
		}
		writeUserProfile(st, am, r, w, id, presenceCodes...)
	}
}

func GetMyProfile(st *store.Store, am *auth.Manager, presenceCodes ...map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		writeUserProfile(st, am, r, w, uid, presenceCodes...)
	}
}

func writeUserProfile(st *store.Store, am *auth.Manager, r *http.Request, w http.ResponseWriter, id int64, presenceCodes ...map[string]int) {
	// Resolve an optional bearer token before reconciling presence. Resolve also
	// migrates legacy plaintext session rows to their hash, allowing active
	// Studio/game leases to match their owning auth session during refresh.
	viewerID := optionalRequestUserID(st, am, r)
	allowed, err := profileVisibilityAllows(st, am, r, id)
	if err != nil {
		errJSON(w, 500, "Profile privacy settings could not be read")
		return
	}
	if !allowed {
		errJSON(w, 404, "User not found")
		return
	}
	if len(presenceCodes) > 0 {
		if _, err := refreshPresence(st, id, presenceCodes[0]); err != nil {
			errJSON(w, http.StatusInternalServerError, "Profile presence lookup failed")
			return
		}
	}
	u, err := scanUser(st, id)
	if errors.Is(err, sql.ErrNoRows) {
		errJSON(w, 404, "User not found")
		return
	}
	if err != nil {
		errJSON(w, 500, "User profile lookup failed")
		return
	}
	settings, err := readUserSettings(st, id)
	if err != nil {
		errJSON(w, 500, "Profile privacy settings could not be read")
		return
	}
	profile := publicUser(u)
	// Expose the relationship with the profile owner only to the authenticated
	// viewer. The public profile remains safe to request without a session, but
	// friend controls need to distinguish an existing friendship from an
	// outgoing or incoming pending request.
	if viewerID > 0 && viewerID != id {
		var exists int
		relationshipStatus := "none"
		err := st.DB.QueryRow(`
			SELECT 1 FROM friends
			WHERE (user_id=? AND friend_id=?) OR (user_id=? AND friend_id=?)
			LIMIT 1`, viewerID, id, id, viewerID).Scan(&exists)
		if err == nil {
			relationshipStatus = "friends"
		} else if err != sql.ErrNoRows {
			errJSON(w, http.StatusInternalServerError, "Profile friendship status could not be read")
			return
		} else {
			var requestID int64
			err = st.DB.QueryRow(`
				SELECT id FROM friend_requests
				WHERE from_user_id=? AND to_user_id=? AND status='pending'
				ORDER BY id DESC LIMIT 1`, viewerID, id).Scan(&requestID)
			if err == nil {
				relationshipStatus = "outgoing_pending"
				profile["friend_request_id"] = requestID
			} else if err == sql.ErrNoRows {
				err = st.DB.QueryRow(`
					SELECT id FROM friend_requests
					WHERE from_user_id=? AND to_user_id=? AND status='pending'
					ORDER BY id DESC LIMIT 1`, id, viewerID).Scan(&requestID)
				if err == nil {
					relationshipStatus = "incoming_pending"
					profile["friend_request_id"] = requestID
				} else if err != sql.ErrNoRows {
					errJSON(w, http.StatusInternalServerError, "Profile friend request status could not be read")
					return
				}
			} else {
				errJSON(w, http.StatusInternalServerError, "Profile friend request status could not be read")
				return
			}
		}
		profile["friendship_status"] = relationshipStatus
	}
	showPresence, presenceErr := profilePresenceVisibleForViewer(st, viewerID, id)
	if presenceErr != nil {
		errJSON(w, 500, "Profile presence privacy check failed")
		return
	}
	if !showPresence {
		delete(profile, "presence")
	}
	var friendCount, groupCount, gameCount int64
	if err := st.DB.QueryRow(`SELECT COUNT(*) FROM friends WHERE user_id=?`, id).Scan(&friendCount); err != nil {
		errJSON(w, 500, "Profile statistics lookup failed")
		return
	}
	friendsVisibility, _ := settings["friends_visibility"].(string)
	showFriends := friendsVisibility != "nobody"
	if friendsVisibility == "friends" && viewerID != id {
		showFriends, err = userIsFriend(st, viewerID, id)
		if err != nil {
			errJSON(w, 500, "Profile friends privacy check failed")
			return
		}
	}
	if showFriends {
		friendIDRows, queryErr := st.DB.Query(`SELECT friend_id FROM friends WHERE user_id=? ORDER BY friend_id LIMIT 500`, id)
		if queryErr != nil {
			errJSON(w, 500, "Profile friends lookup failed")
			return
		}
		friendIDs := make([]int64, 0)
		for friendIDRows.Next() {
			var friendID int64
			if scanErr := friendIDRows.Scan(&friendID); scanErr != nil {
				friendIDRows.Close()
				errJSON(w, 500, "Profile friends data could not be read")
				return
			}
			friendIDs = append(friendIDs, friendID)
		}
		if rowsErr := friendIDRows.Err(); rowsErr != nil {
			friendIDRows.Close()
			errJSON(w, 500, "Profile friends data could not be read")
			return
		}
		if closeErr := friendIDRows.Close(); closeErr != nil {
			errJSON(w, 500, "Profile friends data could not be read")
			return
		}
		if len(presenceCodes) > 0 {
			if err := refreshPresenceForUsers(st, friendIDs, presenceCodes[0]); err != nil {
				errJSON(w, http.StatusInternalServerError, "Profile friends presence lookup failed")
				return
			}
		}
		friendRows, queryErr := st.DB.Query(`
			SELECT u.id,u.username,COALESCE(u.display_name,''),COALESCE(u.avatar_url,''),u.presence,
			       COALESCE(s.settings_json,'{}'),
			       CASE WHEN EXISTS(SELECT 1 FROM friends vf
			         WHERE (vf.user_id=? AND vf.friend_id=u.id) OR (vf.user_id=u.id AND vf.friend_id=?))
			       THEN 1 ELSE 0 END
			FROM friends f JOIN users u ON u.id=f.friend_id
			LEFT JOIN user_settings s ON s.user_id=u.id
			WHERE f.user_id=? ORDER BY u.username COLLATE NOCASE LIMIT 500`, viewerID, viewerID, id)
		if queryErr != nil {
			errJSON(w, 500, "Profile friends lookup failed")
			return
		}
		friends := make([]map[string]any, 0, len(friendIDs))
		for friendRows.Next() {
			var friendID int64
			var username, displayName, avatarURL, settingsJSON string
			var friendPresence, viewerIsFriend int
			if scanErr := friendRows.Scan(&friendID, &username, &displayName, &avatarURL, &friendPresence, &settingsJSON, &viewerIsFriend); scanErr != nil {
				friendRows.Close()
				errJSON(w, 500, "Profile friends data could not be read")
				return
			}
			friendSettings, settingsErr := mergeUserSettingsJSON(settingsJSON)
			if settingsErr != nil {
				friendRows.Close()
				errJSON(w, 500, "Profile friends privacy settings could not be read")
				return
			}
			entry := map[string]any{"id": friendID, "username": username, "display_name": displayName, "avatar_url": avatarURL}
			if presenceVisibleWithSettings(friendSettings, viewerID, friendID, viewerIsFriend == 1) {
				entry["presence"] = friendPresence
			}
			friends = append(friends, entry)
		}
		if rowsErr := friendRows.Err(); rowsErr != nil {
			friendRows.Close()
			errJSON(w, 500, "Profile friends data could not be read")
			return
		}
		if closeErr := friendRows.Close(); closeErr != nil {
			errJSON(w, 500, "Profile friends data could not be read")
			return
		}
		profile["friends"] = friends
		profile["friends_count"] = friendCount
	}

	showGroups, groupsErr := userFeatureVisible(st, am, r, id, "groups_visibility")
	if groupsErr != nil {
		errJSON(w, 500, "Profile group privacy check failed")
		return
	}
	if showGroups {
		groups, queryErr := loadProfileGroups(st, id)
		if queryErr != nil {
			errJSON(w, 500, "Profile groups lookup failed")
			return
		}
		// The groups section is independently controlled by groups_visibility.
		// Keep it available even when activity_visibility hides statistics.
		profile["groups"] = groups
	}

	if err := st.DB.QueryRow(`SELECT COUNT(*) FROM group_members WHERE user_id=?`, id).Scan(&groupCount); err != nil {
		errJSON(w, 500, "Profile statistics lookup failed")
		return
	}
	if err := st.DB.QueryRow(`SELECT COUNT(*) FROM games WHERE owner_id=? AND published=1`, id).Scan(&gameCount); err != nil {
		errJSON(w, 500, "Profile statistics lookup failed")
		return
	}
	activityVisibility, _ := settings["activity_visibility"].(string)
	showActivity := activityVisibility != "nobody"
	if activityVisibility == "friends" && optionalRequestUserID(st, am, r) != id {
		friend, friendErr := userIsFriend(st, optionalRequestUserID(st, am, r), id)
		if friendErr != nil {
			errJSON(w, 500, "Profile activity privacy check failed")
			return
		}
		showActivity = friend
	}
	if showActivity {
		statistics := map[string]any{}
		if showFriends {
			statistics["friends"] = friendCount
		}
		if showGroups {
			statistics["groups"] = groupCount
		}
		showGames, gamesErr := userFeatureVisible(st, am, r, id, "games_visibility")
		if gamesErr != nil {
			errJSON(w, 500, "Profile game privacy check failed")
			return
		}
		if showGames {
			statistics["published_games"] = gameCount
		}
		profile["statistics"] = statistics
	}
	ok(w, profile)
}

// loadProfileGroups returns the groups a user belongs to. It is used only by
// the two extended-profile endpoints; compact user summaries and group APIs
// keep their existing response shapes.
func loadProfileGroups(st *store.Store, userID int64) ([]map[string]any, error) {
	rows, err := st.DB.Query(`
		SELECT g.id,COALESCE(g.name,''),COALESCE(g.description,''),COALESCE(g.owner_id,0),
		       COALESCE(g.config_json,'{}'),COALESCE(g.created_at,0),
		       COALESCE(g.icon_url,''),COALESCE(g.cover_url,''),COALESCE(gm.role,'member')
		FROM group_members gm
		JOIN groups g ON g.id=gm.group_id
		WHERE gm.user_id=?
		ORDER BY LOWER(COALESCE(g.name,'')),g.id
		LIMIT 500`, userID)
	if err != nil {
		return nil, err
	}
	defer rows.Close()

	groups := make([]map[string]any, 0)
	for rows.Next() {
		var id, ownerID, createdAt int64
		var name, description, configJSON, iconURL, coverURL, role string
		if err := rows.Scan(&id, &name, &description, &ownerID, &configJSON, &createdAt, &iconURL, &coverURL, &role); err != nil {
			return nil, err
		}
		var groupConfig any
		if json.Unmarshal([]byte(configJSON), &groupConfig) != nil {
			groupConfig = map[string]any{}
		}
		groups = append(groups, map[string]any{
			"id": id, "name": name, "description": description, "owner_id": ownerID,
			"config": groupConfig, "created_at": createdAt, "icon_url": iconURL,
			"cover_url": coverURL, "role": role,
		})
	}
	if err := rows.Err(); err != nil {
		return nil, err
	}
	return groups, nil
}

func ChangePassword(st *store.Store, am *auth.Manager, bcryptCost int, presenceCodes ...map[string]int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			CurrentPassword string `json:"current_password"`
			NewPassword     string `json:"new_password"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "Current and new passwords are required")
			return
		}
		if len(body.CurrentPassword) == 0 || len(body.CurrentPassword) > 72 || len(body.NewPassword) < 8 || len(body.NewPassword) > 72 {
			errJSON(w, 400, "Current password is required and new password must be 8-72 bytes")
			return
		}
		var hash string
		if err := st.DB.QueryRow(`SELECT password_hash FROM users WHERE id=?`, uid).Scan(&hash); err != nil {
			errJSON(w, 500, "Could not verify account password")
			return
		}
		if bcrypt.CompareHashAndPassword([]byte(hash), []byte(body.CurrentPassword)) != nil {
			errJSON(w, 401, "Current password is incorrect")
			return
		}
		if bcryptCost < bcrypt.MinCost || bcryptCost > bcrypt.MaxCost {
			bcryptCost = bcrypt.DefaultCost
		}
		newHash, err := bcrypt.GenerateFromPassword([]byte(body.NewPassword), bcryptCost)
		if err != nil {
			errJSON(w, 500, "Could not secure new password")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, 503, "Password service temporarily unavailable")
			return
		}
		defer tx.Rollback()
		if _, err := tx.Exec(`UPDATE users SET password_hash=? WHERE id=?`, string(newHash), uid); err != nil {
			errJSON(w, 500, "Password update failed")
			return
		}
		if _, err := tx.Exec(`DELETE FROM sessions WHERE user_id=?`, uid); err != nil {
			errJSON(w, 500, "Could not revoke existing sessions")
			return
		}
		if _, err := tx.Exec(`DELETE FROM presence_sessions WHERE user_id=?`, uid); err != nil {
			errJSON(w, 500, "Could not clear activity sessions")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, 500, "Could not complete password update")
			return
		}
		response := map[string]any{"password_changed": true, "sessions_revoked": true, "reauthentication_required": true}
		if len(presenceCodes) > 0 {
			presence, err := refreshPresence(st, uid, presenceCodes[0])
			if err != nil {
				errJSON(w, http.StatusInternalServerError, "Password changed but presence could not be refreshed")
				return
			}
			response["presence"] = presence
		}
		ok(w, response)
	}
}

func UpdateAccount(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			CurrentPassword string  `json:"current_password"`
			Username        *string `json:"username"`
			Email           *string `json:"email"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "Current password and at least one account field are required")
			return
		}
		if body.Username == nil && body.Email == nil {
			errJSON(w, 400, "Username or email must be provided")
			return
		}
		if len(body.CurrentPassword) == 0 || len(body.CurrentPassword) > 72 {
			errJSON(w, 400, "Current password is required")
			return
		}
		var currentHash string
		if err := st.DB.QueryRow(`SELECT password_hash FROM users WHERE id=?`, uid).Scan(&currentHash); err != nil {
			errJSON(w, 500, "Could not verify account password")
			return
		}
		if bcrypt.CompareHashAndPassword([]byte(currentHash), []byte(body.CurrentPassword)) != nil {
			errJSON(w, 401, "Current password is incorrect")
			return
		}
		var username, email string
		if body.Username != nil {
			username = strings.TrimSpace(*body.Username)
			if !validUsername(username) {
				errJSON(w, 400, "Username must be 3-32 letters, numbers, or underscores")
				return
			}
		}
		if body.Email != nil {
			email = strings.ToLower(strings.TrimSpace(*body.Email))
			if !validEmail(email) {
				errJSON(w, 400, "A valid email address is required")
				return
			}
		}
		var err error
		if body.Username != nil && body.Email != nil {
			_, err = st.DB.Exec(`UPDATE users SET username=?,email=? WHERE id=?`, username, email, uid)
		} else if body.Username != nil {
			_, err = st.DB.Exec(`UPDATE users SET username=? WHERE id=?`, username, uid)
		} else {
			_, err = st.DB.Exec(`UPDATE users SET email=? WHERE id=?`, email, uid)
		}
		if err != nil {
			if strings.Contains(strings.ToLower(err.Error()), "unique") {
				errJSON(w, 409, "Username or email is already in use")
			} else {
				errJSON(w, 500, "Account update failed")
			}
			return
		}
		user, err := scanUser(st, uid)
		if err != nil {
			errJSON(w, 500, "Account was updated but could not be reloaded")
			return
		}
		ok(w, map[string]any{"updated": true, "username": user.Username, "email": user.Email})
	}
}

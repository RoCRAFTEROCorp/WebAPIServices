package handlers

import (
	"net/http"
	"strings"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/store"
)

// SearchPublicUsers finds accounts by username while honoring the account's
// profile_search_visibility setting. Direct profile URLs remain public; this
// endpoint controls only whether an account appears in discovery results.
func SearchPublicUsers(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		query := strings.TrimSpace(r.URL.Query().Get("query"))
		if query == "" || len(query) > 32 {
			errJSON(w, http.StatusBadRequest, "query must contain between 1 and 32 characters")
			return
		}

		viewerID := optionalRequestUserID(st, am, r)
		// '!' is the LIKE escape character so usernames containing '_' are
		// searched literally rather than treating each underscore as a wildcard.
		escapedQuery := strings.NewReplacer("!", "!!", "%", "!%", "_", "!_").Replace(query)
		pattern := "%" + escapedQuery + "%"
		prefix := escapedQuery + "%"
		rows, err := st.DB.Query(`
			SELECT u.id,u.username,COALESCE(us.settings_json,'{}'),
				CASE WHEN EXISTS(
					SELECT 1 FROM friends f
					WHERE (f.user_id=? AND f.friend_id=u.id)
						OR (f.user_id=u.id AND f.friend_id=?)
				) THEN 1 ELSE 0 END
			FROM users u
			LEFT JOIN user_settings us ON us.user_id=u.id
			WHERE LOWER(u.username) LIKE LOWER(?) ESCAPE '!'
			ORDER BY CASE
				WHEN LOWER(u.username)=LOWER(?) THEN 0
				WHEN LOWER(u.username) LIKE LOWER(?) ESCAPE '!' THEN 1
				ELSE 2 END, u.username ASC
			LIMIT 100`, viewerID, viewerID, pattern, query, prefix)
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "user search temporarily unavailable")
			return
		}
		defer rows.Close()

		results := make([]map[string]any, 0)
		for rows.Next() {
			var userID int64
			var username, settingsJSON string
			var isFriend int
			if err := rows.Scan(&userID, &username, &settingsJSON, &isFriend); err != nil {
				errJSON(w, http.StatusInternalServerError, "user search results could not be read")
				return
			}

			visible := viewerID > 0 && viewerID == userID
			if !visible {
				settings, settingsErr := mergeUserSettingsJSON(settingsJSON)
				if settingsErr != nil {
					errJSON(w, http.StatusInternalServerError, "profile search privacy settings could not be read")
					return
				}
				visibility, _ := settings["profile_search_visibility"].(string)
				switch strings.ToLower(strings.TrimSpace(visibility)) {
				case "", "public", "everyone":
					visible = true
				case "friends":
					visible = isFriend == 1
				default:
					visible = false
				}
			}
			if visible {
				results = append(results, map[string]any{"user_id": userID, "username": username})
			}
		}
		if err := rows.Err(); err != nil {
			errJSON(w, http.StatusServiceUnavailable, "user search results could not be read")
			return
		}
		ok(w, map[string]any{"users": results, "query": query})
	}
}

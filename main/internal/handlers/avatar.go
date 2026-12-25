package handlers

import (
	"database/sql"
	"encoding/json"
	"errors"
	"fmt"
	"net/http"
	"regexp"
	"strings"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/config"
	"altoriaplay/internal/store"
)

var bodyColorPattern = regexp.MustCompile(`^#[0-9a-fA-F]{6}$`)

var allowedBodyParts = map[string]struct{}{
	"head": {}, "torso": {}, "left_arm": {}, "right_arm": {}, "left_leg": {}, "right_leg": {},
}

type avatarWornItem struct {
	CatalogItemID int64  `json:"catalog_item_id"`
	Name          string `json:"name"`
	Description   string `json:"description"`
	AssetType     string `json:"asset_type"`
	CreatorID     int64  `json:"creator_id"`
	EquippedAt    int64  `json:"equipped_at"`
}

type avatarData struct {
	UserID     int64             `json:"user_id"`
	BodyColors map[string]string `json:"body_colors"`
	Items      []avatarWornItem  `json:"items"`
	UpdatedAt  int64             `json:"updated_at"`
}

// AvatarCategories returns the configured category tree used by both avatar
// customization and inventory browsing.
func AvatarCategories(categories []config.AvatarCategory) http.HandlerFunc {
	stable := append([]config.AvatarCategory(nil), categories...)
	return func(w http.ResponseWriter, r *http.Request) {
		ok(w, map[string]any{"categories": stable})
	}
}

// GetMyAvatar returns the authenticated user's persisted appearance.
func GetMyAvatar(st *store.Store, am *auth.Manager, defaults map[string]string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		avatar, err := loadAvatar(st, uid, defaults)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar could not be loaded")
			return
		}
		ok(w, avatar)
	}
}

// GetUserAvatar exposes only the public avatar appearance, never private user
// account data.
func GetUserAvatar(st *store.Store, defaults map[string]string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, http.StatusBadRequest, "invalid user id")
			return
		}
		if !requireUserExists(st, uid, w, "user not found") {
			return
		}
		avatar, err := loadAvatar(st, uid, defaults)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar could not be loaded")
			return
		}
		ok(w, avatar)
	}
}

// UpdateAvatar applies a partial appearance update. body_colors merges the
// supplied body parts; catalog_item_ids, when present, replaces the complete
// worn-item set. Every item must already exist in the user's inventory.
func UpdateAvatar(st *store.Store, am *auth.Manager, defaults map[string]string, maxWearItems int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			BodyColors     *map[string]string `json:"body_colors"`
			CatalogItemIDs *[]int64           `json:"catalog_item_ids"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		if body.BodyColors == nil && body.CatalogItemIDs == nil {
			errJSON(w, http.StatusBadRequest, "body_colors or catalog_item_ids must be provided")
			return
		}
		if body.BodyColors != nil && len(*body.BodyColors) == 0 {
			errJSON(w, http.StatusBadRequest, "body_colors must contain at least one body part")
			return
		}
		if body.CatalogItemIDs != nil && len(*body.CatalogItemIDs) > maxWearItems {
			errJSON(w, http.StatusBadRequest, "too many avatar items; reduce catalog_item_ids")
			return
		}
		colors, err := normalizeBodyColorPatch(body.BodyColors)
		if err != nil {
			errJSON(w, http.StatusBadRequest, err.Error())
			return
		}

		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "avatar update temporarily unavailable")
			return
		}
		defer tx.Rollback()

		currentColors, err := loadBodyColorsTx(tx, uid, defaults)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar colors could not be loaded")
			return
		}
		for part, color := range colors {
			currentColors[part] = color
		}

		if body.CatalogItemIDs != nil {
			ids := *body.CatalogItemIDs
			seen := make(map[int64]struct{}, len(ids))
			for _, id := range ids {
				if id <= 0 {
					errJSON(w, http.StatusBadRequest, "catalog_item_ids must contain positive item IDs")
					return
				}
				if _, duplicate := seen[id]; duplicate {
					errJSON(w, http.StatusBadRequest, "catalog_item_ids must not contain duplicates")
					return
				}
				seen[id] = struct{}{}
				if err := verifyOwnedWearable(tx, uid, id); err != nil {
					if errors.Is(err, sql.ErrNoRows) {
						errJSON(w, http.StatusForbidden, "every worn item must be owned and avatar-compatible")
					} else {
						errJSON(w, http.StatusInternalServerError, "avatar item ownership could not be verified")
					}
					return
				}
			}
			if _, err := tx.Exec(`DELETE FROM user_avatar_items WHERE user_id=?`, uid); err != nil {
				errJSON(w, http.StatusInternalServerError, "existing avatar items could not be replaced")
				return
			}
			if _, err := tx.Exec(`UPDATE user_inventory SET equipped=0 WHERE user_id=?`, uid); err != nil {
				errJSON(w, http.StatusInternalServerError, "inventory equipment state could not be reset")
				return
			}
			now := time.Now().Unix()
			for _, id := range ids {
				if _, err := tx.Exec(`INSERT INTO user_avatar_items(user_id,catalog_item_id,equipped_at) VALUES(?,?,?)`, uid, id, now); err != nil {
					errJSON(w, http.StatusInternalServerError, "avatar items could not be equipped")
					return
				}
				if _, err := tx.Exec(`UPDATE user_inventory SET equipped=1 WHERE user_id=? AND catalog_item_id=?`, uid, id); err != nil {
					errJSON(w, http.StatusInternalServerError, "inventory equipment state could not be updated")
					return
				}
			}
		}

		colorsJSON, err := json.Marshal(currentColors)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar colors could not be encoded")
			return
		}
		if _, err := tx.Exec(`INSERT INTO user_avatars(user_id,body_colors_json,updated_at) VALUES(?,?,?)
			ON CONFLICT(user_id) DO UPDATE SET body_colors_json=excluded.body_colors_json,updated_at=excluded.updated_at`, uid, string(colorsJSON), time.Now().Unix()); err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar appearance could not be saved")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar appearance could not be committed")
			return
		}
		avatar, err := loadAvatar(st, uid, defaults)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar was updated but could not be reloaded")
			return
		}
		ok(w, avatar)
	}
}

// WearAvatarItem equips one owned avatar-compatible catalog item.
func WearAvatarItem(st *store.Store, am *auth.Manager, maxWearItems int) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		itemID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, http.StatusBadRequest, "invalid catalog item id")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "avatar update temporarily unavailable")
			return
		}
		defer tx.Rollback()
		if err := verifyOwnedWearable(tx, uid, itemID); err != nil {
			if errors.Is(err, sql.ErrNoRows) {
				errJSON(w, http.StatusForbidden, "item must be owned and avatar-compatible before it can be worn")
			} else {
				errJSON(w, http.StatusInternalServerError, "avatar item ownership could not be verified")
			}
			return
		}
		var alreadyWorn int
		err = tx.QueryRow(`SELECT 1 FROM user_avatar_items WHERE user_id=? AND catalog_item_id=?`, uid, itemID).Scan(&alreadyWorn)
		if err != nil && !errors.Is(err, sql.ErrNoRows) {
			errJSON(w, http.StatusInternalServerError, "avatar item state could not be checked")
			return
		}
		if errors.Is(err, sql.ErrNoRows) {
			var count int
			if err := tx.QueryRow(`SELECT COUNT(*) FROM user_avatar_items WHERE user_id=?`, uid).Scan(&count); err != nil {
				errJSON(w, http.StatusInternalServerError, "avatar item count could not be checked")
				return
			}
			if count >= maxWearItems {
				errJSON(w, http.StatusConflict, "avatar has reached the configured maximum number of worn items")
				return
			}
			if _, err := tx.Exec(`INSERT INTO user_avatar_items(user_id,catalog_item_id,equipped_at) VALUES(?,?,?)`, uid, itemID, time.Now().Unix()); err != nil {
				errJSON(w, http.StatusInternalServerError, "avatar item could not be equipped")
				return
			}
			if _, err := tx.Exec(`UPDATE user_inventory SET equipped=1 WHERE user_id=? AND catalog_item_id=?`, uid, itemID); err != nil {
				errJSON(w, http.StatusInternalServerError, "inventory equipment state could not be updated")
				return
			}
			if err := touchAvatarTx(tx, uid); err != nil {
				errJSON(w, http.StatusInternalServerError, "avatar timestamp could not be updated")
				return
			}
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar item could not be committed")
			return
		}
		ok(w, map[string]any{"catalog_item_id": itemID, "worn": true})
	}
}

// RemoveAvatarItem removes an item from the current outfit. Ownership is not
// required for removal, so a deleted/revoked inventory record cannot trap an
// item permanently in the avatar appearance.
func RemoveAvatarItem(st *store.Store, am *auth.Manager) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		itemID, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, http.StatusBadRequest, "invalid catalog item id")
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "avatar update temporarily unavailable")
			return
		}
		defer tx.Rollback()
		res, err := tx.Exec(`DELETE FROM user_avatar_items WHERE user_id=? AND catalog_item_id=?`, uid, itemID)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar item could not be removed")
			return
		}
		n, err := res.RowsAffected()
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar item removal could not be verified")
			return
		}
		if n == 0 {
			errJSON(w, http.StatusNotFound, "avatar item is not currently worn")
			return
		}
		if _, err := tx.Exec(`UPDATE user_inventory SET equipped=0 WHERE user_id=? AND catalog_item_id=?`, uid, itemID); err != nil {
			errJSON(w, http.StatusInternalServerError, "inventory equipment state could not be updated")
			return
		}
		if err := touchAvatarTx(tx, uid); err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar timestamp could not be updated")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar item removal could not be committed")
			return
		}
		ok(w, map[string]any{"catalog_item_id": itemID, "worn": false})
	}
}

// UpdateAvatarBodyColors changes one or more body-part colors while retaining
// every part that was not included in the request.
func UpdateAvatarBodyColors(st *store.Store, am *auth.Manager, defaults map[string]string) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		var body struct {
			Colors map[string]string `json:"colors"`
		}
		if err := decode(r, &body); err != nil {
			decodeFailure(w, err, "invalid JSON body")
			return
		}
		if len(body.Colors) == 0 {
			errJSON(w, http.StatusBadRequest, "colors must contain at least one body part")
			return
		}
		patch, err := normalizeBodyColorPatch(&body.Colors)
		if err != nil {
			errJSON(w, http.StatusBadRequest, err.Error())
			return
		}
		tx, err := st.DB.Begin()
		if err != nil {
			errJSON(w, http.StatusServiceUnavailable, "avatar update temporarily unavailable")
			return
		}
		defer tx.Rollback()
		current, err := loadBodyColorsTx(tx, uid, defaults)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar colors could not be loaded")
			return
		}
		for part, color := range patch {
			current[part] = color
		}
		encoded, err := json.Marshal(current)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar colors could not be encoded")
			return
		}
		if _, err := tx.Exec(`INSERT INTO user_avatars(user_id,body_colors_json,updated_at) VALUES(?,?,?)
			ON CONFLICT(user_id) DO UPDATE SET body_colors_json=excluded.body_colors_json,updated_at=excluded.updated_at`, uid, string(encoded), time.Now().Unix()); err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar colors could not be saved")
			return
		}
		if err := tx.Commit(); err != nil {
			errJSON(w, http.StatusInternalServerError, "avatar colors could not be committed")
			return
		}
		ok(w, map[string]any{"body_colors": current})
	}
}

// GetMyInventoryWithCategories is the authenticated alias for the current
// user's inventory. The numeric /users/{id}/inventory endpoint remains
// available for public/friend inventory lookups.
func GetMyInventoryWithCategories(st *store.Store, am *auth.Manager, categories []config.AvatarCategory) http.HandlerFunc {
	getInventory := GetUserInventoryWithCategories(st, am, categories)
	return func(w http.ResponseWriter, r *http.Request) {
		uid, authenticated := requireAuth(st, am, w, r)
		if !authenticated {
			return
		}
		r.SetPathValue("id", fmt.Sprintf("%d", uid))
		getInventory.ServeHTTP(w, r)
	}
}

func GetUserInventoryWithCategories(st *store.Store, am *auth.Manager, categories []config.AvatarCategory) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		id, err := pathInt(r, "id")
		if err != nil {
			errJSON(w, http.StatusBadRequest, "invalid user id")
			return
		}
		if !requireUserExists(st, id, w, "user not found") {
			return
		}
		visible, visibilityErr := userFeatureVisible(st, am, r, id, "inventory_visibility")
		if visibilityErr != nil {
			errJSON(w, http.StatusInternalServerError, "inventory privacy settings could not be read")
			return
		}
		if !visible {
			errJSON(w, http.StatusNotFound, "user inventory not found")
			return
		}
		// Reconcile the account's purchase ledger on every inventory read. This
		// repairs missing ownership rows from purchases made by older releases
		// or by another server process, even when this process has not restarted.
		if err := st.BackfillUserInventoryFromPurchaseTransactions(id); err != nil {
			errJSON(w, http.StatusInternalServerError, "inventory purchase history could not be reconciled")
			return
		}
		filter := strings.TrimSpace(r.URL.Query().Get("category"))
		rows, err := st.DB.Query(`SELECT ui.id,ui.catalog_item_id,ui.acquired_at,
			CASE WHEN ui.equipped=1 OR EXISTS(SELECT 1 FROM user_avatar_items uai WHERE uai.user_id=ui.user_id AND uai.catalog_item_id=ui.catalog_item_id) THEN 1 ELSE 0 END,
			c.id,c.name,c.description,c.asset_type
			FROM user_inventory ui LEFT JOIN catalog_items c ON c.id=ui.catalog_item_id
			WHERE ui.user_id=? ORDER BY ui.acquired_at DESC,ui.id DESC LIMIT 1000`, id)
		if err != nil {
			errJSON(w, http.StatusInternalServerError, "inventory lookup failed")
			return
		}
		defer rows.Close()
		items := []map[string]any{}
		for rows.Next() {
			var inventoryID, catalogItemID, acquiredAt int64
			var equipped int
			var name, description, assetType sql.NullString
			var catalogItemIDFromCatalog sql.NullInt64
			if err := rows.Scan(&inventoryID, &catalogItemID, &acquiredAt, &equipped, &catalogItemIDFromCatalog, &name, &description, &assetType); err != nil {
				errJSON(w, http.StatusInternalServerError, "inventory data could not be read")
				return
			}
			catalogItemAvailable := catalogItemIDFromCatalog.Valid
			itemName := strings.TrimSpace(name.String)
			if itemName == "" {
				itemName = fmt.Sprintf("Artículo #%d", catalogItemID)
			}
			itemDescription := description.String
			itemAssetType := assetType.String
			if itemAssetType == "" {
				itemAssetType = "Uncategorized"
			}
			meta := inventoryCategoryForAsset(itemAssetType, categories)
			if filter != "" && !meta.matches(filter) {
				continue
			}
			items = append(items, map[string]any{
				"inventory_id": inventoryID, "catalog_item_id": catalogItemID,
				"acquired_at": acquiredAt, "equipped": equipped == 1,
				"name": itemName, "description": itemDescription, "asset_type": itemAssetType,
				"catalog_item_available": catalogItemAvailable,
				"category":               meta.Category, "category_display_name": meta.DisplayName,
				"category_type": meta.CategoryType, "category_id": meta.CategoryID,
				"parent_category_type": meta.ParentCategoryType,
				"subcategory":          meta.Subcategory, "subcategory_display_name": meta.SubcategoryDisplayName,
				"subcategory_id": meta.SubcategoryID,
			})
		}
		if err := rows.Err(); err != nil {
			errJSON(w, http.StatusInternalServerError, "inventory data could not be read")
			return
		}
		// Keep the response an object in the standard API envelope. Both field
		// names are provided for compatibility with clients that use either
		// "items" or "inventory" when reading list resources.
		ok(w, map[string]any{
			"user_id":   id,
			"items":     items,
			"inventory": items,
			"count":     len(items),
		})
	}
}

type inventoryCategoryMeta struct {
	Category               string
	DisplayName            string
	CategoryType           string
	CategoryID             int
	ParentCategoryType     string
	Subcategory            string
	SubcategoryDisplayName string
	SubcategoryID          int
}

func (m inventoryCategoryMeta) matches(filter string) bool {
	filter = strings.ToLower(strings.TrimSpace(filter))
	if filter == "" {
		return true
	}

	// Category selectors in clients can send either the category name,
	// display name, root categoryType, or the selected item's categoryType.
	// Keep the root type as well as the leaf type so selecting a parent
	// category includes every inventory item contained by its subcategories.
	for _, candidate := range []string{
		m.Category,
		m.DisplayName,
		m.ParentCategoryType,
		m.CategoryType,
		m.Subcategory,
		m.SubcategoryDisplayName,
	} {
		if candidate != "" && strings.EqualFold(strings.TrimSpace(candidate), filter) {
			return true
		}
	}
	return false
}

func inventoryCategoryForAsset(assetType string, categories []config.AvatarCategory) inventoryCategoryMeta {
	assetType = strings.TrimSpace(assetType)

	// Resolve top-level categories first. The supplied tree intentionally has
	// a top-level Faces entry and a Faces bundle under Dynamic Heads; prefer
	// the explicit top-level category when the persisted asset type is Faces.
	for _, category := range categories {
		rootType := strings.TrimSpace(category.CategoryType)
		if rootType == "" {
			rootType = strings.TrimSpace(category.Name)
		}
		if strings.EqualFold(rootType, assetType) ||
			strings.EqualFold(strings.TrimSpace(category.Name), assetType) ||
			strings.EqualFold(strings.TrimSpace(category.DisplayName), assetType) {
			return inventoryCategoryMeta{
				Category: category.Name, DisplayName: category.DisplayName,
				CategoryType: rootType, ParentCategoryType: rootType,
				CategoryID: category.ID,
			}
		}
	}

	for _, category := range categories {
		rootType := strings.TrimSpace(category.CategoryType)
		if rootType == "" {
			rootType = strings.TrimSpace(category.Name)
		}
		for _, item := range category.Items {
			if strings.EqualFold(strings.TrimSpace(item.CategoryType), assetType) ||
				strings.EqualFold(strings.TrimSpace(item.Name), assetType) ||
				strings.EqualFold(strings.TrimSpace(item.DisplayName), assetType) {
				return inventoryCategoryMeta{
					Category: category.Name, DisplayName: category.DisplayName,
					CategoryType: item.CategoryType, ParentCategoryType: rootType,
					CategoryID:  category.ID,
					Subcategory: item.Name, SubcategoryDisplayName: item.DisplayName,
					SubcategoryID: item.ID,
				}
			}
		}
	}

	return inventoryCategoryMeta{
		Category: "Uncategorized", DisplayName: "Uncategorized",
		CategoryType: assetType, ParentCategoryType: "Uncategorized",
	}
}

func normalizeBodyColorPatch(colors *map[string]string) (map[string]string, error) {
	out := make(map[string]string)
	if colors == nil {
		return out, nil
	}
	for part, color := range *colors {
		part = strings.ToLower(strings.TrimSpace(part))
		if _, ok := allowedBodyParts[part]; !ok {
			return nil, errors.New("unsupported body part; use head, torso, left_arm, right_arm, left_leg, or right_leg")
		}
		color = strings.ToUpper(strings.TrimSpace(color))
		if !bodyColorPattern.MatchString(color) {
			return nil, errors.New("body colors must use hexadecimal #RRGGBB values")
		}
		out[part] = color
	}
	return out, nil
}

func loadBodyColorsTx(tx *store.Tx, uid int64, defaults map[string]string) (map[string]string, error) {
	colors := cloneBodyColors(defaults)
	var encoded string
	err := tx.QueryRow(`SELECT body_colors_json FROM user_avatars WHERE user_id=?`, uid).Scan(&encoded)
	if errors.Is(err, sql.ErrNoRows) {
		return colors, nil
	}
	if err != nil {
		return nil, err
	}
	stored := map[string]string{}
	if err := json.Unmarshal([]byte(encoded), &stored); err != nil {
		return nil, err
	}
	for part, color := range stored {
		if _, ok := allowedBodyParts[part]; !ok || !bodyColorPattern.MatchString(color) {
			return nil, errors.New("stored avatar body colors are invalid")
		}
		colors[part] = strings.ToUpper(color)
	}
	return colors, nil
}

func cloneBodyColors(source map[string]string) map[string]string {
	out := make(map[string]string, len(source))
	for key, value := range source {
		out[key] = strings.ToUpper(value)
	}
	for part := range allowedBodyParts {
		if _, exists := out[part]; !exists {
			out[part] = "#F2C9A5"
		}
	}
	return out
}

func touchAvatarTx(tx *store.Tx, uid int64) error {
	_, err := tx.Exec(`INSERT INTO user_avatars(user_id,body_colors_json,updated_at) VALUES(?,'{}',?)
		ON CONFLICT(user_id) DO UPDATE SET updated_at=excluded.updated_at`, uid, time.Now().Unix())
	return err
}

func verifyOwnedWearable(tx *store.Tx, uid, itemID int64) error {
	var assetType string
	err := tx.QueryRow(`SELECT c.asset_type FROM catalog_items c
		WHERE c.id=? AND EXISTS(SELECT 1 FROM user_inventory ui WHERE ui.user_id=? AND ui.catalog_item_id=c.id)
		LIMIT 1`, itemID, uid).Scan(&assetType)
	if err != nil {
		return err
	}
	if !config.IsWearableAssetType(assetType) {
		return sql.ErrNoRows
	}
	return nil
}

func loadAvatar(st *store.Store, uid int64, defaults map[string]string) (avatarData, error) {
	var out avatarData
	if st == nil || st.DB == nil || uid <= 0 {
		return out, errors.New("store is not initialized")
	}
	out.UserID = uid
	out.BodyColors = cloneBodyColors(defaults)
	out.Items = []avatarWornItem{}
	var encoded string
	var updatedAt int64
	err := st.DB.QueryRow(`SELECT body_colors_json,updated_at FROM user_avatars WHERE user_id=?`, uid).Scan(&encoded, &updatedAt)
	if err != nil && !errors.Is(err, sql.ErrNoRows) {
		return out, err
	}
	if err == nil {
		stored := map[string]string{}
		if err := json.Unmarshal([]byte(encoded), &stored); err != nil {
			return out, err
		}
		for part, color := range stored {
			if _, ok := allowedBodyParts[part]; !ok || !bodyColorPattern.MatchString(color) {
				return out, errors.New("stored avatar body colors are invalid")
			}
			out.BodyColors[part] = strings.ToUpper(color)
		}
		out.UpdatedAt = updatedAt
	}
	rows, err := st.DB.Query(`SELECT uai.catalog_item_id,c.name,c.description,c.asset_type,c.creator_id,uai.equipped_at
		FROM user_avatar_items uai JOIN catalog_items c ON c.id=uai.catalog_item_id
		JOIN user_inventory ui ON ui.user_id=uai.user_id AND ui.catalog_item_id=uai.catalog_item_id
		WHERE uai.user_id=? ORDER BY uai.equipped_at ASC,uai.catalog_item_id ASC`, uid)
	if err != nil {
		return out, err
	}
	defer rows.Close()
	for rows.Next() {
		var item avatarWornItem
		if err := rows.Scan(&item.CatalogItemID, &item.Name, &item.Description, &item.AssetType, &item.CreatorID, &item.EquippedAt); err != nil {
			return out, err
		}
		out.Items = append(out.Items, item)
	}
	if err := rows.Err(); err != nil {
		return out, err
	}
	return out, nil
}

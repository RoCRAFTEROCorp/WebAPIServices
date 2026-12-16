package store

type User struct {
	ID               int64  `json:"id"`
	Username         string `json:"username"`
	Email            string `json:"email,omitempty"`
	DisplayName      string `json:"display_name"`
	Bio              string `json:"bio"`
	AvatarURL        string `json:"avatar_url"`
	ProfileBannerURL string `json:"profile_banner_url"`
	Website          string `json:"website"`
	Presence         int    `json:"presence"`
	IsAdmin          bool   `json:"is_admin"`
	CreatedAt        int64  `json:"created_at"`
}

type CatalogItem struct {
	ID          int64  `json:"id"`
	Name        string `json:"name"`
	Description string `json:"description"`
	PriceBricks int64  `json:"price_bricks"`
	AssetType   string `json:"asset_type"`
	CreatorID   int64  `json:"creator_id"`
	Published   bool   `json:"published"`
	CreatedAt   int64  `json:"created_at"`
}

type Game struct {
	ID          int64  `json:"id"`
	OwnerID     int64  `json:"owner_id"`
	Name        string `json:"name"`
	Description string `json:"description"`
	Published   bool   `json:"published"`
	CreatedAt   int64  `json:"created_at"`
	UpdatedAt   int64  `json:"updated_at"`
}

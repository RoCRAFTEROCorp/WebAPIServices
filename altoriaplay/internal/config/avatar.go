package config

import (
	"encoding/json"
	"strings"
)

// AvatarCategory and AvatarCategoryItem describe the catalog categories exposed
// by the avatar and inventory APIs. Their JSON field names intentionally match
// the platform-facing category payload.
type AvatarCategory struct {
	Name         string               `json:"name"`
	DisplayName  string               `json:"displayName"`
	CategoryType string               `json:"categoryType,omitempty"`
	Filter       json.RawMessage      `json:"filter,omitempty"`
	ID           int                  `json:"id,omitempty"`
	Type         string               `json:"type,omitempty"`
	Items        []AvatarCategoryItem `json:"items,omitempty"`
}

type AvatarCategoryItem struct {
	Name         string `json:"name"`
	DisplayName  string `json:"displayName"`
	Filter       any    `json:"filter"`
	ID           int    `json:"id"`
	Type         string `json:"type"`
	CategoryType string `json:"categoryType"`
}

type AvatarConfig struct {
	Enabled           bool              `json:"enabled"`
	MaxWearItems      int               `json:"max_wear_items"`
	DefaultBodyColors map[string]string `json:"default_body_colors"`
	Categories        []AvatarCategory  `json:"categories"`
}

func avatarItem(name, displayName string, id int, kind, categoryType string) AvatarCategoryItem {
	return AvatarCategoryItem{Name: name, DisplayName: displayName, Filter: nil, ID: id, Type: kind, CategoryType: categoryType}
}

func avatarCategory(name, displayName, categoryType string, items ...AvatarCategoryItem) AvatarCategory {
	return AvatarCategory{Name: name, DisplayName: displayName, CategoryType: categoryType, Items: items}
}

// DefaultAvatarCategories is the canonical inventory/avatar category tree.
// Keep this synchronized with the shipped config.json category data.
func DefaultAvatarCategories() []AvatarCategory {
	return []AvatarCategory{
		avatarCategory("Decals", "Decals", "Decal", avatarItem("Decals", "Decals", 13, "AssetType", "Decal")),
		avatarCategory("Models", "Models & Packages", "Model", avatarItem("Models & Packages", "Models & Packages", 10, "AssetType", "Model")),
		avatarCategory("Plugins", "Plugins", "Plugin", avatarItem("Plugins", "Plugins", 38, "AssetType", "Plugin")),
		avatarCategory("Animations", "Animations", "Animation", avatarItem("Animations", "Animations", 24, "AssetType", "Animation")),
		avatarCategory("Audio", "Audio", "Audio", avatarItem("Audio", "Audio", 3, "AssetType", "Audio")),
		avatarCategory("MeshParts", "Meshes", "MeshPart", avatarItem("Meshes", "Meshes", 40, "AssetType", "MeshPart")),
		avatarCategory("Dynamic Heads", "Heads", "DynamicHead", avatarItem("Heads", "Faces", 18, "Bundle", "Faces")),
		avatarCategory("Video", "Video", "Video", avatarItem("Video", "Video", 62, "AssetType", "Video")),
		avatarCategory("Bundles", "Bundles", "Bundle", avatarItem("Body Parts", "Body Parts", 1, "Bundle", "BodyParts")),
		avatarCategory("Accessories", "Accessories", "Accessories",
			avatarItem("Head", "Head", 8, "AssetType", "Hat"),
			avatarItem("Face", "Face", 42, "AssetType", "FaceAccessory"),
			avatarItem("Neck", "Neck", 43, "AssetType", "NeckAccessory"),
			avatarItem("Shoulder", "Shoulder", 44, "AssetType", "ShoulderAccessory"),
			avatarItem("Front", "Front", 45, "AssetType", "FrontAccessory"),
			avatarItem("Back", "Back", 46, "AssetType", "BackAccessory"),
			avatarItem("Waist", "Waist", 47, "AssetType", "WaistAccessory"),
			avatarItem("Gear", "Gear", 19, "AssetType", "Gear")),
		avatarCategory("Classic Clothing", "Classic Clothing", "ClassicClothing",
			avatarItem("Classic T-shirts", "Classic T-shirts", 2, "AssetType", "TShirt"),
			avatarItem("Classic Shirts", "Classic Shirts", 11, "AssetType", "Shirt"),
			avatarItem("Classic Pants", "Classic Pants", 12, "AssetType", "Pants")),
		avatarCategory("Hair Accessories", "Hair", "HairAccessory", avatarItem("Hair", "Hair", 41, "AssetType", "HairAccessory")),
		avatarCategory("Tops", "Tops", "Tops",
			avatarItem("T-shirts", "T-shirts", 64, "AssetType", "TShirtAccessory"),
			avatarItem("Shirts", "Shirts", 65, "AssetType", "ShirtAccessory"),
			avatarItem("Sweaters", "Sweaters", 68, "AssetType", "SweaterAccessory"),
			avatarItem("Jackets", "Jackets", 67, "AssetType", "JacketAccessory")),
		avatarCategory("Bottoms", "Bottoms", "Bottoms",
			avatarItem("Pants", "Pants", 66, "AssetType", "PantsAccessory"),
			avatarItem("Shorts", "Shorts", 69, "AssetType", "ShortsAccessory"),
			avatarItem("Skirts", "Skirts", 72, "AssetType", "SkirtsAccessory")),
		avatarCategory("Shoes", "Shoes", "Shoes",
			avatarItem("Left Shoe", "Left Shoe", 70, "AssetType", "LeftShoeAccessory"),
			avatarItem("Right Shoe", "Right Shoe", 71, "AssetType", "RightShoeAccessory")),
		avatarCategory("Emote Animations", "Emotes", "EmoteAnimation", avatarItem("Emotes", "Emotes", 61, "AssetType", "EmoteAnimation")),
		{Name: "Faces", DisplayName: "Faces", Filter: json.RawMessage("null"), ID: 18, Type: "AssetType"},
		avatarCategory("Places", "Places", "Place", avatarItem("Places", "Places", 9, "AssetType", "Place")),
		avatarCategory("Badges", "Badges", "Badge", avatarItem("Badges", "Badges", 21, "AssetType", "Badge")),
		avatarCategory("Game Passes", "Passes", "GamePass", avatarItem("Passes", "Passes", 34, "AssetType", "GamePass")),
		avatarCategory("Avatar Animations", "Avatar Animations", "AvatarAnimations",
			avatarItem("Run", "Run", 53, "AssetType", "AvatarAnimations"),
			avatarItem("Walk", "Walk", 55, "AssetType", "AvatarAnimations"),
			avatarItem("Fall", "Fall", 50, "AssetType", "AvatarAnimations"),
			avatarItem("Jump", "Jump", 52, "AssetType", "AvatarAnimations"),
			avatarItem("Idle", "Idle", 51, "AssetType", "AvatarAnimations"),
			avatarItem("Swim", "Swim", 54, "AssetType", "AvatarAnimations"),
			avatarItem("Climb", "Climb", 48, "AssetType", "AvatarAnimations")),
	}
}

func DefaultBodyColors() map[string]string {
	return map[string]string{
		"head": "#F2C9A5", "torso": "#F2C9A5",
		"left_arm": "#F2C9A5", "right_arm": "#F2C9A5",
		"left_leg": "#F2C9A5", "right_leg": "#F2C9A5",
	}
}

// IsWearableAssetType deliberately excludes generic models, audio, plugins,
// places and other inventory-only types. Only avatar-compatible assets may be
// equipped on a character.
func IsWearableAssetType(assetType string) bool {
	switch strings.ToLower(strings.TrimSpace(assetType)) {
	case "decal", "dynamichead", "faces", "bodyparts", "bundle", "accessories", "classicclothing", "tops", "bottoms", "shoes", "hat", "faceaccessory",
		"neckaccessory", "shoulderaccessory", "frontaccessory", "backaccessory",
		"waistaccessory", "gear", "tshirt", "shirt", "pants", "hairaccessory",
		"tshirtaccessory", "shirtaccessory", "sweateraccessory", "jacketaccessory",
		"pantsaccessory", "shortsaccessory", "skirtsaccessory", "leftshoeaccessory",
		"rightshoeaccessory", "emoteanimation", "avataranimations":
		return true
	default:
		return false
	}
}

func IsSupportedCatalogAssetType(assetType string) bool {
	switch strings.ToLower(strings.TrimSpace(assetType)) {
	case "model", "mesh", "glb", "xml", "game", "atpf", "atpm", "atml", "atxm", "decal", "modelasset", "plugin",
		"animation", "audio", "meshpart", "dynamichead", "video", "bundle",
		"accessories", "classicclothing", "tops", "bottoms", "shoes", "place",
		"badge", "gamepass", "faces":
		return true
	default:
		return IsWearableAssetType(assetType)
	}
}

func DefaultCatalogAssetTypes() []string {
	return []string{
		"model", "mesh", "glb", "xml", "game", "atpf", "atpm", "atml", "atxm", "Decal", "Plugin", "Animation",
		"Audio", "MeshPart", "DynamicHead", "Video", "Bundle", "Accessories",
		"Hat", "FaceAccessory", "NeckAccessory", "ShoulderAccessory", "FrontAccessory",
		"BackAccessory", "WaistAccessory", "Gear", "ClassicClothing", "TShirt", "Shirt",
		"Pants", "HairAccessory", "Tops", "TShirtAccessory", "ShirtAccessory",
		"SweaterAccessory", "JacketAccessory", "Bottoms", "PantsAccessory", "ShortsAccessory",
		"SkirtsAccessory", "Shoes", "LeftShoeAccessory", "RightShoeAccessory",
		"EmoteAnimation", "Faces", "Place", "Badge", "GamePass", "AvatarAnimations",
		"BodyParts",
	}
}

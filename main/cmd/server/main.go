package main

import (
	"context"
	"errors"
	"fmt"
	"log"
	"net/http"
	"os"
	"os/signal"
	"path/filepath"
	"runtime/debug"
	"strings"
	"syscall"
	"time"

	"altoriaplay/internal/assistant"
	"altoriaplay/internal/auth"
	"altoriaplay/internal/config"
	"altoriaplay/internal/handlers"
	"altoriaplay/internal/store"
)

func main() {
	if err := run(); err != nil {
		log.Printf("server stopped: %v", err)
		os.Exit(1)
	}
}

func run() error {
	cfgPath := envOr("CONFIG_PATH", "./config.json")
	cfg, err := config.Load(cfgPath)
	if err != nil {
		return err
	}

	st, err := store.OpenWithConfig(store.DatabaseConfig{
		Driver: cfg.Database.Driver, DSN: cfg.Database.DSN, MaxOpenConns: cfg.Database.MaxOpenConns,
	})
	if err != nil {
		return err
	}
	defer func() {
		if err := st.Close(); err != nil {
			log.Printf("close database: %v", err)
		}
	}()

	if err := st.SeedFromConfig(store.BrandConfig{
		BrandName:              cfg.AltoriaPlay.BrandName,
		RegistrationOpen:       cfg.AltoriaPlay.RegistrationOpen,
		MaxGamesPerUser:        cfg.AltoriaPlay.MaxGamesPerUser,
		CurrencyName:           cfg.AltoriaPlay.Economy.CurrencyName,
		EconomyEnabled:         cfg.AltoriaPlay.Economy.Enabled,
		StartingBalance:        cfg.AltoriaPlay.Economy.StartingBalance,
		MinPurchasePrice:       cfg.AltoriaPlay.Economy.MinPurchasePrice,
		CreatorRevenueSharePct: cfg.AltoriaPlay.Economy.CreatorRevenueSharePct,
	}); err != nil {
		return err
	}

	if err := st.SyncAdmins(store.AdminSyncConfig{
		Usernames:     cfg.AltoriaPlay.Admin.Usernames,
		UserIDs:       cfg.AltoriaPlay.Admin.UserIDs,
		SyncOnStartup: cfg.AltoriaPlay.Admin.SyncOnStartup,
	}); err != nil {
		return err
	}
	if len(cfg.AltoriaPlay.Admin.Usernames) > 0 || len(cfg.AltoriaPlay.Admin.UserIDs) > 0 {
		log.Printf("configured administrator entries: usernames=%d user_ids=%d", len(cfg.AltoriaPlay.Admin.Usernames), len(cfg.AltoriaPlay.Admin.UserIDs))
	}

	authMgr := auth.New(time.Duration(cfg.Auth.TokenTTLHours) * time.Hour)
	f, ai := cfg.AltoriaPlay.Features, cfg.AIAssistant
	aiService := assistant.New(ai)
	groupAssets := cfg.AltoriaPlay.Groups.Assets
	if err := os.MkdirAll(groupAssets.StorageDir, 0750); err != nil {
		return fmt.Errorf("create group asset storage: %w", err)
	}
	mux := http.NewServeMux()
	// Bound concurrent asset transfers. Declare these before registering routes
	// that use them (notably the worn-avatar asset endpoint below).
	uploadSlots := make(chan struct{}, 1)
	downloadSlots := make(chan struct{}, 1)

	// RoCRAFTERO AI Assistant (separate service namespace).
	mux.Handle("POST /ai-assistant-service/chat", gate(ai.Enabled, "ai_assistant", handlers.AssistantChat(aiService)))
	mux.Handle("GET /ai-assistant-service/info", gate(ai.Enabled, "ai_assistant", handlers.AssistantInfo(aiService)))
	mux.Handle("GET /ai-assistant-service/models", gate(ai.Enabled, "ai_assistant", handlers.AssistantModels(aiService)))
	mux.Handle("PUT /ai-assistant-service/model", gate(ai.Enabled, "ai_assistant", handlers.AssistantSelectModel(aiService)))
	features := f
	features.Avatar = features.Avatar && cfg.AltoriaPlay.Avatar.Enabled
	mux.Handle("GET /altoriaplay-service/features", handlers.FeatureStatus(features))

	// Authentication endpoints are rate-limited per direct client IP. Do not
	// trust X-Forwarded-For here: only enable proxy-aware IPs at a trusted edge.
	registerLimiter := newIPRateLimiter(5, time.Minute)
	loginLimiter := newIPRateLimiter(10, time.Minute)
	mux.Handle("POST /altoriaplay-service/auth/register", withIPRateLimit(registerLimiter, gate(f.Auth && f.Registration, "registration", handlers.Register(st, authMgr, int64(cfg.Auth.BcryptCost), cfg.AltoriaPlay.Economy.StartingBalance, cfg.AltoriaPlay.Admin, cfg.AltoriaPlay.PresenceCodes))))
	mux.Handle("POST /altoriaplay-service/auth/login", withIPRateLimit(loginLimiter, gate(f.Auth, "auth", handlers.Login(st, authMgr, cfg.AltoriaPlay.PresenceCodes))))
	mux.Handle("POST /altoriaplay-service/auth/logout", gate(f.Auth, "auth", handlers.Logout(st, authMgr, cfg.AltoriaPlay.PresenceCodes)))
	mux.Handle("GET /altoriaplay-service/auth/me", gate(f.Auth, "auth", handlers.Me(st, authMgr, cfg.AltoriaPlay.PresenceCodes)))

	// Profiles and inventory.
	mux.Handle("GET /altoriaplay-service/users/search", gate(f.Users, "users", handlers.SearchPublicUsers(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/users/{id}", gate(f.Users, "users", handlers.GetUser(st, authMgr, cfg.AltoriaPlay.PresenceCodes)))
	mux.Handle("GET /altoriaplay-service/users/{id}/profile", gate(f.Users, "users", handlers.GetUserProfile(st, authMgr, cfg.AltoriaPlay.PresenceCodes)))
	mux.Handle("GET /altoriaplay-service/users/me/profile", gate(f.Users, "users", handlers.GetMyProfile(st, authMgr, cfg.AltoriaPlay.PresenceCodes)))
	mux.Handle("PATCH /altoriaplay-service/users/me", gate(f.Users, "users", handlers.UpdateMe(st, authMgr)))
	mux.Handle("PATCH /altoriaplay-service/users/me/profile", gate(f.Users, "users", handlers.UpdateMe(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/users/me/settings", gate(f.Users, "users", handlers.GetUserSettings(st, authMgr)))
	mux.Handle("PATCH /altoriaplay-service/users/me/settings", gate(f.Users, "users", handlers.UpdateUserSettings(st, authMgr)))
	mux.Handle("PUT /altoriaplay-service/users/me/password", gate(f.Users, "users", handlers.ChangePassword(st, authMgr, cfg.Auth.BcryptCost, cfg.AltoriaPlay.PresenceCodes)))
	mux.Handle("PATCH /altoriaplay-service/users/me/account", gate(f.Users, "users", handlers.UpdateAccount(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/users/me/inventory", gate(f.Inventory, "inventory", handlers.GetMyInventoryWithCategories(st, authMgr, cfg.AltoriaPlay.Avatar.Categories)))
	mux.Handle("GET /altoriaplay-service/users/{id}/inventory", gate(f.Inventory, "inventory", handlers.GetUserInventoryWithCategories(st, authMgr, cfg.AltoriaPlay.Avatar.Categories)))
	mux.Handle("GET /altoriaplay-service/inventory/categories", gate(f.Inventory, "inventory", handlers.AvatarCategories(cfg.AltoriaPlay.Avatar.Categories)))

	// Avatar appearance, skin colors, and owned catalog items.
	avatarEnabled := f.Avatar && cfg.AltoriaPlay.Avatar.Enabled
	mux.Handle("GET /altoriaplay-service/avatar/categories", gate(avatarEnabled, "avatar", handlers.AvatarCategories(cfg.AltoriaPlay.Avatar.Categories)))
	mux.Handle("GET /altoriaplay-service/users/me/avatar", gate(avatarEnabled, "avatar", handlers.GetMyAvatar(st, authMgr, cfg.AltoriaPlay.Avatar.DefaultBodyColors)))
	mux.Handle("GET /altoriaplay-service/users/{id}/avatar", gate(avatarEnabled, "avatar", handlers.GetUserAvatar(st, cfg.AltoriaPlay.Avatar.DefaultBodyColors)))
	mux.Handle("GET /altoriaplay-service/users/{user_id}/avatar/items/{item_id}/asset", withSemaphore(downloadSlots, gate(avatarEnabled, "avatar", handlers.DownloadWornAvatarItemAsset(st))))
	mux.Handle("PATCH /altoriaplay-service/users/me/avatar", gate(avatarEnabled, "avatar", handlers.UpdateAvatar(st, authMgr, cfg.AltoriaPlay.Avatar.DefaultBodyColors, cfg.AltoriaPlay.Avatar.MaxWearItems)))
	mux.Handle("PUT /altoriaplay-service/users/me/avatar/body-colors", gate(avatarEnabled, "avatar", handlers.UpdateAvatarBodyColors(st, authMgr, cfg.AltoriaPlay.Avatar.DefaultBodyColors)))
	mux.Handle("POST /altoriaplay-service/users/me/avatar/items/{id}/wear", gate(avatarEnabled, "avatar", handlers.WearAvatarItem(st, authMgr, cfg.AltoriaPlay.Avatar.MaxWearItems)))
	mux.Handle("DELETE /altoriaplay-service/users/me/avatar/items/{id}", gate(avatarEnabled, "avatar", handlers.RemoveAvatarItem(st, authMgr)))

	// Presence is derived from authenticated device activity sessions. Studio and
	// each game run own independent leases; runtimes heartbeat and end only their
	// own session, so closing one activity cannot overwrite another.
	presenceListHandler := gate(f.Presence, "presence", handlers.GetPresence(st, authMgr, cfg.AltoriaPlay.PresenceCodes))
	mux.Handle("GET /altoriaplay-service/presence", presenceListHandler)
	// Explicit list alias retained for clients that use /presence/list.
	mux.Handle("GET /altoriaplay-service/presence/list", presenceListHandler)
	mux.Handle("PUT /altoriaplay-service/presence", gate(f.Presence, "presence", handlers.SetPresenceWithCodes(st, authMgr, cfg.AltoriaPlay.PresenceCodes)))
	mux.Handle("POST /altoriaplay-service/presence/sessions/online/start", gate(f.Presence, "presence", handlers.StartOnlinePresenceSession(st, authMgr, cfg.AltoriaPlay.PresenceCodes)))
	mux.Handle("POST /altoriaplay-service/presence/sessions/studio/start", gate(f.Presence, "presence", handlers.StartStudioPresenceSession(st, authMgr, cfg.AltoriaPlay.PresenceCodes)))
	mux.Handle("POST /altoriaplay-service/presence/sessions/games/{game_id}/start", gate(f.Presence, "presence", handlers.StartGamePresenceSession(st, authMgr, cfg.AltoriaPlay.PresenceCodes)))
	mux.Handle("POST /altoriaplay-service/presence/sessions/{session_id}/heartbeat", gate(f.Presence, "presence", handlers.HeartbeatPresenceSession(st, authMgr, cfg.AltoriaPlay.PresenceCodes)))
	mux.Handle("DELETE /altoriaplay-service/presence/sessions/{session_id}", gate(f.Presence, "presence", handlers.EndPresenceSession(st, authMgr, cfg.AltoriaPlay.PresenceCodes)))
	mux.Handle("GET /altoriaplay-service/friends", gate(f.Friends, "friends", handlers.ListFriends(st, authMgr, cfg.AltoriaPlay.PresenceCodes)))
	mux.Handle("DELETE /altoriaplay-service/friends/{user_id}", gate(f.Friends, "friends", handlers.RemoveFriend(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/friend-requests", gate(f.Friends, "friends", handlers.SendFriendRequest(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/friend-requests", gate(f.Friends, "friends", handlers.ListFriendRequests(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/friend-requests/{id}/accept", gate(f.Friends, "friends", handlers.AcceptFriendRequest(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/friend-requests/{id}/decline", gate(f.Friends, "friends", handlers.DeclineFriendRequest(st, authMgr)))

	// Catalog, codes, and economy.
	mux.Handle("GET /altoriaplay-service/catalog", gate(f.Catalog, "catalog", handlers.ListCatalog(st)))
	mux.Handle("GET /altoriaplay-service/catalog/mine", gate(f.Catalog, "catalog", handlers.ListOwnedCatalogItems(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/catalog/{id}", gate(f.Catalog, "catalog", handlers.GetCatalogItem(st, authMgr)))
	mux.Handle("PATCH /altoriaplay-service/catalog/{id}", gate(f.Catalog, "catalog", handlers.UpdateCatalogItem(st, authMgr)))
	mux.Handle("DELETE /altoriaplay-service/catalog/{id}", gate(f.Catalog, "catalog", handlers.DeleteCatalogItem(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/catalog/{id}/asset", withSemaphore(downloadSlots, gate(f.Catalog, "catalog", handlers.DownloadCatalogAsset(st, authMgr))))
	mux.Handle("POST /altoriaplay-service/catalog", withSemaphore(uploadSlots, gate(f.Catalog, "catalog", handlers.CreateCatalogItem(st, authMgr, cfg.AltoriaPlay.Catalog.MaxAssetBytes, cfg.AltoriaPlay.Catalog.AllowedAssetTypes))))
	mux.Handle("POST /altoriaplay-service/catalog/{id}/publish", gate(f.Catalog, "catalog", handlers.PublishCatalogItem(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/catalog/{id}/purchase", gate(f.Catalog, "catalog", gate(f.Economy, "economy", handlers.PurchaseCatalogItem(st, authMgr))))
	mux.Handle("POST /altoriaplay-service/codes/redeem", gate(f.CodesRedemption, "codes_redemption", gate(f.Inventory, "inventory", handlers.RedeemCode(st, authMgr))))

	// Games and ATPF.
	mux.Handle("GET /altoriaplay-service/games", gate(f.Games, "games", handlers.ListGames(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/games/mine", gate(f.Games, "games", handlers.ListOwnedGames(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/games", gate(f.Games, "games", handlers.CreateGame(st, authMgr, cfg.AltoriaPlay.MaxGamesPerUser)))
	mux.Handle("GET /altoriaplay-service/games/{id}", gate(f.Games, "games", handlers.GetGame(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/games/{id}/assets", gate(f.Games, "games", handlers.ListGameAssets(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/games/{id}/assets/{asset_id}/download", withSemaphore(downloadSlots, gate(f.Games, "games", handlers.DownloadGameAsset(st, authMgr))))
	mux.Handle("PUT /altoriaplay-service/games/{id}/assets", gate(f.Games, "games", handlers.SetGameAssets(st, authMgr)))
	mux.Handle("PUT /altoriaplay-service/games/{id}", gate(f.Games, "games", handlers.UpdateGame(st, authMgr)))
	mux.Handle("PUT /altoriaplay-service/games/{id}/draft", withSemaphore(uploadSlots, gate(f.Games, "games", handlers.SaveGameDraft(st, authMgr, cfg.AltoriaPlay.MaxATPFUploadBytes))))
	mux.Handle("POST /altoriaplay-service/games/{id}/publish", withSemaphore(uploadSlots, gate(f.Games, "games", handlers.PublishGame(st, authMgr, cfg.AltoriaPlay.MaxATPFUploadBytes))))
	mux.Handle("GET /altoriaplay-service/games/{id}/publish/status", gate(f.Games, "games", handlers.GetGamePublishStatus(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/games/{id}/versions", gate(f.Games, "games", handlers.ListGameVersions(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/games/{id}/versions/{version_id}/download", gate(f.Games, "games", handlers.DownloadGameVersion(st, authMgr)))
	mux.Handle("DELETE /altoriaplay-service/games/{id}", gate(f.Games, "games", handlers.DeleteGame(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/games/{id}/download", withSemaphore(downloadSlots, gate(f.Games, "games", handlers.DownloadGame(st, authMgr))))

	// Matchmaking and dedicated-server control plane. The shared service key is
	// read only from the process environment and is never exposed to Player.
	gameServerKey := os.Getenv("ALTORIAPLAY_GAME_SERVER_KEY")
	mux.Handle("POST /altoriaplay-service/games/{id}/join", gate(f.Games, "games", handlers.RequestGameJoin(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/internal/game-servers/register", handlers.RegisterGameServer(st, gameServerKey))
	mux.Handle("PUT /altoriaplay-service/internal/game-servers/{server_id}/heartbeat", handlers.HeartbeatGameServer(st, gameServerKey))
	mux.Handle("DELETE /altoriaplay-service/internal/game-servers/{server_id}", handlers.UnregisterGameServer(st, gameServerKey))
	mux.Handle("POST /altoriaplay-service/internal/game-servers/{server_id}/tickets/redeem", handlers.RedeemGameJoinTicket(st, gameServerKey))

	// Development assets for Studio and game dependency management.
	mux.Handle("GET /altoriaplay-service/assets", gate(f.Catalog, "catalog", handlers.ListDevelopmentAssets(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/assets/uploads", gate(f.Catalog, "catalog", handlers.CreateAssetUploadSession(st, authMgr, cfg.AltoriaPlay.Catalog.MaxAssetBytes)))
	// These GET routes have overlapping ServeMux patterns: /assets/uploads/{upload_id},
	// /assets/{id}/download, and /assets/{id}/versions can all match paths such
	// as /assets/uploads/download. Dispatch them behind one subtree pattern and
	// set the path values expected by the existing handlers.
	mux.Handle("GET /altoriaplay-service/assets/", gate(f.Catalog, "catalog", developmentAssetGETHandler(
		handlers.GetAssetUploadStatus(st, authMgr),
		withSemaphore(downloadSlots, handlers.DownloadDevelopmentAsset(st, authMgr)),
		handlers.ListDevelopmentAssetVersions(st, authMgr),
	)))
	mux.Handle("PUT /altoriaplay-service/assets/uploads/{upload_id}/chunks/{index}", withSemaphore(uploadSlots, gate(f.Catalog, "catalog", handlers.PutAssetUploadChunk(st, authMgr))))
	mux.Handle("POST /altoriaplay-service/assets/uploads/{upload_id}/complete", withSemaphore(uploadSlots, gate(f.Catalog, "catalog", handlers.CompleteAssetUpload(st, authMgr, cfg.AltoriaPlay.Catalog.MaxAssetBytes))))
	mux.Handle("DELETE /altoriaplay-service/assets/uploads/{upload_id}", gate(f.Catalog, "catalog", handlers.CancelAssetUpload(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/assets", withSemaphore(uploadSlots, gate(f.Catalog, "catalog", handlers.CreateDevelopmentAsset(st, authMgr, cfg.AltoriaPlay.Catalog.MaxAssetBytes))))
	mux.Handle("GET /altoriaplay-service/assets/{id}", gate(f.Catalog, "catalog", handlers.GetDevelopmentAsset(st, authMgr)))
	mux.Handle("PATCH /altoriaplay-service/assets/{id}", gate(f.Catalog, "catalog", handlers.UpdateDevelopmentAsset(st, authMgr)))
	mux.Handle("DELETE /altoriaplay-service/assets/{id}", gate(f.Catalog, "catalog", handlers.DeleteDevelopmentAsset(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/assets/{id}/versions", gate(f.Catalog, "catalog", handlers.CreateDevelopmentAssetVersion(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/assets/{id}/versions/{version_id}/download", withSemaphore(downloadSlots, gate(f.Catalog, "catalog", handlers.DownloadDevelopmentAssetVersion(st, authMgr))))

	// Forums.
	mux.Handle("GET /altoriaplay-service/forums", gate(f.Forums, "forums", handlers.ListForums(st)))
	mux.Handle("POST /altoriaplay-service/forums", gate(f.Forums, "forums", handlers.CreateForum(st, authMgr, cfg.AltoriaPlay.Forums.DefaultSettings)))
	mux.Handle("GET /altoriaplay-service/forums/{id}/posts", gate(f.Forums, "forums", handlers.ListPosts(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/forums/{id}/posts", gate(f.Forums, "forums", handlers.CreatePost(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/posts/{id}/replies", gate(f.Forums, "forums", handlers.CreateReply(st, authMgr)))
	mux.Handle("PATCH /altoriaplay-service/forums/{id}/settings", gate(f.Forums, "forums", handlers.UpdateForumSettings(st, authMgr)))

	// Group assets are stored on local disk and served by this process.
	assetPrefix := strings.TrimRight(groupAssets.URLPrefix, "/")
	assetHandler := http.StripPrefix(assetPrefix+"/", http.FileServer(http.Dir(groupAssets.StorageDir)))
	mux.Handle("GET "+assetPrefix+"/", http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		// Only the generated <group-id>/<filename> paths are public. Do not
		// expose directory listings or arbitrary files from the storage root.
		relative := strings.TrimPrefix(r.URL.Path, assetPrefix+"/")
		parts := strings.Split(strings.Trim(relative, "/"), "/")
		if len(parts) != 2 {
			http.NotFound(w, r)
			return
		}
		validGroupID := parts[0] != ""
		for _, ch := range parts[0] {
			if ch < '0' || ch > '9' {
				validGroupID = false
				break
			}
		}
		validFilename := strings.HasPrefix(parts[1], "icon-") || strings.HasPrefix(parts[1], "cover-")
		if !validGroupID || !validFilename || strings.Contains(parts[1], "..") || filepath.Base(parts[1]) != parts[1] {
			http.NotFound(w, r)
			return
		}
		ext := strings.ToLower(filepath.Ext(parts[1]))
		if ext != ".png" && ext != ".jpg" && ext != ".gif" && ext != ".webp" {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("X-Content-Type-Options", "nosniff")
		w.Header().Set("Cache-Control", "public, max-age=86400, immutable")
		assetHandler.ServeHTTP(w, r)
	}))

	// Groups and group chat.
	mux.Handle("GET /altoriaplay-service/groups", gate(f.Groups, "groups", handlers.ListGroups(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/groups", gate(f.Groups, "groups", handlers.CreateGroupWithStorage(st, authMgr, cfg.AltoriaPlay.Groups.DefaultConfig, cfg.AltoriaPlay.Groups.MaxGroupsPerUser, groupAssets)))
	mux.Handle("GET /altoriaplay-service/groups/me/invites", gate(f.Groups, "groups", handlers.ListMyGroupInvites(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/groups/{id}", gate(f.Groups, "groups", handlers.GetGroup(st, authMgr)))
	mux.Handle("PATCH /altoriaplay-service/groups/{id}/config", gate(f.Groups, "groups", handlers.UpdateGroupConfig(st, authMgr, cfg.AltoriaPlay.Groups.MaxMembersLimit)))
	mux.Handle("PATCH /altoriaplay-service/groups/{id}/settings", gate(f.Groups, "groups", handlers.UpdateGroupSettingsWithStorage(st, authMgr, groupAssets)))
	mux.Handle("POST /altoriaplay-service/groups/{id}/settings", gate(f.Groups, "groups", handlers.UpdateGroupSettingsWithStorage(st, authMgr, groupAssets)))
	mux.Handle("DELETE /altoriaplay-service/groups/{id}", gate(f.Groups, "groups", handlers.DeleteGroup(st, authMgr, groupAssets)))
	mux.Handle("POST /altoriaplay-service/groups/{id}/transfer-ownership", gate(f.Groups, "groups", handlers.TransferGroupOwnership(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/groups/{id}/roles", gate(f.Groups, "groups", handlers.ListGroupRoles(st)))
	mux.Handle("POST /altoriaplay-service/groups/{id}/roles", gate(f.Groups, "groups", handlers.CreateGroupRole(st, authMgr)))
	mux.Handle("PATCH /altoriaplay-service/groups/{id}/roles/{role}", gate(f.Groups, "groups", handlers.UpdateGroupRole(st, authMgr)))
	mux.Handle("DELETE /altoriaplay-service/groups/{id}/roles/{role}", gate(f.Groups, "groups", handlers.DeleteGroupRole(st, authMgr)))
	mux.Handle("PUT /altoriaplay-service/groups/{id}/members/{user_id}/role", gate(f.Groups, "groups", handlers.SetGroupMemberRole(st, authMgr)))
	mux.Handle("DELETE /altoriaplay-service/groups/{id}/members/{user_id}", gate(f.Groups, "groups", handlers.RemoveGroupMember(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/groups/{id}/members/{user_id}/ban", gate(f.Groups, "groups", handlers.BanGroupMember(st, authMgr)))
	mux.Handle("DELETE /altoriaplay-service/groups/{id}/members/{user_id}/ban", gate(f.Groups, "groups", handlers.UnbanGroupMember(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/groups/{id}/invites", gate(f.Groups, "groups", handlers.InviteGroupMember(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/groups/{id}/invites/accept", gate(f.Groups, "groups", handlers.AcceptGroupInvite(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/groups/{id}/leave", gate(f.Groups, "groups", handlers.LeaveGroup(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/groups/{id}/join", gate(f.Groups, "groups", handlers.JoinGroup(st, authMgr)))
	registerGroupContentRoutes(mux, f.Groups, st, authMgr)

	// Chat.
	mux.Handle("GET /altoriaplay-service/chats", gate(f.Chat, "chat", handlers.ListChats(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/chats/dm", gate(f.Chat, "chat", handlers.OpenDM(st, authMgr, cfg.AltoriaPlay.Chat.DMRequiresFriendship)))
	mux.Handle("POST /altoriaplay-service/chats/group", gate(f.Chat, "chat", handlers.CreateGroupChat(st, authMgr, cfg.AltoriaPlay.Chat.GroupInviteRequiresFriends)))
	mux.Handle("POST /altoriaplay-service/chats/{id}/invite", gate(f.Chat, "chat", handlers.InviteToGroupChat(st, authMgr, cfg.AltoriaPlay.Chat.GroupInviteRequiresFriends)))
	mux.Handle("GET /altoriaplay-service/chats/{id}/messages", gate(f.Chat, "chat", handlers.ListMessages(st, authMgr, cfg.AltoriaPlay.Chat.MaxMessagesPerFetch)))
	mux.Handle("POST /altoriaplay-service/chats/{id}/messages", gate(f.Chat, "chat", handlers.SendMessage(st, authMgr, cfg.AltoriaPlay.Chat.DMRequiresFriendship)))

	// Wallet and transactions.
	mux.Handle("GET /altoriaplay-service/economy/wallet", gate(f.Economy, "economy", handlers.GetWallet(st, authMgr, cfg.AltoriaPlay.Economy.CurrencyName)))
	mux.Handle("GET /altoriaplay-service/economy/transactions", gate(f.Economy, "economy", handlers.ListTransactions(st, authMgr)))

	// Admin.
	mux.Handle("GET /altoriaplay-service/admin/settings", gate(f.Admin, "admin", handlers.GetPlatformSettings(st, authMgr)))
	mux.Handle("PUT /altoriaplay-service/admin/settings", gate(f.Admin, "admin", handlers.SetPlatformSettings(st, authMgr)))
	mux.Handle("GET /altoriaplay-service/admin/admins", gate(f.Admin, "admin", handlers.ListAdmins(st, authMgr)))
	mux.Handle("POST /altoriaplay-service/admin/admins/{id}/grant", gate(f.Admin, "admin", handlers.GrantAdmin(st, authMgr, cfg.AltoriaPlay.Admin)))
	mux.Handle("POST /altoriaplay-service/admin/admins/{id}/revoke", gate(f.Admin, "admin", handlers.RevokeAdmin(st, authMgr, cfg.AltoriaPlay.Admin)))
	mux.Handle("PUT /altoriaplay-service/admin/users/{id}/restriction", gate(f.Admin, "admin", handlers.SetAccountRestriction(st, authMgr)))

	// Endpoint-specific request budgets are bounded by server.max_body_bytes,
	// which is applied as the outer hard cap. Group create/settings requests
	// allow two configured images plus multipart/JSON envelope overhead.
	catalogRequestLimit := cfg.AltoriaPlay.Catalog.MaxAssetBytes*4/3 + (64 << 10)
	atpfRequestLimit := cfg.AltoriaPlay.MaxATPFUploadBytes*4/3 + (64 << 10)
	groupAssetRequestLimit := 2*groupAssets.MaxImageBytes + (1 << 20)
	endpointLimits := withAPIBodyLimits(cfg.Server.MaxBodyBytes, 1<<20, 64<<10, catalogRequestLimit, atpfRequestLimit, groupAssetRequestLimit, withLogging(mux))
	requestSlots := make(chan struct{}, 256)
	handler := recoverPanics(withConcurrencyLimit(requestSlots, withBodyLimit(cfg.Server.MaxBodyBytes, endpointLimits)))
	srv := &http.Server{
		Addr: cfg.Server.Listen, Handler: handler,
		ReadHeaderTimeout: 10 * time.Second,
		ReadTimeout:       time.Duration(cfg.Server.ReadTimeoutSeconds) * time.Second,
		WriteTimeout:      time.Duration(cfg.Server.WriteTimeoutSeconds) * time.Second,
		IdleTimeout:       90 * time.Second,
		MaxHeaderBytes:    32 << 10,
	}

	serveErr := make(chan error, 1)
	go func() {
		log.Printf("AltoriaPlay API listening on %s (database=%s)", cfg.Server.Listen, cfg.Database.Driver)
		err := srv.ListenAndServe()
		if !errors.Is(err, http.ErrServerClosed) {
			serveErr <- err
			return
		}
		serveErr <- nil
	}()

	signalCtx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	if f.Presence {
		go handlers.RunPresenceSessionJanitor(signalCtx, st, cfg.AltoriaPlay.PresenceCodes)
	}
	select {
	case err := <-serveErr:
		return err
	case <-signalCtx.Done():
		ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
		defer cancel()
		if err := srv.Shutdown(ctx); err != nil {
			_ = srv.Close()
			return fmt.Errorf("graceful server shutdown: %w", err)
		}
		return <-serveErr
	}
}

func envOr(k, def string) string {
	if v := os.Getenv(k); v != "" {
		return v
	}
	return def
}

func withLogging(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		start := time.Now()
		next.ServeHTTP(w, r)
		log.Printf("%s %s %s", r.Method, r.URL.Path, time.Since(start).Round(time.Millisecond))
	})
}

func withBodyLimit(maxBytes int64, next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if maxBytes > 0 {
			if r.ContentLength > maxBytes {
				writeErrorJSON(w, http.StatusRequestEntityTooLarge, "request body exceeds the configured size limit")
				return
			}
			r.Body = http.MaxBytesReader(w, r.Body, maxBytes)
		}
		next.ServeHTTP(w, r)
	})
}

type responseStateWriter struct {
	http.ResponseWriter
	wroteHeader bool
}

func (w *responseStateWriter) WriteHeader(status int) {
	if w.wroteHeader {
		return
	}
	w.wroteHeader = true
	w.ResponseWriter.WriteHeader(status)
}

func (w *responseStateWriter) Write(data []byte) (int, error) {
	if !w.wroteHeader {
		w.WriteHeader(http.StatusOK)
	}
	return w.ResponseWriter.Write(data)
}

// developmentAssetGETHandler dispatches three legacy-compatible GET routes
// whose ServeMux patterns are ambiguous with each other. The router is mounted
// at /altoriaplay-service/assets/; the wrapped handlers retain their existing
// behavior by receiving the path values they normally obtain from ServeMux.
func developmentAssetGETHandler(uploadStatus, downloadAsset, listVersions http.Handler) http.Handler {
	const assetsPath = "/altoriaplay-service/assets/"
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		relativePath := strings.TrimPrefix(r.URL.Path, assetsPath)
		parts := strings.Split(relativePath, "/")
		if len(parts) != 2 || parts[0] == "" || parts[1] == "" {
			http.NotFound(w, r)
			return
		}

		// The uploads namespace is reserved and must take precedence for paths
		// such as /assets/uploads/download (where "download" is an upload ID).
		if parts[0] == "uploads" {
			r.SetPathValue("upload_id", parts[1])
			uploadStatus.ServeHTTP(w, r)
			return
		}

		switch parts[1] {
		case "download":
			r.SetPathValue("id", parts[0])
			downloadAsset.ServeHTTP(w, r)
		case "versions":
			r.SetPathValue("id", parts[0])
			listVersions.ServeHTTP(w, r)
		default:
			http.NotFound(w, r)
		}
	})
}

func recoverPanics(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		tracked := &responseStateWriter{ResponseWriter: w}
		defer func() {
			if v := recover(); v != nil {
				log.Printf("panic handling %s %s: %v\n%s", r.Method, r.URL.Path, v, debug.Stack())
				if !tracked.wroteHeader {
					writeErrorJSON(tracked, http.StatusInternalServerError, "internal server error")
				}
			}
		}()
		next.ServeHTTP(tracked, r)
	})
}

// registerGroupContentRoutes restores the group wall and announcements API.
// GET is public for existing groups; POST authorization is enforced by handlers:
// wall posts require group membership, announcements require manage_messages.
func registerGroupContentRoutes(mux *http.ServeMux, enabled bool, st *store.Store, am *auth.Manager) {
	mux.Handle("GET /altoriaplay-service/groups/{id}/wall", gate(enabled, "groups", handlers.GroupWall(st, am)))
	mux.Handle("POST /altoriaplay-service/groups/{id}/wall", gate(enabled, "groups", handlers.GroupWall(st, am)))
	mux.Handle("GET /altoriaplay-service/groups/{id}/announcements", gate(enabled, "groups", handlers.GroupAnnouncements(st, am)))
	mux.Handle("POST /altoriaplay-service/groups/{id}/announcements", gate(enabled, "groups", handlers.GroupAnnouncements(st, am)))
}

func gate(enabled bool, feature string, next http.Handler) http.Handler {
	if !enabled {
		return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			writeErrorJSON(w, http.StatusServiceUnavailable, feature+" service is disabled")
		})
	}
	return next
}

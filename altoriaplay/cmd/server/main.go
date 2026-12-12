package main

import (
	"log"
	"net/http"
	"os"
	"time"

	"altoriaplay/internal/auth"
	"altoriaplay/internal/config"
	"altoriaplay/internal/handlers"
	"altoriaplay/internal/store"
)

func main() {
	cfgPath := envOr("CONFIG_PATH", "./config.json")
	cfg, err := config.Load(cfgPath)
	if err != nil {
		log.Fatalf("config: %v", err)
	}

	secret := os.Getenv("TOKEN_SECRET")
	if secret == "" {
		log.Fatal("TOKEN_SECRET env var is required")
	}

	st, err := store.OpenWithConfig(store.DatabaseConfig{
		Driver:       cfg.Database.Driver,
		DSN:          cfg.Database.DSN,
		MaxOpenConns: cfg.Database.MaxOpenConns,
	})
	if err != nil {
		log.Fatalf("open store: %v", err)
	}
	defer st.Close()

	_ = st.SeedFromConfig(store.BrandConfig{
		BrandName:              cfg.AltoriaPlay.BrandName,
		RegistrationOpen:       cfg.AltoriaPlay.RegistrationOpen,
		MaxGamesPerUser:        cfg.AltoriaPlay.MaxGamesPerUser,
		CurrencyName:           cfg.AltoriaPlay.Economy.CurrencyName,
		EconomyEnabled:         cfg.AltoriaPlay.Economy.Enabled,
		StartingBalance:        cfg.AltoriaPlay.Economy.StartingBalance,
		CreatorRevenueSharePct: cfg.AltoriaPlay.Economy.CreatorRevenueSharePct,
	})

	// Sync config-listed admins on every boot (never demotes).
	if err := st.SyncAdmins(store.AdminSyncConfig{
		Usernames:     cfg.AltoriaPlay.Admin.Usernames,
		UserIDs:       cfg.AltoriaPlay.Admin.UserIDs,
		SyncOnStartup: cfg.AltoriaPlay.Admin.SyncOnStartup,
	}); err != nil {
		log.Fatalf("sync admins: %v", err)
	}
	if len(cfg.AltoriaPlay.Admin.Usernames) > 0 {
		log.Printf("config admins: usernames=%v user_ids=%v",
			cfg.AltoriaPlay.Admin.Usernames, cfg.AltoriaPlay.Admin.UserIDs)
	}

	authMgr := auth.New(secret, time.Duration(cfg.Auth.TokenTTLHours)*time.Hour)

	f := cfg.AltoriaPlay.Features
	ai := cfg.AIAssistant

	mux := http.NewServeMux()

	// ---- RoCRAFTERO AI Assistant (isolated from AltoriaPlay config) ----
	mux.HandleFunc("POST /ai-assistant-service/chat",
		gate(ai.Enabled, "ai_assistant", handlers.AssistantChat(st, ai)))
	mux.HandleFunc("GET /ai-assistant-service/info",
		gate(ai.Enabled, "ai_assistant", handlers.AssistantInfo(ai)))

	// ---- AltoriaPlay: public feature status ----
	mux.HandleFunc("GET /altoriaplay-service/features", handlers.FeatureStatus(f))

	// ---- AltoriaPlay: auth ----
	mux.HandleFunc("POST /altoriaplay-service/auth/register",
		gate(f.Registration, "registration",
			handlers.Register(st, authMgr,
				int64(cfg.Auth.BcryptCost),
				cfg.AltoriaPlay.Economy.StartingBalance,
				cfg.AltoriaPlay.Admin)))
	mux.HandleFunc("POST /altoriaplay-service/auth/login",
		gate(f.Auth, "auth", handlers.Login(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/auth/logout",
		gate(f.Auth, "auth", handlers.Logout(st, authMgr)))
	mux.HandleFunc("GET /altoriaplay-service/auth/me",
		gate(f.Auth, "auth", handlers.Me(st, authMgr)))

	// ---- Users / profiles ----
	mux.HandleFunc("GET /altoriaplay-service/users/{id}",
		gate(f.Users, "users", handlers.GetUser(st, authMgr)))
	mux.HandleFunc("PATCH /altoriaplay-service/users/me",
		gate(f.Users, "users", handlers.UpdateMe(st, authMgr)))
	mux.HandleFunc("GET /altoriaplay-service/users/{id}/inventory",
		gate(f.Inventory, "inventory", handlers.GetUserInventory(st, authMgr)))

	// ---- Presence / friends ----
	mux.HandleFunc("PUT /altoriaplay-service/presence",
		gate(f.Presence, "presence", handlers.SetPresence(st, authMgr)))
	mux.HandleFunc("GET /altoriaplay-service/presence",
		gate(f.Presence, "presence", handlers.GetPresence(st, authMgr)))
	mux.HandleFunc("GET /altoriaplay-service/friends",
		gate(f.Friends, "friends", handlers.ListFriends(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/friend-requests",
		gate(f.Friends, "friends", handlers.SendFriendRequest(st, authMgr)))
	mux.HandleFunc("GET /altoriaplay-service/friend-requests",
		gate(f.Friends, "friends", handlers.ListFriendRequests(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/friend-requests/{id}/accept",
		gate(f.Friends, "friends", handlers.AcceptFriendRequest(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/friend-requests/{id}/decline",
		gate(f.Friends, "friends", handlers.DeclineFriendRequest(st, authMgr)))

	// ---- Catalog + codes + economy ----
	mux.HandleFunc("GET /altoriaplay-service/catalog",
		gate(f.Catalog, "catalog", handlers.ListCatalog(st)))
	mux.HandleFunc("GET /altoriaplay-service/catalog/{id}",
		gate(f.Catalog, "catalog", handlers.GetCatalogItem(st)))
	mux.HandleFunc("POST /altoriaplay-service/catalog",
		gate(f.Catalog, "catalog", handlers.CreateCatalogItem(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/catalog/{id}/publish",
		gate(f.Catalog, "catalog", handlers.PublishCatalogItem(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/catalog/{id}/purchase",
		gate(f.Catalog, "catalog",
			gate(f.Economy, "economy", handlers.PurchaseCatalogItem(st, authMgr))))
	mux.HandleFunc("POST /altoriaplay-service/codes/redeem",
		gate(f.CodesRedemption, "codes_redemption",
			gate(f.Inventory, "inventory", handlers.RedeemCode(st, authMgr))))

	// ---- Games (.ATPF) ----
	mux.HandleFunc("GET /altoriaplay-service/games",
		gate(f.Games, "games", handlers.ListGames(st)))
	mux.HandleFunc("POST /altoriaplay-service/games",
		gate(f.Games, "games", handlers.CreateGame(st, authMgr)))
	mux.HandleFunc("GET /altoriaplay-service/games/{id}",
		gate(f.Games, "games", handlers.GetGame(st, authMgr)))
	mux.HandleFunc("PUT /altoriaplay-service/games/{id}",
		gate(f.Games, "games", handlers.UpdateGame(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/games/{id}/publish",
		gate(f.Games, "games",
			handlers.PublishGame(st, authMgr, cfg.AltoriaPlay.MaxATPFUploadBytes)))
	mux.HandleFunc("GET /altoriaplay-service/games/{id}/download",
		gate(f.Games, "games", handlers.DownloadGame(st)))

	// ---- Forums ----
	mux.HandleFunc("GET /altoriaplay-service/forums",
		gate(f.Forums, "forums", handlers.ListForums(st)))
	mux.HandleFunc("POST /altoriaplay-service/forums",
		gate(f.Forums, "forums", handlers.CreateForum(st, authMgr)))
	mux.HandleFunc("GET /altoriaplay-service/forums/{id}/posts",
		gate(f.Forums, "forums", handlers.ListPosts(st)))
	mux.HandleFunc("POST /altoriaplay-service/forums/{id}/posts",
		gate(f.Forums, "forums", handlers.CreatePost(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/posts/{id}/replies",
		gate(f.Forums, "forums", handlers.CreateReply(st, authMgr)))
	mux.HandleFunc("PATCH /altoriaplay-service/forums/{id}/settings",
		gate(f.Forums, "forums", handlers.UpdateForumSettings(st, authMgr)))

	// ---- Groups ----
	mux.HandleFunc("GET /altoriaplay-service/groups",
		gate(f.Groups, "groups", handlers.ListGroups(st)))
	mux.HandleFunc("POST /altoriaplay-service/groups",
		gate(f.Groups, "groups", handlers.CreateGroup(st, authMgr)))
	mux.HandleFunc("GET /altoriaplay-service/groups/{id}",
		gate(f.Groups, "groups", handlers.GetGroup(st)))
	mux.HandleFunc("PATCH /altoriaplay-service/groups/{id}/config",
		gate(f.Groups, "groups", handlers.UpdateGroupConfig(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/groups/{id}/join",
		gate(f.Groups, "groups", handlers.JoinGroup(st, authMgr)))

	// ---- Chat ----
	mux.HandleFunc("GET /altoriaplay-service/chats",
		gate(f.Chat, "chat", handlers.ListChats(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/chats/dm",
		gate(f.Chat, "chat", handlers.OpenDM(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/chats/group",
		gate(f.Chat, "chat", handlers.CreateGroupChat(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/chats/{id}/invite",
		gate(f.Chat, "chat", handlers.InviteToGroupChat(st, authMgr)))
	mux.HandleFunc("GET /altoriaplay-service/chats/{id}/messages",
		gate(f.Chat, "chat", handlers.ListMessages(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/chats/{id}/messages",
		gate(f.Chat, "chat", handlers.SendMessage(st, authMgr)))

	// ---- Economy ----
	mux.HandleFunc("GET /altoriaplay-service/economy/wallet",
		gate(f.Economy, "economy", handlers.GetWallet(st, authMgr)))
	mux.HandleFunc("GET /altoriaplay-service/economy/transactions",
		gate(f.Economy, "economy", handlers.ListTransactions(st, authMgr)))

	// ---- Admin: platform settings ----
	mux.HandleFunc("GET /altoriaplay-service/admin/settings",
		gate(f.Admin, "admin", handlers.GetPlatformSettings(st, authMgr)))
	mux.HandleFunc("PUT /altoriaplay-service/admin/settings",
		gate(f.Admin, "admin", handlers.SetPlatformSettings(st, authMgr)))

	// ---- Admin: admin roster (config-driven) ----
	mux.HandleFunc("GET /altoriaplay-service/admin/admins",
		gate(f.Admin, "admin", handlers.ListAdmins(st, authMgr)))
	mux.HandleFunc("POST /altoriaplay-service/admin/admins/{id}/grant",
		gate(f.Admin, "admin",
			handlers.GrantAdmin(st, authMgr, cfg.AltoriaPlay.Admin)))
	mux.HandleFunc("POST /altoriaplay-service/admin/admins/{id}/revoke",
		gate(f.Admin, "admin",
			handlers.RevokeAdmin(st, authMgr, cfg.AltoriaPlay.Admin)))

	srv := &http.Server{
		Addr:         cfg.Server.Listen,
		Handler:      withLogging(mux),
		ReadTimeout:  time.Duration(cfg.Server.ReadTimeoutSeconds) * time.Second,
		WriteTimeout: time.Duration(cfg.Server.WriteTimeoutSeconds) * time.Second,
	}
	log.Printf("listening on %s (driver=%s)", cfg.Server.Listen, cfg.Database.Driver)
	log.Fatal(srv.ListenAndServe())
}

func envOr(k, def string) string {
	if v := os.Getenv(k); v != "" {
		return v
	}
	return def
}

func withLogging(h http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		log.Printf("%s %s", r.Method, r.URL.Path)
		h.ServeHTTP(w, r)
	})
}

// gate keeps independently configurable services from exposing disabled routes.
func gate(enabled bool, feature string, next http.Handler) http.Handler {
	if !enabled {
		return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			http.Error(w, feature+" service is disabled", http.StatusServiceUnavailable)
		})
	}
	return next
}

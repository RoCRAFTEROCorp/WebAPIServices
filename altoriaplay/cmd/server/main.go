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
	if err != nil { log.Fatalf("config: %v", err) }

	secret := os.Getenv("TOKEN_SECRET")
	if secret == "" { log.Fatal("TOKEN_SECRET env var is required") }

	st, err := store.OpenWithConfig(store.DatabaseConfig{
		Driver:       cfg.Database.Driver,
		DSN:          cfg.Database.DSN,
		MaxOpenConns: cfg.Database.MaxOpenConns,
	})
	if err != nil { log.Fatalf("open store: %v", err) }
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

	authMgr := auth.New(secret, time.Duration(cfg.Auth.TokenTTLHours)*time.Hour)

	mux := http.NewServeMux()

	// ---- RoCRAFTERO AI Assistant (isolated from AltoriaPlay config) ----
	mux.HandleFunc("POST /ai-assistant-service/chat", handlers.AssistantChat(st, cfg.AIAssistant))
	mux.HandleFunc("GET  /ai-assistant-service/info", handlers.AssistantInfo(cfg.AIAssistant))

	// ---- AltoriaPlay: auth ----
	mux.HandleFunc("POST /altoriaplay-service/auth/register", handlers.Register(st, authMgr, int64(cfg.Auth.BcryptCost), cfg.AltoriaPlay.Economy.StartingBalance))
	mux.HandleFunc("POST /altoriaplay-service/auth/login", handlers.Login(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/auth/logout", handlers.Logout(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/auth/me", handlers.Me(st, authMgr))

	// ---- Users / profiles ----
	mux.HandleFunc("GET  /altoriaplay-service/users/{id}", handlers.GetUser(st, authMgr))
	mux.HandleFunc("PATCH /altoriaplay-service/users/me", handlers.UpdateMe(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/users/{id}/inventory", handlers.GetUserInventory(st, authMgr))

	// ---- Presence ----
	mux.HandleFunc("PUT  /altoriaplay-service/presence", handlers.SetPresence(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/presence", handlers.GetPresence(st, authMgr))

	// ---- Friends ----
	mux.HandleFunc("GET  /altoriaplay-service/friends", handlers.ListFriends(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/friend-requests", handlers.SendFriendRequest(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/friend-requests", handlers.ListFriendRequests(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/friend-requests/{id}/accept", handlers.AcceptFriendRequest(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/friend-requests/{id}/decline", handlers.DeclineFriendRequest(st, authMgr))

	// ---- Catalog + inventory + codes ----
	mux.HandleFunc("GET  /altoriaplay-service/catalog", handlers.ListCatalog(st))
	mux.HandleFunc("GET  /altoriaplay-service/catalog/{id}", handlers.GetCatalogItem(st))
	mux.HandleFunc("POST /altoriaplay-service/catalog", handlers.CreateCatalogItem(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/catalog/{id}/publish", handlers.PublishCatalogItem(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/catalog/{id}/purchase", handlers.PurchaseCatalogItem(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/codes/redeem", handlers.RedeemCode(st, authMgr))

	// ---- Games (.ATPF) ----
	mux.HandleFunc("GET  /altoriaplay-service/games", handlers.ListGames(st))
	mux.HandleFunc("POST /altoriaplay-service/games", handlers.CreateGame(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/games/{id}", handlers.GetGame(st, authMgr))
	mux.HandleFunc("PUT  /altoriaplay-service/games/{id}", handlers.UpdateGame(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/games/{id}/publish", handlers.PublishGame(st, authMgr, cfg.AltoriaPlay.MaxATPFUploadBytes))
	mux.HandleFunc("GET  /altoriaplay-service/games/{id}/download", handlers.DownloadGame(st))

	// ---- Forums ----
	mux.HandleFunc("GET  /altoriaplay-service/forums", handlers.ListForums(st))
	mux.HandleFunc("POST /altoriaplay-service/forums", handlers.CreateForum(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/forums/{id}/posts", handlers.ListPosts(st))
	mux.HandleFunc("POST /altoriaplay-service/forums/{id}/posts", handlers.CreatePost(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/posts/{id}/replies", handlers.CreateReply(st, authMgr))
	mux.HandleFunc("PATCH /altoriaplay-service/forums/{id}/settings", handlers.UpdateForumSettings(st, authMgr))

	// ---- Groups ----
	mux.HandleFunc("GET  /altoriaplay-service/groups", handlers.ListGroups(st))
	mux.HandleFunc("POST /altoriaplay-service/groups", handlers.CreateGroup(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/groups/{id}", handlers.GetGroup(st))
	mux.HandleFunc("PATCH /altoriaplay-service/groups/{id}/config", handlers.UpdateGroupConfig(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/groups/{id}/join", handlers.JoinGroup(st, authMgr))

	// ---- Chat ----
	mux.HandleFunc("GET  /altoriaplay-service/chats", handlers.ListChats(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/chats/dm", handlers.OpenDM(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/chats/group", handlers.CreateGroupChat(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/chats/{id}/invite", handlers.InviteToGroupChat(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/chats/{id}/messages", handlers.ListMessages(st, authMgr))
	mux.HandleFunc("POST /altoriaplay-service/chats/{id}/messages", handlers.SendMessage(st, authMgr))

	// ---- Economy (Bricks) ----
	mux.HandleFunc("GET  /altoriaplay-service/economy/wallet", handlers.GetWallet(st, authMgr))
	mux.HandleFunc("GET  /altoriaplay-service/economy/transactions", handlers.ListTransactions(st, authMgr))

	// ---- Admin ----
	mux.HandleFunc("GET  /altoriaplay-service/admin/settings", handlers.GetPlatformSettings(st, authMgr))
	mux.HandleFunc("PUT  /altoriaplay-service/admin/settings", handlers.SetPlatformSettings(st, authMgr))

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
	if v := os.Getenv(k); v != "" { return v }
	return def
}

func withLogging(h http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		log.Printf("%s %s", r.Method, r.URL.Path)
		h.ServeHTTP(w, r)
	})
}

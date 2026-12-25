package main

import (
	"encoding/json"
	"net"
	"net/http"
	"strconv"
	"strings"
	"sync"
	"time"
	"unicode"
	"unicode/utf8"
)

type rateEntry struct {
	started time.Time
	count   int
}

type ipRateLimiter struct {
	mu         sync.Mutex
	entries    map[string]rateEntry
	limit      int
	window     time.Duration
	maxEntries int
}

func newIPRateLimiter(limit int, window time.Duration) *ipRateLimiter {
	if limit <= 0 {
		limit = 1
	}
	if window <= 0 {
		window = time.Minute
	}
	return &ipRateLimiter{
		entries: make(map[string]rateEntry), limit: limit, window: window, maxEntries: 4096,
	}
}

func (l *ipRateLimiter) allow(ip string, now time.Time) bool {
	if l == nil {
		return true
	}
	ip = strings.TrimSpace(ip)
	if ip == "" {
		ip = "unknown"
	}
	l.mu.Lock()
	defer l.mu.Unlock()

	if entry, ok := l.entries[ip]; ok {
		if now.Sub(entry.started) >= l.window || now.Before(entry.started) {
			l.entries[ip] = rateEntry{started: now, count: 1}
			return true
		}
		if entry.count >= l.limit {
			return false
		}
		entry.count++
		l.entries[ip] = entry
		return true
	}

	if len(l.entries) >= l.maxEntries {
		for key, entry := range l.entries {
			if now.Sub(entry.started) >= l.window || now.Before(entry.started) {
				delete(l.entries, key)
			}
		}
		// Fail closed rather than allowing unbounded memory growth under a
		// flood of unique source addresses.
		if len(l.entries) >= l.maxEntries {
			return false
		}
	}
	l.entries[ip] = rateEntry{started: now, count: 1}
	return true
}

func remoteIP(remoteAddr string) string {
	host, _, err := net.SplitHostPort(remoteAddr)
	if err == nil {
		return host
	}
	return strings.TrimSpace(remoteAddr)
}

func withIPRateLimit(limiter *ipRateLimiter, next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if limiter != nil && !limiter.allow(remoteIP(r.RemoteAddr), time.Now()) {
			seconds := int(limiter.window.Seconds())
			if seconds < 1 {
				seconds = 1
			}
			w.Header().Set("Retry-After", strconv.Itoa(seconds))
			writeErrorJSON(w, http.StatusTooManyRequests, "too many requests; try again later")
			return
		}
		next.ServeHTTP(w, r)
	})
}

func withSemaphore(slots chan struct{}, next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if slots == nil {
			next.ServeHTTP(w, r)
			return
		}
		select {
		case slots <- struct{}{}:
			defer func() { <-slots }()
			next.ServeHTTP(w, r)
		default:
			writeErrorJSON(w, http.StatusServiceUnavailable, "upload capacity is busy; retry shortly")
		}
	})
}

// withConcurrencyLimit bounds the number of active HTTP handlers so a burst of
// clients cannot create an unbounded queue of goroutines waiting on the single
// SQLite connection or consuming memory while uploading request bodies.
func withConcurrencyLimit(slots chan struct{}, next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if slots == nil {
			next.ServeHTTP(w, r)
			return
		}
		select {
		case slots <- struct{}{}:
			defer func() { <-slots }()
			next.ServeHTTP(w, r)
		default:
			writeErrorJSON(w, http.StatusServiceUnavailable, "server is busy; retry shortly")
		}
	})
}

func withAPIBodyLimits(globalLimit, defaultLimit, assistantLimit, catalogLimit, atpfLimit, groupAssetLimit int64, next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		limit := defaultLimit
		path := r.URL.Path
		switch {
		case path == "/ai-assistant-service/chat":
			limit = assistantLimit
		case (path == "/altoriaplay-service/catalog" || path == "/altoriaplay-service/assets") && r.Method == http.MethodPost:
			limit = catalogLimit
		case strings.HasPrefix(path, "/altoriaplay-service/games/") && strings.HasSuffix(path, "/publish") && r.Method == http.MethodPost:
			limit = atpfLimit
		case (path == "/altoriaplay-service/groups" && r.Method == http.MethodPost) ||
			(strings.HasPrefix(path, "/altoriaplay-service/groups/") &&
				strings.HasSuffix(path, "/settings") &&
				(r.Method == http.MethodPatch || r.Method == http.MethodPost)):
			limit = groupAssetLimit
		}
		if globalLimit > 0 && (limit <= 0 || globalLimit < limit) {
			limit = globalLimit
		}
		if limit > 0 {
			if r.ContentLength > limit {
				writeErrorJSON(w, http.StatusRequestEntityTooLarge, "request body exceeds the endpoint size limit")
				return
			}
			r.Body = http.MaxBytesReader(w, r.Body, limit)
		}
		next.ServeHTTP(w, r)
	})
}

func writeErrorJSON(w http.ResponseWriter, status int, message string) {
	message = strings.TrimSpace(message)
	if message != "" {
		r, size := utf8.DecodeRuneInString(message)
		message = string(unicode.ToUpper(r)) + message[size:]
	}
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.Header().Set("X-Content-Type-Options", "nosniff")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(map[string]string{"error": message})
}

package main

import (
	"net/http"
	"net/http/httptest"
	"testing"
	"time"
)

func TestIPRateLimiterEnforcesAndResetsWindow(t *testing.T) {
	limiter := newIPRateLimiter(2, time.Minute)
	now := time.Date(2026, 12, 12, 10, 0, 0, 0, time.UTC)
	if !limiter.allow("192.0.2.1", now) || !limiter.allow("192.0.2.1", now.Add(time.Second)) {
		t.Fatal("first two attempts should be allowed")
	}
	if limiter.allow("192.0.2.1", now.Add(2*time.Second)) {
		t.Fatal("third attempt inside the window should be rejected")
	}
	if !limiter.allow("192.0.2.1", now.Add(time.Minute)) {
		t.Fatal("request should be allowed after window reset")
	}
}

func TestRemoteIPParsesIPv4AndIPv6(t *testing.T) {
	if got := remoteIP("192.0.2.2:1234"); got != "192.0.2.2" {
		t.Fatalf("unexpected IPv4 address %q", got)
	}
	if got := remoteIP("[2001:db8::1]:443"); got != "2001:db8::1" {
		t.Fatalf("unexpected IPv6 address %q", got)
	}
}

func TestConcurrencyLimitRejectsWhenSaturated(t *testing.T) {
	slots := make(chan struct{}, 1)
	slots <- struct{}{}
	nextCalled := false
	h := withConcurrencyLimit(slots, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		nextCalled = true
		w.WriteHeader(http.StatusNoContent)
	}))
	rec := httptest.NewRecorder()
	h.ServeHTTP(rec, httptest.NewRequest(http.MethodGet, "/", nil))
	if rec.Code != http.StatusServiceUnavailable {
		t.Fatalf("expected 503 while saturated, got %d", rec.Code)
	}
	if nextCalled {
		t.Fatal("next handler should not run when request limit is saturated")
	}
}

func TestConcurrencyLimitReleasesSlotAfterRequest(t *testing.T) {
	slots := make(chan struct{}, 1)
	h := withConcurrencyLimit(slots, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.WriteHeader(http.StatusNoContent)
	}))
	rec := httptest.NewRecorder()
	h.ServeHTTP(rec, httptest.NewRequest(http.MethodGet, "/", nil))
	if rec.Code != http.StatusNoContent {
		t.Fatalf("expected 204, got %d", rec.Code)
	}
	if len(slots) != 0 {
		t.Fatal("request slot was not released")
	}
}

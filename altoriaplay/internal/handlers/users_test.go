package handlers

import "testing"

func TestValidPresenceStatusUsesConfiguredCodes(t *testing.T) {
	allowed := map[int]struct{}{10: {}, 20: {}}
	for _, value := range []int{10, 20} {
		if !validPresenceStatus(value, allowed) {
			t.Fatalf("configured presence status %d should be accepted", value)
		}
	}
	for _, value := range []int{0, 1, 2, 3, 30} {
		if validPresenceStatus(value, allowed) {
			t.Fatalf("unconfigured presence status %d should be rejected", value)
		}
	}
}

package handlers

import (
	"encoding/base64"
	"os"
	"path/filepath"
	"testing"

	"altoriaplay/internal/config"
)

func TestNormalizeGroupRoleName(t *testing.T) {
	got, err := normalizeGroupRoleName(" Community Moderator ")
	if err != nil || got != "community_moderator" {
		t.Fatalf("unexpected normalized role: %q, %v", got, err)
	}
	for _, value := range []string{"", "owner!", "_hidden", "x", "role name that is much too long to be accepted here"} {
		if _, err := normalizeGroupRoleName(value); err == nil {
			t.Errorf("expected role name %q to be rejected", value)
		}
	}
}

func TestValidateGroupPermissions(t *testing.T) {
	permissions, err := validateGroupPermissions(map[string]bool{"kick_members": true, "invite_members": false})
	if err != nil {
		t.Fatal(err)
	}
	if !permissions["kick_members"] || permissions["invite_members"] || permissions["manage_roles"] {
		t.Fatalf("unexpected normalized permissions: %#v", permissions)
	}
	if _, err := validateGroupPermissions(map[string]bool{"root_access": true}); err == nil {
		t.Fatal("unknown group permission should be rejected")
	}
}

func TestPermissionsCannotExceedActor(t *testing.T) {
	actor := groupRolePermissions{"manage_roles": true, "kick_members": true, "ban_members": false}
	if !permissionsWithinActor(groupRolePermissions{"kick_members": true}, actor) {
		t.Fatal("subset permission should be allowed")
	}
	if permissionsWithinActor(groupRolePermissions{"ban_members": true}, actor) {
		t.Fatal("permission escalation should be rejected")
	}
}

func TestSaveGroupImageServesFromConfiguredPath(t *testing.T) {
	const onePixelPNG = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jZQAAAABJRU5ErkJggg=="
	data, err := base64.StdEncoding.DecodeString(onePixelPNG)
	if err != nil {
		t.Fatal(err)
	}
	dir := t.TempDir()
	tmp := filepath.Join(dir, "upload")
	if err := os.WriteFile(tmp, data, 0600); err != nil {
		t.Fatal(err)
	}
	file, err := os.Open(tmp)
	if err != nil {
		t.Fatal(err)
	}
	assets := config.GroupAssetsConfig{StorageDir: filepath.Join(dir, "assets"), URLPrefix: "/media/groups", MaxImageBytes: 1024}
	url, err := saveGroupImage(assets, 47, "icon", file)
	if err != nil {
		t.Fatalf("valid PNG upload rejected: %v", err)
	}
	if filepath.Ext(url) != ".png" || url[:len("/media/groups/47/")] != "/media/groups/47/" {
		t.Fatalf("unexpected local image URL %q", url)
	}
	stored := filepath.Join(assets.StorageDir, "47", filepath.Base(url))
	if info, err := os.Stat(stored); err != nil || info.Size() != int64(len(data)) {
		t.Fatalf("stored image missing or wrong size: %v", err)
	}
	removeGroupImage(assets, url)
	if _, err := os.Stat(stored); !os.IsNotExist(err) {
		t.Fatalf("stored image was not removed: %v", err)
	}
}

func TestValidLocalGroupImageIsScopedToGroup(t *testing.T) {
	assets := config.GroupAssetsConfig{URLPrefix: "/media/groups"}
	if !validGroupImageValue("/media/groups/12/icon-a.png", assets) || !validLocalGroupImageForID("/media/groups/12/icon-a.png", assets, 12) {
		t.Fatal("an image URL belonging to this group should be accepted")
	}
	if validLocalGroupImageForID("/media/groups/13/icon-a.png", assets, 12) {
		t.Fatal("a local image URL belonging to another group should be rejected")
	}
}

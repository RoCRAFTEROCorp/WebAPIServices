package handlers

import (
	"crypto/rand"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"mime/multipart"
	"net/http"
	"os"
	"path/filepath"
	"strconv"
	"strings"

	"altoriaplay/internal/config"
	"altoriaplay/internal/store"
)

func saveGroupImage(cfg config.GroupAssetsConfig, groupID int64, kind string, src multipart.File) (string, error) {
	if src == nil || groupID <= 0 || (kind != "icon" && kind != "cover") {
		return "", errors.New("invalid group image upload")
	}
	defer src.Close()
	limit := cfg.MaxImageBytes
	if limit <= 0 {
		limit = 5 << 20
	}
	data, err := io.ReadAll(io.LimitReader(src, limit+1))
	if err != nil {
		return "", fmt.Errorf("read image upload: %w", err)
	}
	if int64(len(data)) == 0 || int64(len(data)) > limit {
		return "", fmt.Errorf("image must be between 1 byte and %d bytes", limit)
	}
	contentType := http.DetectContentType(data)
	ext := ""
	switch {
	case strings.HasPrefix(contentType, "image/png") && len(data) >= 8 && string(data[:8]) == "\x89PNG\r\n\x1a\n":
		ext = ".png"
	case strings.HasPrefix(contentType, "image/jpeg") && len(data) >= 3 && data[0] == 0xff && data[1] == 0xd8 && data[2] == 0xff:
		ext = ".jpg"
	case strings.HasPrefix(contentType, "image/gif") && len(data) >= 6 && (string(data[:6]) == "GIF87a" || string(data[:6]) == "GIF89a"):
		ext = ".gif"
	case len(data) >= 12 && string(data[:4]) == "RIFF" && string(data[8:12]) == "WEBP":
		ext = ".webp"
	default:
		return "", errors.New("unsupported image format; use PNG, JPEG, GIF, or WebP")
	}
	var random [16]byte
	if _, err := rand.Read(random[:]); err != nil {
		return "", fmt.Errorf("generate image filename: %w", err)
	}
	filename := kind + "-" + hex.EncodeToString(random[:]) + ext
	groupDir := filepath.Join(cfg.StorageDir, strconv.FormatInt(groupID, 10))
	if err := os.MkdirAll(groupDir, 0750); err != nil {
		return "", fmt.Errorf("create group asset directory: %w", err)
	}
	path := filepath.Join(groupDir, filename)
	if err := os.WriteFile(path, data, 0640); err != nil {
		return "", fmt.Errorf("store group image: %w", err)
	}
	return strings.TrimRight(cfg.URLPrefix, "/") + "/" + strconv.FormatInt(groupID, 10) + "/" + filename, nil
}

func removeGroupImage(cfg config.GroupAssetsConfig, imageURL string) {
	prefix := strings.TrimRight(cfg.URLPrefix, "/") + "/"
	if !strings.HasPrefix(imageURL, prefix) {
		return
	}
	rel := strings.TrimPrefix(imageURL, prefix)
	clean := filepath.Clean(filepath.FromSlash(rel))
	if clean == "." || filepath.IsAbs(clean) || clean == ".." || strings.HasPrefix(clean, ".."+string(filepath.Separator)) {
		return
	}
	_ = os.Remove(filepath.Join(cfg.StorageDir, clean))
}

func loadGroupImageURLs(db *store.DB, groupID int64) (string, string, error) {
	var iconURL, coverURL string
	err := db.QueryRow(`SELECT icon_url,cover_url FROM groups WHERE id=?`, groupID).Scan(&iconURL, &coverURL)
	return iconURL, coverURL, err
}

type groupRequest struct {
	Name        *string
	Description *string
	IconURL     *string
	CoverURL    *string
	IconFile    multipart.File
	CoverFile   multipart.File
}

func parseGroupRequest(r *http.Request) (groupRequest, error) {
	var input groupRequest
	if strings.HasPrefix(strings.ToLower(r.Header.Get("Content-Type")), "multipart/form-data") {
		if err := r.ParseMultipartForm(1 << 20); err != nil {
			return input, err
		}
		form := r.MultipartForm.Value
		readField := func(name string) *string {
			values, ok := form[name]
			if !ok || len(values) == 0 {
				return nil
			}
			value := values[0]
			return &value
		}
		input.Name = readField("name")
		input.Description = readField("description")
		input.IconURL = readField("icon_url")
		input.CoverURL = readField("cover_url")
		openFile := func(names ...string) (multipart.File, error) {
			for _, name := range names {
				file, _, err := r.FormFile(name)
				if err == nil {
					return file, nil
				}
				if !errors.Is(err, http.ErrMissingFile) {
					return nil, err
				}
			}
			return nil, nil
		}
		var err error
		input.IconFile, err = openFile("icon_file", "icon")
		if err != nil {
			return input, err
		}
		input.CoverFile, err = openFile("cover_file", "cover")
		if err != nil {
			if input.IconFile != nil {
				_ = input.IconFile.Close()
			}
			return input, err
		}
		return input, nil
	}
	var body struct {
		Name        *string `json:"name"`
		Description *string `json:"description"`
		IconURL     *string `json:"icon_url"`
		CoverURL    *string `json:"cover_url"`
	}
	if err := decode(r, &body); err != nil {
		return input, err
	}
	input.Name, input.Description, input.IconURL, input.CoverURL = body.Name, body.Description, body.IconURL, body.CoverURL
	return input, nil
}

func closeGroupRequest(input *groupRequest) {
	if input.IconFile != nil {
		_ = input.IconFile.Close()
	}
	if input.CoverFile != nil {
		_ = input.CoverFile.Close()
	}
}

func validateGroupText(name, description string) error {
	if strings.TrimSpace(name) == "" || len(name) > 64 || len(description) > 1000 {
		return errors.New("name (1-64 characters) and description (maximum 1000 characters) are required")
	}
	return nil
}

func validGroupImageValue(value string, cfg config.GroupAssetsConfig) bool {
	value = strings.TrimSpace(value)
	if value == "" || validGroupImageURL(value) {
		return true
	}
	prefix := strings.TrimRight(cfg.URLPrefix, "/") + "/"
	return strings.HasPrefix(value, prefix) && !strings.Contains(value[len(prefix):], "..") && len(value) <= 2048
}

func cleanupGroupDirectory(cfg config.GroupAssetsConfig, groupID int64) {
	if groupID > 0 {
		_ = os.RemoveAll(filepath.Join(cfg.StorageDir, strconv.FormatInt(groupID, 10)))
	}
}

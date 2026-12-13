package formats

import (
	"bytes"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"encoding/xml"
	"errors"
	"fmt"
	"math"
	"strings"
)

const (
	MagicATPF     = "ATPF"
	MagicATPM     = "ATPM"
	FormatVer     = 1
	MaxATPFBytes  = 200 << 20
	MaxAssetBytes = 50 << 20
)

type ATDocument struct {
	Name          string         `json:"name"`
	EngineVersion string         `json:"engine_version"`
	World         map[string]any `json:"world,omitempty"`
	Instances     []Instance     `json:"instances"`
	Assets        []Asset        `json:"assets,omitempty"`
}

type Instance struct {
	Class      string         `json:"class"`
	Name       string         `json:"name"`
	Transform  []float64      `json:"transform"`
	Properties map[string]any `json:"properties,omitempty"`
}

type Asset struct {
	Kind    string `json:"kind"`
	ID      string `json:"id"`
	DataB64 string `json:"data_b64,omitempty"`
}

func EncodeATPF(doc *ATDocument, binaryTail []byte) ([]byte, error) {
	if doc == nil {
		return nil, errors.New("ATPF document is nil")
	}
	j, err := json.Marshal(doc)
	if err != nil {
		return nil, err
	}
	if len(j) > MaxATPFBytes-12-len(binaryTail) {
		return nil, errors.New("ATPF document exceeds size limit")
	}
	var buf bytes.Buffer
	buf.Grow(12 + len(j) + len(binaryTail))
	buf.WriteString(MagicATPF)
	if err := binary.Write(&buf, binary.LittleEndian, uint32(FormatVer)); err != nil {
		return nil, err
	}
	if err := binary.Write(&buf, binary.LittleEndian, uint32(len(j))); err != nil {
		return nil, err
	}
	buf.Write(j)
	buf.Write(binaryTail)
	return buf.Bytes(), nil
}

func DecodeATPF(raw []byte) (*ATDocument, []byte, error) {
	if len(raw) < 12 || len(raw) > MaxATPFBytes || string(raw[:4]) != MagicATPF {
		return nil, nil, errors.New("not a valid ATPF file or file exceeds size limit")
	}
	ver := binary.LittleEndian.Uint32(raw[4:8])
	if ver != FormatVer {
		return nil, nil, fmt.Errorf("unsupported ATPF version %d", ver)
	}
	jlen := uint64(binary.LittleEndian.Uint32(raw[8:12]))
	if jlen > uint64(len(raw)-12) {
		return nil, nil, errors.New("truncated ATPF header")
	}
	var doc ATDocument
	if err := json.Unmarshal(raw[12:12+int(jlen)], &doc); err != nil {
		return nil, nil, fmt.Errorf("invalid ATPF payload: %w", err)
	}
	return &doc, raw[12+int(jlen):], nil
}

func ValidateATPF(raw []byte) error {
	if len(raw) > MaxATPFBytes {
		return errors.New("ATPF exceeds 200 MiB limit")
	}
	doc, _, err := DecodeATPF(raw)
	if err != nil {
		return err
	}
	if strings.TrimSpace(doc.Name) == "" || len(doc.Name) > 128 {
		return errors.New("ATPF document name must contain 1-128 characters")
	}
	if len(doc.EngineVersion) > 128 {
		return errors.New("ATPF engine_version exceeds 128 characters")
	}
	if len(doc.Instances) > 100_000 {
		return errors.New("ATPF contains too many instances (maximum 100000)")
	}
	if len(doc.Assets) > 10_000 {
		return errors.New("ATPF contains too many assets (maximum 10000)")
	}
	for i, inst := range doc.Instances {
		if strings.TrimSpace(inst.Class) == "" || len(inst.Class) > 128 || strings.TrimSpace(inst.Name) == "" || len(inst.Name) > 128 {
			return fmt.Errorf("ATPF instance %d must have a class and name of 1-128 characters", i)
		}
		if len(inst.Transform) != 16 {
			return fmt.Errorf("ATPF instance %d transform must contain exactly 16 numbers", i)
		}
		for _, value := range inst.Transform {
			if math.IsNaN(value) || math.IsInf(value, 0) {
				return fmt.Errorf("ATPF instance %d transform contains a non-finite number", i)
			}
		}
	}
	return nil
}

func EncodeATPM(doc *ATDocument) ([]byte, error) {
	if doc == nil {
		return nil, errors.New("ATPM document is nil")
	}
	j, err := json.Marshal(doc)
	if err != nil {
		return nil, err
	}
	if len(j) > MaxAssetBytes-12 {
		return nil, errors.New("ATPM document exceeds size limit")
	}
	var buf bytes.Buffer
	buf.Grow(12 + len(j))
	buf.WriteString(MagicATPM)
	if err := binary.Write(&buf, binary.LittleEndian, uint32(FormatVer)); err != nil {
		return nil, err
	}
	if err := binary.Write(&buf, binary.LittleEndian, uint32(len(j))); err != nil {
		return nil, err
	}
	buf.Write(j)
	return buf.Bytes(), nil
}

func DecodeATPM(raw []byte) (*ATDocument, error) {
	if len(raw) < 12 || len(raw) > MaxAssetBytes || string(raw[:4]) != MagicATPM {
		return nil, errors.New("not a valid ATPM file or file exceeds size limit")
	}
	ver := binary.LittleEndian.Uint32(raw[4:8])
	if ver != FormatVer {
		return nil, fmt.Errorf("unsupported ATPM version %d", ver)
	}
	jlen := uint64(binary.LittleEndian.Uint32(raw[8:12]))
	if jlen != uint64(len(raw)-12) {
		return nil, errors.New("ATPM payload length does not match file size")
	}
	var doc ATDocument
	if err := json.Unmarshal(raw[12:12+int(jlen)], &doc); err != nil {
		return nil, fmt.Errorf("invalid ATPM payload: %w", err)
	}
	return &doc, nil
}

type atxmRoot struct {
	XMLName xml.Name `xml:"altoria"`
	Format  string   `xml:"format,attr"`
	Version int      `xml:"version,attr"`
	JSON    string   `xml:"payload"`
}

func EncodeATXM(doc *ATDocument) ([]byte, error) {
	if doc == nil {
		return nil, errors.New("ATXM document is nil")
	}
	j, err := json.Marshal(doc)
	if err != nil {
		return nil, err
	}
	if len(j) > MaxAssetBytes {
		return nil, errors.New("ATXM document exceeds size limit")
	}
	root := atxmRoot{Format: "atxm", Version: FormatVer, JSON: base64.StdEncoding.EncodeToString(j)}
	out, err := xml.MarshalIndent(root, "", "  ")
	if err != nil {
		return nil, err
	}
	return append([]byte(xml.Header), out...), nil
}

func DecodeATXM(raw []byte) (*ATDocument, error) {
	if len(raw) == 0 || len(raw) > MaxAssetBytes {
		return nil, errors.New("ATXM is empty or exceeds size limit")
	}
	var root atxmRoot
	if err := xml.Unmarshal(raw, &root); err != nil {
		return nil, err
	}
	if root.Format != "atxm" {
		return nil, errors.New("not an ATXM file")
	}
	if root.Version != FormatVer {
		return nil, fmt.Errorf("unsupported ATXM version %d", root.Version)
	}
	if len(root.JSON) > base64.StdEncoding.EncodedLen(MaxAssetBytes) {
		return nil, errors.New("ATXM payload exceeds size limit")
	}
	j, err := base64.StdEncoding.DecodeString(root.JSON)
	if err != nil {
		return nil, err
	}
	var doc ATDocument
	if err := json.Unmarshal(j, &doc); err != nil {
		return nil, err
	}
	return &doc, nil
}

func ValidateAsset(kind, b64 string) ([]byte, error) {
	if b64 == "" {
		return nil, errors.New("asset_data_b64 is required")
	}
	if base64.StdEncoding.DecodedLen(len(b64)) > MaxAssetBytes {
		return nil, errors.New("asset exceeds 50 MiB limit")
	}
	raw, err := base64.StdEncoding.DecodeString(b64)
	if err != nil {
		return nil, errors.New("asset_data_b64 must be base64")
	}
	if len(raw) == 0 || len(raw) > MaxAssetBytes {
		return nil, errors.New("asset is empty or exceeds 50 MiB limit")
	}
	switch kind {
	case "model", "mesh", "atpm":
		if _, err := DecodeATPM(raw); err != nil {
			return nil, err
		}
	case "xml", "atxm":
		if _, err := DecodeATXM(raw); err != nil {
			return nil, err
		}
	case "game", "atpf":
		if err := ValidateATPF(raw); err != nil {
			return nil, err
		}
	default:
		// Non-engine catalog assets (including avatar assets) are stored as
		// bounded opaque payloads. The asset_type remains explicit so clients
		// can choose the appropriate loader; engine formats stay strictly parsed.
		if !isOpaqueCatalogAssetType(kind) {
			return nil, errors.New("unknown asset_type")
		}
	}
	return raw, nil
}

func isOpaqueCatalogAssetType(kind string) bool {
	switch strings.ToLower(strings.TrimSpace(kind)) {
	case "decal", "plugin", "animation", "audio", "meshpart", "dynamichead",
		"video", "bundle", "accessories", "classicclothing", "tops", "bottoms", "shoes",
		"place", "badge", "gamepass", "faces", "bodyparts", "hat", "faceaccessory",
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

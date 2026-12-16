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
	MagicATML     = "ATML"
	FormatVer     = 1
	MaxATPFBytes  = 200 << 20
	MaxAssetBytes = 50 << 20
)

type ATDocument struct {
	Name           string         `json:"name"`
	Description    string         `json:"description,omitempty"`
	PlatformGameID uint64         `json:"platform_game_id,omitempty"`
	EngineVersion  string         `json:"engine_version"`
	World          map[string]any `json:"world,omitempty"`
	Instances      []Instance     `json:"instances"`
	Assets         []Asset        `json:"assets,omitempty"`
}

type Instance struct {
	ID         string         `json:"id,omitempty"`
	ParentID   string         `json:"parent_id,omitempty"`
	Class      string         `json:"class"`
	Name       string         `json:"name"`
	Transform  []float64      `json:"transform"`
	Properties map[string]any `json:"properties,omitempty"`
}

// UnmarshalJSON accepts the legacy class_name spelling while keeping class as
// the canonical field emitted by the platform. This keeps Go and the C++
// Studio/Player readers interoperable with older place/model documents.
func (i *Instance) UnmarshalJSON(data []byte) error {
	type plain Instance
	decoded := &struct {
		ClassName string `json:"class_name"`
		*plain
	}{plain: (*plain)(i)}
	if err := json.Unmarshal(data, decoded); err != nil {
		return err
	}
	if strings.TrimSpace(i.Class) == "" {
		i.Class = decoded.ClassName
	}
	return nil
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
	return validateInstances(doc.Instances, "ATPF")
}

// ValidateATML applies the model-specific size bound and the same DataModel
// structural checks used by places.
func ValidateATPM(raw []byte) error {
	doc, err := DecodeATPM(raw)
	if err != nil {
		return err
	}
	return validateModelDocument(doc, "ATPM")
}

// ValidateATML applies the model-specific size bound and the same DataModel
// structural checks used by places.
func ValidateATML(raw []byte) error {
	doc, err := DecodeATML(raw)
	if err != nil {
		return err
	}
	return validateModelDocument(doc, "ATML")
}

// ValidateATXM validates the XML envelope and the logical document carried by
// its Base64 payload before an asset is accepted by the platform.
func ValidateATXM(raw []byte) error {
	doc, err := DecodeATXM(raw)
	if err != nil {
		return err
	}
	return validateModelDocument(doc, "ATXM")
}

func validateModelDocument(doc *ATDocument, formatName string) error {
	if strings.TrimSpace(doc.Name) == "" || len(doc.Name) > 128 {
		return fmt.Errorf("%s model name must contain 1-128 characters", formatName)
	}
	if len(doc.EngineVersion) > 128 {
		return fmt.Errorf("%s engine_version exceeds 128 characters", formatName)
	}
	if len(doc.Instances) > 100_000 {
		return fmt.Errorf("%s contains too many instances (maximum 100000)", formatName)
	}
	if len(doc.Assets) > 10_000 {
		return fmt.Errorf("%s contains too many assets (maximum 10000)", formatName)
	}
	return validateInstances(doc.Instances, formatName)
}

func validateInstances(instances []Instance, formatName string) error {
	ids := make(map[string]int, len(instances))
	for i, inst := range instances {
		if strings.TrimSpace(inst.Class) == "" || len(inst.Class) > 128 || strings.TrimSpace(inst.Name) == "" || len(inst.Name) > 128 {
			return fmt.Errorf("%s instance %d must have a class and name of 1-128 characters", formatName, i)
		}
		if len(inst.ID) > 128 || len(inst.ParentID) > 128 {
			return fmt.Errorf("%s instance %d has an identifier longer than 128 characters", formatName, i)
		}
		if inst.ID != "" {
			if _, exists := ids[inst.ID]; exists {
				return fmt.Errorf("%s contains duplicate instance id %q", formatName, inst.ID)
			}
			ids[inst.ID] = i
		}
		if len(inst.Transform) != 16 {
			return fmt.Errorf("%s instance %d transform must contain exactly 16 numbers", formatName, i)
		}
		for _, value := range inst.Transform {
			if math.IsNaN(value) || math.IsInf(value, 0) {
				return fmt.Errorf("%s instance %d transform contains a non-finite number", formatName, i)
			}
		}
	}
	for i, inst := range instances {
		if inst.ParentID == "" {
			continue
		}
		if inst.ID == "" {
			return fmt.Errorf("%s instance %d has a parent_id but no id", formatName, i)
		}
		if inst.ParentID == inst.ID {
			return fmt.Errorf("%s instance %d cannot be its own parent", formatName, i)
		}
		if _, exists := ids[inst.ParentID]; !exists {
			return fmt.Errorf("%s instance %d references missing parent %q", formatName, i, inst.ParentID)
		}
	}
	// Detect parent loops iteratively: an uploaded place may be deeply nested,
	// so validation must not recurse on attacker-controlled hierarchy depth.
	state := make([]uint8, len(instances))
	for start := range instances {
		if state[start] == 2 {
			continue
		}
		path := make([]int, 0, 16)
		current := start
		for {
			if state[current] == 1 {
				return fmt.Errorf("%s contains a parent cycle", formatName)
			}
			if state[current] == 2 {
				break
			}
			state[current] = 1
			path = append(path, current)
			parentID := instances[current].ParentID
			if parentID == "" {
				break
			}
			current = ids[parentID]
		}
		for _, index := range path {
			state[index] = 2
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

// EncodeATML stores a model document using the same bounded container layout as
// ATPM, but with a distinct magic value so files are self-identifying.
func EncodeATML(doc *ATDocument) ([]byte, error) {
	if doc == nil {
		return nil, errors.New("ATML document is nil")
	}
	j, err := json.Marshal(doc)
	if err != nil {
		return nil, err
	}
	if len(j) > MaxAssetBytes-12 {
		return nil, errors.New("ATML document exceeds size limit")
	}
	var buf bytes.Buffer
	buf.Grow(12 + len(j))
	buf.WriteString(MagicATML)
	if err := binary.Write(&buf, binary.LittleEndian, uint32(FormatVer)); err != nil {
		return nil, err
	}
	if err := binary.Write(&buf, binary.LittleEndian, uint32(len(j))); err != nil {
		return nil, err
	}
	buf.Write(j)
	return buf.Bytes(), nil
}

func DecodeATML(raw []byte) (*ATDocument, error) {
	if len(raw) < 12 || len(raw) > MaxAssetBytes || string(raw[:4]) != MagicATML {
		return nil, errors.New("not a valid ATML file or file exceeds size limit")
	}
	ver := binary.LittleEndian.Uint32(raw[4:8])
	if ver != FormatVer {
		return nil, fmt.Errorf("unsupported ATML version %d", ver)
	}
	jlen := uint64(binary.LittleEndian.Uint32(raw[8:12]))
	if jlen != uint64(len(raw)-12) {
		return nil, errors.New("ATML payload length does not match file size")
	}
	var doc ATDocument
	if err := json.Unmarshal(raw[12:12+int(jlen)], &doc); err != nil {
		return nil, err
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
	out = append([]byte(xml.Header), out...)
	if len(out) > MaxAssetBytes {
		return nil, errors.New("ATXM encoded document exceeds size limit")
	}
	return out, nil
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
	case "glb":
		if err := ValidateGLB(raw); err != nil {
			return nil, err
		}
	case "model", "mesh", "atpm":
		if err := ValidateATPM(raw); err != nil {
			return nil, err
		}
	case "atml":
		if err := ValidateATML(raw); err != nil {
			return nil, err
		}
	case "xml", "atxm":
		if err := ValidateATXM(raw); err != nil {
			return nil, err
		}
	case "game", "atpf":
		if err := ValidateATPF(raw); err != nil {
			return nil, err
		}
	default:
		if strings.EqualFold(kind, "meshpart") && len(raw) >= 4 && string(raw[:4]) == "glTF" {
			if err := ValidateGLB(raw); err != nil {
				return nil, err
			}
		}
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

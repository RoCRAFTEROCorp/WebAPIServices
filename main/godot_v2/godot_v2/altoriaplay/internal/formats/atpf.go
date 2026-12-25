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
	Name           string           `json:"name"`
	Description    string           `json:"description,omitempty"`
	PlatformGameID uint64           `json:"platform_game_id,omitempty"`
	EngineVersion  string           `json:"engine_version"`
	World          map[string]any   `json:"world,omitempty"`
	Instances      []Instance       `json:"instances"`
	Assets         []Asset          `json:"assets,omitempty"`
	BinaryAssets   []BinaryAssetRef `json:"binary_assets,omitempty"`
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
	Kind     string `json:"kind"`
	ID       string `json:"id"`
	Name     string `json:"name,omitempty"`
	MIMEType string `json:"mime_type,omitempty"`
	Offset   uint64 `json:"offset,omitempty"`
	Length   uint64 `json:"length,omitempty"`
	DataB64  string `json:"data_b64,omitempty"`
}

// BinaryAssetRef mirrors the Studio/Player ATPF binary-tail manifest. Offsets
// are relative to the binary tail that follows the JSON document in ATPF.
type BinaryAssetRef struct {
	ID                    string     `json:"id"`
	Kind                  string     `json:"kind"`
	InstanceID            string     `json:"instance_id"`
	VertexFormat          string     `json:"vertex_format"`
	IndexFormat           string     `json:"index_format"`
	MIMEType              string     `json:"mime_type"`
	OwnerAssetID          string     `json:"owner_asset_id"`
	TextureSlot           string     `json:"texture_slot"`
	AssetRole             string     `json:"asset_role"`
	AttachmentName        string     `json:"attachment_name"`
	AttachmentTranslation [3]float64 `json:"attachment_translation"`
	AttachmentRotation    [4]float64 `json:"attachment_rotation"`
	AttachmentScale       [3]float64 `json:"attachment_scale"`
	BaseColor             [4]float64 `json:"base_color"`
	Emissive              [3]float64 `json:"emissive"`
	Metallic              float64    `json:"metallic"`
	Roughness             float64    `json:"roughness"`
	AlphaCutoff           float64    `json:"alpha_cutoff"`
	NormalScale           float64    `json:"normal_scale"`
	OcclusionStrength     float64    `json:"occlusion_strength"`
	AlphaMode             string     `json:"alpha_mode"`
	DoubleSided           bool       `json:"double_sided"`
	MaterialIndex         uint32     `json:"material_index"`
	VertexOffset          uint64     `json:"vertex_offset"`
	VertexLength          uint64     `json:"vertex_length"`
	IndexOffset           uint64     `json:"index_offset"`
	IndexLength           uint64     `json:"index_length"`
	DataOffset            uint64     `json:"data_offset"`
	DataLength            uint64     `json:"data_length"`
	VertexCount           uint32     `json:"vertex_count"`
	VertexStride          uint32     `json:"vertex_stride"`
	IndexCount            uint32     `json:"index_count"`
}

func (a *BinaryAssetRef) UnmarshalJSON(data []byte) error {
	type plain BinaryAssetRef
	defaults := plain{
		Kind: "mesh", VertexFormat: "P3N3UV2F32", IndexFormat: "U32",
		TextureSlot: "baseColor", AssetRole: "mesh",
		AttachmentRotation: [4]float64{0, 0, 0, 1}, AttachmentScale: [3]float64{1, 1, 1},
		BaseColor: [4]float64{1, 1, 1, 1}, Roughness: 1, AlphaCutoff: 0.5,
		NormalScale: 1, OcclusionStrength: 1, AlphaMode: "OPAQUE", VertexStride: 32,
	}
	if err := json.Unmarshal(data, &defaults); err != nil {
		return err
	}
	*a = BinaryAssetRef(defaults)
	return nil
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
	doc, tail, err := DecodeATPF(raw)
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
	if err := validateInstances(doc.Instances, "ATPF"); err != nil {
		return err
	}
	if err := validateAssetManifest(doc.Assets, tail, "ATPF"); err != nil {
		return err
	}
	return validateBinaryAssets(doc, tail)
}

func validateBinaryAssets(doc *ATDocument, tail []byte) error {
	assets := doc.BinaryAssets
	if len(assets) > 10_000 {
		return errors.New("ATPF contains too many binary asset references (maximum 10000)")
	}
	if len(assets) > 0 && len(tail) == 0 {
		return errors.New("ATPF binary_assets require a binary tail")
	}
	instances := make(map[string]string, len(doc.Instances))
	for _, instance := range doc.Instances {
		if instance.ID != "" {
			instances[instance.ID] = instance.Class
		}
	}
	ids, meshIDs := make(map[string]struct{}, len(assets)), make(map[string]struct{}, len(assets))
	for i, asset := range assets {
		if strings.TrimSpace(asset.ID) == "" || len(asset.ID) > 128 {
			return fmt.Errorf("ATPF binary asset %d has an invalid id", i)
		}
		if _, exists := ids[asset.ID]; exists {
			return fmt.Errorf("ATPF contains duplicate binary asset id %q", asset.ID)
		}
		ids[asset.ID] = struct{}{}
		if len(asset.AssetRole) > 64 || len(asset.AttachmentName) > 128 {
			return fmt.Errorf("ATPF binary asset %q role or attachment name is too long", asset.ID)
		}
		for _, v := range append(append(append([]float64{}, asset.AttachmentTranslation[:]...), asset.AttachmentRotation[:]...), asset.AttachmentScale[:]...) {
			if math.IsNaN(v) || math.IsInf(v, 0) {
				return fmt.Errorf("ATPF binary asset %q has non-finite attachment data", asset.ID)
			}
		}
		for _, v := range asset.BaseColor {
			if math.IsNaN(v) || math.IsInf(v, 0) || v < 0 || v > 1 {
				return fmt.Errorf("ATPF binary asset %q base_color must use normalized finite channels", asset.ID)
			}
		}
		for _, v := range asset.Emissive {
			if math.IsNaN(v) || math.IsInf(v, 0) || v < 0 || v > 1 {
				return fmt.Errorf("ATPF binary asset %q emissive values must be normalized", asset.ID)
			}
		}
		if !finiteRange(asset.Metallic, 0, 1) || !finiteRange(asset.Roughness, 0.04, 1) || !finiteRange(asset.AlphaCutoff, 0, 1) || !finiteRange(asset.NormalScale, 0, 8) || !finiteRange(asset.OcclusionStrength, 0, 1) || (asset.AlphaMode != "OPAQUE" && asset.AlphaMode != "MASK" && asset.AlphaMode != "BLEND") {
			return fmt.Errorf("ATPF binary asset %q has invalid PBR material settings", asset.ID)
		}
		switch asset.Kind {
		case "mesh":
			expectedStride := uint32(0)
			switch asset.VertexFormat {
			case "P3F32":
				expectedStride = 12
			case "P3N3F32":
				expectedStride = 24
			case "P3N3UV2F32":
				expectedStride = 32
			case "P3UV2F32":
				expectedStride = 20
			case "P3C4F32":
				expectedStride = 28
			case "P3N3C4F32":
				expectedStride = 40
			case "P3UV2C4F32":
				expectedStride = 36
			case "P3N3UV2C4F32":
				expectedStride = 48
			}
			indexSize := uint64(0)
			if asset.IndexFormat == "U16" {
				indexSize = 2
			} else if asset.IndexFormat == "U32" {
				indexSize = 4
			}
			if expectedStride == 0 || asset.VertexStride != expectedStride || asset.VertexCount == 0 || asset.IndexCount == 0 || indexSize == 0 || asset.MaterialIndex > 1024 {
				return fmt.Errorf("ATPF mesh %q has unsupported vertex/index formats or counts", asset.ID)
			}
			expectedVertexLength := uint64(asset.VertexCount) * uint64(asset.VertexStride)
			expectedIndexLength := uint64(asset.IndexCount) * indexSize
			if expectedVertexLength != asset.VertexLength || expectedIndexLength != asset.IndexLength || !rangeWithin(asset.VertexOffset, asset.VertexLength, uint64(len(tail))) || !rangeWithin(asset.IndexOffset, asset.IndexLength, uint64(len(tail))) || asset.InstanceID == "" {
				return fmt.Errorf("ATPF mesh %q has invalid binary ranges or instance_id", asset.ID)
			}
			if instances[asset.InstanceID] != "MeshPart" {
				return fmt.Errorf("ATPF mesh %q must reference an existing MeshPart instance", asset.ID)
			}
			if asset.IndexCount%3 != 0 {
				return fmt.Errorf("ATPF mesh %q index_count must describe complete triangles", asset.ID)
			}
			for index := uint32(0); index < asset.IndexCount; index++ {
				off := asset.IndexOffset + uint64(index)*indexSize
				var vertex uint32
				if indexSize == 2 {
					vertex = uint32(binary.LittleEndian.Uint16(tail[off : off+2]))
				} else {
					vertex = binary.LittleEndian.Uint32(tail[off : off+4])
				}
				if vertex >= asset.VertexCount {
					return fmt.Errorf("ATPF mesh %q index references a vertex outside its range", asset.ID)
				}
			}
			componentCount := uint32(asset.VertexStride / 4)
			for component := uint64(0); component < uint64(asset.VertexCount)*uint64(componentCount); component++ {
				off := asset.VertexOffset + component*4
				value := math.Float32frombits(binary.LittleEndian.Uint32(tail[off : off+4]))
				if math.IsNaN(float64(value)) || math.IsInf(float64(value), 0) || math.Abs(float64(value)) > 1e7 {
					return fmt.Errorf("ATPF mesh %q contains a non-finite or out-of-range vertex component", asset.ID)
				}
			}
			meshIDs[asset.ID] = struct{}{}
		case "texture":
			if asset.OwnerAssetID == "" || (asset.TextureSlot != "baseColor" && asset.TextureSlot != "metallicRoughness" && asset.TextureSlot != "normal" && asset.TextureSlot != "occlusion" && asset.TextureSlot != "emissive") || asset.DataLength == 0 || !rangeWithin(asset.DataOffset, asset.DataLength, uint64(len(tail))) || asset.MaterialIndex > 1024 || (asset.MIMEType != "image/png" && asset.MIMEType != "image/jpeg" && asset.MIMEType != "image/webp") {
				return fmt.Errorf("ATPF texture %q has invalid MIME type, slot, owner, or binary range", asset.ID)
			}
			texture := tail[asset.DataOffset : asset.DataOffset+asset.DataLength]
			validImage := false
			switch asset.MIMEType {
			case "image/png":
				validImage = len(texture) >= 8 && bytes.Equal(texture[:8], []byte{137, 80, 78, 71, 13, 10, 26, 10})
			case "image/jpeg":
				validImage = len(texture) >= 3 && texture[0] == 0xff && texture[1] == 0xd8 && texture[2] == 0xff
			case "image/webp":
				validImage = len(texture) >= 12 && string(texture[:4]) == "RIFF" && string(texture[8:12]) == "WEBP"
			}
			if !validImage {
				return fmt.Errorf("ATPF texture %q bytes do not match its declared MIME type", asset.ID)
			}
		default:
			return fmt.Errorf("ATPF binary asset %q has unsupported kind %q", asset.ID, asset.Kind)
		}
	}
	for _, asset := range assets {
		if asset.Kind == "texture" {
			if _, ok := meshIDs[asset.OwnerAssetID]; !ok {
				return fmt.Errorf("ATPF texture %q owner_asset_id must reference a mesh", asset.ID)
			}
		}
	}
	return nil
}

func finiteRange(value, min, max float64) bool {
	return !math.IsNaN(value) && !math.IsInf(value, 0) && value >= min && value <= max
}
func rangeWithin(offset, length, total uint64) bool { return offset <= total && length <= total-offset }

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
	if err := validateInstances(doc.Instances, formatName); err != nil {
		return err
	}
	if err := validateAssetManifest(doc.Assets, nil, formatName); err != nil {
		return err
	}
	if err := validateBinaryAssets(doc, nil); err != nil {
		return err
	}
	if err := validateEmbeddedMeshAssets(doc.Assets, formatName); err != nil {
		return err
	}
	return validateEmbeddedMeshReferences(doc.Instances, doc.Assets, formatName)
}

// validateEmbeddedMeshReferences ensures mesh_asset_ids in the scene graph
// resolve to an actual embedded mesh asset. Without this cross-reference check
// a model could pass API validation and then fail during Godot scene building.
func validateEmbeddedMeshReferences(instances []Instance, assets []Asset, formatName string) error {
	meshIDs := make(map[string]struct{}, len(assets))
	for _, asset := range assets {
		if strings.EqualFold(asset.Kind, "mesh") && strings.TrimSpace(asset.ID) != "" {
			meshIDs[asset.ID] = struct{}{}
		}
	}
	for _, instance := range instances {
		if len(instance.Properties) == 0 {
			continue
		}
		var references []string
		if raw, ok := instance.Properties["mesh_asset_ids"]; ok {
			switch values := raw.(type) {
			case []any:
				for _, value := range values {
					if id, ok := value.(string); ok && strings.TrimSpace(id) != "" {
						references = append(references, id)
					}
				}
			case []string:
				references = append(references, values...)
			case string:
				if strings.TrimSpace(values) != "" {
					references = append(references, values)
				}
			}
		}
		for _, key := range []string{"mesh_asset_id", "asset_id"} {
			if id, ok := instance.Properties[key].(string); ok && strings.TrimSpace(id) != "" {
				references = append(references, id)
			}
		}
		for _, id := range references {
			if _, ok := meshIDs[id]; !ok {
				return fmt.Errorf("%s instance %q references missing mesh asset %q", formatName, instance.Name, id)
			}
		}
	}
	return nil
}

type atmsTextureRef struct {
	MIMEType string `json:"mime_type"`
	Offset   uint64 `json:"offset"`
	Length   uint64 `json:"length"`
}

type atmsMaterial struct {
	BaseColor   []float64 `json:"base_color"`
	Emissive    []float64 `json:"emissive"`
	Metallic    float64   `json:"metallic"`
	Roughness   float64   `json:"roughness"`
	NormalScale float64   `json:"normal_scale"`
	AlphaCutoff float64   `json:"alpha_cutoff"`
	AlphaMode   string    `json:"alpha_mode"`
}

type atmsMetadata struct {
	Format       string                    `json:"format"`
	Version      uint32                    `json:"version"`
	VertexFormat string                    `json:"vertex_format"`
	VertexStride uint32                    `json:"vertex_stride"`
	VertexCount  uint32                    `json:"vertex_count"`
	Material     atmsMaterial              `json:"material"`
	Textures     map[string]atmsTextureRef `json:"textures"`
}

// validateEmbeddedMeshAssets validates the ATMS v1 payload emitted by the Godot
// Studio model exporter. This prevents a model from being accepted by the API
// when its embedded mesh can never be reconstructed by the Player importer.
func validateEmbeddedMeshAssets(assets []Asset, formatName string) error {
	for _, asset := range assets {
		if !strings.EqualFold(asset.Kind, "mesh") || asset.MIMEType != "application/vnd.altoria.mesh" {
			continue
		}
		if asset.DataB64 == "" {
			return fmt.Errorf("%s embedded mesh %q is missing data_b64", formatName, asset.ID)
		}
		data, err := base64.StdEncoding.DecodeString(asset.DataB64)
		if err != nil {
			return fmt.Errorf("%s embedded mesh %q contains invalid Base64", formatName, asset.ID)
		}
		if err := validateATMS(data); err != nil {
			return fmt.Errorf("%s embedded mesh %q: %w", formatName, asset.ID, err)
		}
	}
	return nil
}

func validateATMS(raw []byte) error {
	const headerSize = 12
	if len(raw) < headerSize || len(raw) > MaxAssetBytes || string(raw[:4]) != "ATMS" {
		return errors.New("invalid ATMS signature or size")
	}
	if binary.LittleEndian.Uint32(raw[4:8]) != 1 {
		return errors.New("unsupported ATMS version")
	}
	metadataLength := uint64(binary.LittleEndian.Uint32(raw[8:12]))
	if metadataLength < 2 || metadataLength > uint64(len(raw)-headerSize) {
		return errors.New("invalid ATMS metadata length")
	}
	var metadata atmsMetadata
	if err := json.Unmarshal(raw[headerSize:headerSize+int(metadataLength)], &metadata); err != nil {
		return fmt.Errorf("invalid ATMS metadata: %w", err)
	}
	if metadata.Format != "ATMS" || metadata.Version != 1 {
		return errors.New("ATMS metadata format/version mismatch")
	}
	expectedStride := uint32(0)
	switch metadata.VertexFormat {
	case "P3F32":
		expectedStride = 12
	case "P3N3F32":
		expectedStride = 24
	case "P3UV2F32":
		expectedStride = 20
	case "P3N3UV2F32":
		expectedStride = 32
	case "P3C4F32":
		expectedStride = 28
	case "P3N3C4F32":
		expectedStride = 40
	case "P3UV2C4F32":
		expectedStride = 36
	case "P3N3UV2C4F32":
		expectedStride = 48
	}
	if expectedStride == 0 || metadata.VertexStride != expectedStride || metadata.VertexCount < 3 || metadata.VertexCount > 6_000_000 || metadata.VertexCount%3 != 0 {
		return errors.New("unsupported ATMS vertex layout or count")
	}
	tailStart := uint64(headerSize) + metadataLength
	vertexLength := uint64(metadata.VertexCount) * uint64(metadata.VertexStride)
	if !rangeWithin(0, vertexLength, uint64(len(raw))-tailStart) {
		return errors.New("ATMS vertex buffer is truncated")
	}
	tail := raw[tailStart:]
	componentCount := uint32(metadata.VertexStride / 4)
	for component := uint64(0); component < uint64(metadata.VertexCount)*uint64(componentCount); component++ {
		offset := component * 4
		value := math.Float32frombits(binary.LittleEndian.Uint32(tail[offset : offset+4]))
		if math.IsNaN(float64(value)) || math.IsInf(float64(value), 0) || math.Abs(float64(value)) > 1e7 {
			return errors.New("ATMS contains a non-finite or out-of-range vertex component")
		}
	}
	if len(metadata.Material.BaseColor) != 4 || len(metadata.Material.Emissive) != 3 {
		return errors.New("ATMS material is missing base_color or emissive channels")
	}
	for _, channel := range append(append([]float64{}, metadata.Material.BaseColor...), metadata.Material.Emissive...) {
		if !finiteRange(channel, 0, 1) {
			return errors.New("ATMS material channels must be finite and normalized")
		}
	}
	if !finiteRange(metadata.Material.Metallic, 0, 1) || !finiteRange(metadata.Material.Roughness, 0.04, 1) || !finiteRange(metadata.Material.NormalScale, 0, 8) || !finiteRange(metadata.Material.AlphaCutoff, 0, 1) || (metadata.Material.AlphaMode != "OPAQUE" && metadata.Material.AlphaMode != "MASK" && metadata.Material.AlphaMode != "BLEND") {
		return errors.New("ATMS material has invalid PBR parameters")
	}
	if len(metadata.Textures) > 5 {
		return errors.New("ATMS contains too many texture slots")
	}
	for slot, texture := range metadata.Textures {
		if slot != "baseColor" && slot != "metallicRoughness" && slot != "normal" && slot != "emissive" && slot != "occlusion" {
			return fmt.Errorf("ATMS contains unsupported texture slot %q", slot)
		}
		if texture.Length == 0 || !rangeWithin(texture.Offset, texture.Length, uint64(len(tail))) {
			return fmt.Errorf("ATMS texture %q has an invalid binary range", slot)
		}
		image := tail[texture.Offset : texture.Offset+texture.Length]
		valid := false
		switch texture.MIMEType {
		case "image/png":
			valid = len(image) >= 8 && bytes.Equal(image[:8], []byte{137, 80, 78, 71, 13, 10, 26, 10})
		case "image/jpeg":
			valid = len(image) >= 3 && image[0] == 0xff && image[1] == 0xd8 && image[2] == 0xff
		case "image/webp":
			valid = len(image) >= 12 && string(image[:4]) == "RIFF" && string(image[8:12]) == "WEBP"
		}
		if !valid {
			return fmt.Errorf("ATMS texture %q has unsupported MIME or invalid image data", slot)
		}
	}
	return nil
}

func validateAssetManifest(assets []Asset, binaryTail []byte, formatName string) error {
	seen := make(map[string]struct{}, len(assets))
	for i, asset := range assets {
		if strings.TrimSpace(asset.Kind) == "" || len(asset.Kind) > 64 || strings.TrimSpace(asset.ID) == "" || len(asset.ID) > 256 {
			return fmt.Errorf("%s asset %d must have a kind and id", formatName, i)
		}
		key := asset.Kind + "\x00" + asset.ID
		if _, exists := seen[key]; exists {
			return fmt.Errorf("%s contains duplicate asset %q", formatName, asset.ID)
		}
		seen[key] = struct{}{}
		if asset.DataB64 != "" {
			if len(asset.DataB64) > base64.StdEncoding.EncodedLen(MaxAssetBytes) {
				return fmt.Errorf("%s asset %q exceeds the inline data limit", formatName, asset.ID)
			}
			decoded, err := base64.StdEncoding.DecodeString(asset.DataB64)
			if err != nil || len(decoded) > MaxAssetBytes {
				return fmt.Errorf("%s asset %q has invalid inline base64 data", formatName, asset.ID)
			}
		}
		if asset.Length > 0 || asset.Offset > 0 {
			if asset.Length == 0 || asset.Offset > uint64(len(binaryTail)) || asset.Length > uint64(len(binaryTail))-asset.Offset {
				return fmt.Errorf("%s asset %q references bytes outside the binary payload", formatName, asset.ID)
			}
		}
	}
	return nil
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
		// The canonical format uses a 4x4 matrix. Older/compact documents may
		// omit it; importers initialize omitted transforms to identity.
		if len(inst.Transform) != 0 && len(inst.Transform) != 16 {
			return fmt.Errorf("%s instance %d transform must contain exactly 16 numbers when provided", formatName, i)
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
	if strings.TrimSpace(root.JSON) == "" {
		return nil, errors.New("ATXM payload is missing")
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

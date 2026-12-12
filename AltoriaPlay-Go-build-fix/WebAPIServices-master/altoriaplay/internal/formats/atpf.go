package formats

import (
	"bytes"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"encoding/xml"
	"errors"
	"fmt"
)

const (
	MagicATPF = "ATPF"
	MagicATPM = "ATPM"
	FormatVer = 1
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
	j, err := json.Marshal(doc)
	if err != nil {
		return nil, err
	}
	var buf bytes.Buffer
	buf.WriteString(MagicATPF)
	_ = binary.Write(&buf, binary.LittleEndian, uint32(FormatVer))
	_ = binary.Write(&buf, binary.LittleEndian, uint32(len(j)))
	buf.Write(j)
	buf.Write(binaryTail)
	return buf.Bytes(), nil
}

func DecodeATPF(raw []byte) (*ATDocument, []byte, error) {
	if len(raw) < 12 || string(raw[:4]) != MagicATPF {
		return nil, nil, errors.New("not an ATPF file")
	}
	ver := binary.LittleEndian.Uint32(raw[4:8])
	if ver != FormatVer {
		return nil, nil, fmt.Errorf("unsupported ATPF version %d", ver)
	}
	jlen := binary.LittleEndian.Uint32(raw[8:12])
	if int(12+jlen) > len(raw) {
		return nil, nil, errors.New("truncated ATPF header")
	}
	var doc ATDocument
	if err := json.Unmarshal(raw[12:12+jlen], &doc); err != nil {
		return nil, nil, err
	}
	return &doc, raw[12+jlen:], nil
}

func ValidateATPF(raw []byte) error {
	if _, _, err := DecodeATPF(raw); err != nil {
		return err
	}
	if len(raw) > 200<<20 {
		return errors.New("ATPF exceeds 200 MiB limit")
	}
	return nil
}

func EncodeATPM(doc *ATDocument) ([]byte, error) {
	j, err := json.Marshal(doc)
	if err != nil {
		return nil, err
	}
	var buf bytes.Buffer
	buf.WriteString(MagicATPM)
	_ = binary.Write(&buf, binary.LittleEndian, uint32(FormatVer))
	_ = binary.Write(&buf, binary.LittleEndian, uint32(len(j)))
	buf.Write(j)
	return buf.Bytes(), nil
}

func DecodeATPM(raw []byte) (*ATDocument, error) {
	if len(raw) < 12 || string(raw[:4]) != MagicATPM {
		return nil, errors.New("not an ATPM file")
	}
	jlen := binary.LittleEndian.Uint32(raw[8:12])
	if int(12+jlen) > len(raw) {
		return nil, errors.New("truncated ATPM")
	}
	var doc ATDocument
	if err := json.Unmarshal(raw[12:12+jlen], &doc); err != nil {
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
	j, err := json.Marshal(doc)
	if err != nil {
		return nil, err
	}
	root := atxmRoot{Format: "atxm", Version: FormatVer, JSON: base64.StdEncoding.EncodeToString(j)}
	out, err := xml.MarshalIndent(root, "", "  ")
	if err != nil {
		return nil, err
	}
	return append([]byte(xml.Header), out...), nil
}

func DecodeATXM(raw []byte) (*ATDocument, error) {
	var root atxmRoot
	if err := xml.Unmarshal(raw, &root); err != nil {
		return nil, err
	}
	if root.Format != "atxm" {
		return nil, errors.New("not an ATXM file")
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
		return nil, nil
	}
	raw, err := base64.StdEncoding.DecodeString(b64)
	if err != nil {
		return nil, errors.New("asset_data_b64 must be base64")
	}
	switch kind {
	case "model", "mesh":
		if _, err := DecodeATPM(raw); err != nil {
			return nil, err
		}
	case "xml":
		if _, err := DecodeATXM(raw); err != nil {
			return nil, err
		}
	case "game":
		if err := ValidateATPF(raw); err != nil {
			return nil, err
		}
	default:
		return nil, errors.New("unknown asset_type")
	}
	return raw, nil
}

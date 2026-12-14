package formats

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
)

const glbMagic uint32 = 0x46546c67
const glbJSONChunk uint32 = 0x4e4f534a
const glbBINChunk uint32 = 0x004e4942

// ValidateGLB checks the GLB 2.0 container, its JSON document and embedded
// buffer bounds before the platform persists the uploaded bytes. It is a
// structural validator; detailed accessor/mesh validation remains the job of
// the Studio importer.
func ValidateGLB(raw []byte) error {
	if len(raw) < 20 || len(raw) > MaxAssetBytes {
		return errors.New("GLB is truncated or exceeds the asset size limit")
	}
	if binary.LittleEndian.Uint32(raw[0:4]) != glbMagic {
		return errors.New("GLB magic header is invalid")
	}
	if binary.LittleEndian.Uint32(raw[4:8]) != 2 {
		return errors.New("only GLB version 2 is supported")
	}
	if uint64(binary.LittleEndian.Uint32(raw[8:12])) != uint64(len(raw)) {
		return errors.New("GLB declared length does not match uploaded bytes")
	}

	var jsonChunk []byte
	var binLength uint64
	seenJSON, seenBIN := false, false
	for offset := 12; offset < len(raw); {
		if len(raw)-offset < 8 {
			return errors.New("GLB chunk header is truncated")
		}
		chunkLength := uint64(binary.LittleEndian.Uint32(raw[offset : offset+4]))
		chunkType := binary.LittleEndian.Uint32(raw[offset+4 : offset+8])
		offset += 8
		if chunkLength%4 != 0 || chunkLength > uint64(len(raw)-offset) {
			return errors.New("GLB chunk length or alignment is invalid")
		}
		chunk := raw[offset : offset+int(chunkLength)]
		switch chunkType {
		case glbJSONChunk:
			if seenJSON || offset != 20 {
				return errors.New("GLB must contain one leading JSON chunk")
			}
			jsonChunk = chunk
			seenJSON = true
		case glbBINChunk:
			if !seenJSON || seenBIN {
				return errors.New("GLB BIN chunk is duplicated or precedes JSON")
			}
			binLength = chunkLength
			seenBIN = true
		}
		offset += int(chunkLength)
	}
	if !seenJSON {
		return errors.New("GLB JSON chunk is missing")
	}
	jsonChunk = bytes.TrimRight(jsonChunk, " \t\r\n\x00")
	var document struct {
		Asset struct {
			Version string `json:"version"`
		} `json:"asset"`
		Buffers []struct {
			ByteLength uint64  `json:"byteLength"`
			URI        *string `json:"uri"`
		} `json:"buffers"`
	}
	if err := json.Unmarshal(jsonChunk, &document); err != nil {
		return fmt.Errorf("GLB JSON chunk is invalid: %w", err)
	}
	if document.Asset.Version != "2.0" {
		return errors.New("GLB asset.version must be 2.0")
	}
	if len(document.Buffers) > 1 {
		return errors.New("GLB must use a single embedded binary buffer")
	}
	if len(document.Buffers) == 1 {
		if document.Buffers[0].URI != nil {
			return errors.New("GLB buffer must be embedded, not referenced by URI")
		}
		if document.Buffers[0].ByteLength > binLength {
			return errors.New("GLB binary chunk is shorter than buffers[0].byteLength")
		}
	}
	return nil
}

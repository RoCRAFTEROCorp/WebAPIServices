#include "core/datamodel/datamodel.hpp"
#include "formats/atpf.hpp"

#include <filesystem>
#include <fstream>
#include <cstdint>
#include <cstring>
#include <array>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

static bool check_roundtrip(const fs::path& path,
                            bool (*writer)(const std::string&, const altoria::ATDocument&, std::string&),
                            bool (*reader)(const std::string&, altoria::ATDocument&, std::string&),
                            const altoria::ATDocument& source) {
    std::string error;
    if (!writer(path.string(), source, error)) {
        std::cerr << "write failed for " << path << ": " << error << '\n';
        return false;
    }
    altoria::ATDocument decoded;
    if (!reader(path.string(), decoded, error)) {
        std::cerr << "read failed for " << path << ": " << error << '\n';
        return false;
    }
    if (decoded.name != source.name || decoded.description != source.description ||
        decoded.platform_game_id != source.platform_game_id ||
        decoded.instances.size() != source.instances.size()) {
        std::cerr << "document metadata/instance count mismatch for " << path << '\n';
        return false;
    }
    for (std::size_t i = 0; i < source.instances.size(); ++i) {
        const auto& a = source.instances[i];
        const auto& b = decoded.instances[i];
        if (a.id != b.id || a.parent_id != b.parent_id || a.class_name != b.class_name || a.name != b.name) {
            std::cerr << "instance identity mismatch for " << path << '\n';
            return false;
        }
    }
    return true;
}


static bool write_raw_atpf(const fs::path& path, const std::string& json) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write("ATPF", 4);
    const uint32_t version = 1;
    const uint32_t size = static_cast<uint32_t>(json.size());
    for (uint32_t value : {version, size}) {
        char bytes[4] = {static_cast<char>(value & 0xff), static_cast<char>((value >> 8) & 0xff),
                         static_cast<char>((value >> 16) & 0xff), static_cast<char>((value >> 24) & 0xff)};
        out.write(bytes, 4);
    }
    out.write(json.data(), static_cast<std::streamsize>(json.size()));
    return static_cast<bool>(out);
}

static bool expect_atpf_rejected(const fs::path& path, const std::string& json) {
    if (!write_raw_atpf(path, json)) return false;
    altoria::ATDocument decoded;
    std::string error;
    return !altoria::read_atpf(path.string(), decoded, error) && !error.empty();
}

int main() {
    using namespace altoria;
    const fs::path dir = fs::temp_directory_path() / "altoria-studio-format-tests";
    fs::create_directories(dir);
    ATDocument document = make_default_document("Round Trip Place");
    document.description = "Format round-trip test";
    document.platform_game_id = 123456;

    Instance part;
    part.id = generate_instance_id();
    part.class_name = "Part";
    part.name = "TestPart";
    part.properties["size"] = "4, 1, 2";
    const Instance* workspace = find_service(document, "Workspace");
    if (!workspace) return 2;
    std::string error;
    if (!add_instance(document, part, workspace->id, error)) {
        std::cerr << "add_instance failed: " << error << '\n';
        return 2;
    }

    bool ok = true;
    ok &= check_roundtrip(dir / "roundtrip.atpf", write_atpf, read_atpf, document);
    ok &= check_roundtrip(dir / "roundtrip.atml", write_atml, read_atml, document);
    ok &= check_roundtrip(dir / "roundtrip.atpm", write_atpm, read_atpm, document);
    ok &= check_roundtrip(dir / "roundtrip.atxm", write_atxm, read_atxm, document);

    // Strict JSON parsing: duplicate keys, malformed numeric tokens and float
    // overflow must not be silently accepted; valid UTF-16 surrogate pairs decode.
    if (!expect_atpf_rejected(dir / "duplicate-key.atpf",
            "{\"name\":\"a\",\"name\":\"b\",\"engine_version\":\"1\",\"instances\":[]}")) {
        std::cerr << "ATPF parser accepted duplicate JSON object keys\n";
        ok = false;
    }
    if (!expect_atpf_rejected(dir / "bad-number.atpf",
            "{\"name\":\"a\",\"engine_version\":\"1\",\"platform_game_id\":1-2,\"instances\":[]}")) {
        std::cerr << "ATPF parser accepted a malformed JSON number\n";
        ok = false;
    }
    if (!expect_atpf_rejected(dir / "float-overflow.atpf",
            "{\"name\":\"a\",\"engine_version\":\"1\",\"instances\":[{\"class\":\"Part\",\"name\":\"p\",\"transform\":[1e100,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]}]}")) {
        std::cerr << "ATPF parser accepted a transform outside float range\n";
        ok = false;
    }
    if (!write_raw_atpf(dir / "identity-transform.atpf",
            "{\"name\":\"identity\",\"engine_version\":\"1\",\"instances\":[{\"class\":\"Part\",\"name\":\"DefaultTransform\"}]}")) {
        ok = false;
    } else {
        ATDocument identityDoc;
        std::string identityError;
        if (!read_atpf((dir / "identity-transform.atpf").string(), identityDoc, identityError) ||
            identityDoc.instances.size() != 1 || identityDoc.instances[0].transform[0] != 1.0f ||
            identityDoc.instances[0].transform[15] != 1.0f) {
            std::cerr << "ATPF parser failed to apply the identity transform default: " << identityError << '\n';
            ok = false;
        }
    }

    const std::string unicodeJson = "{\"name\":\"Rocket \\ud83d\\ude80\",\"engine_version\":\"1\",\"instances\":[]}";
    if (!write_raw_atpf(dir / "unicode.atpf", unicodeJson)) {
        ok = false;
    } else {
        ATDocument unicodeDoc;
        std::string unicodeError;
        if (!read_atpf((dir / "unicode.atpf").string(), unicodeDoc, unicodeError) ||
            unicodeDoc.name != std::string("Rocket ") + "\xF0\x9F\x9A\x80") {
            std::cerr << "ATPF parser failed valid UTF-16 surrogate pair decoding: " << unicodeError << '\n';
            ok = false;
        }
    }

    // ATPF self-describing binary-tail manifest: geometry, U16 indices,
    // texture ownership, avatar role and attachment transforms survive a round-trip.
    {
        ATDocument binaryDoc = document;
        Instance meshPart;
        meshPart.id = generate_instance_id();
        meshPart.class_name = "MeshPart";
        meshPart.name = "ManifestMesh";
        const Instance* binaryWorkspace = find_service(binaryDoc, "Workspace");
        if (!binaryWorkspace || !add_instance(binaryDoc, meshPart, binaryWorkspace->id, error)) {
            std::cerr << "could not add binary MeshPart instance: " << error << '\n';
            ok = false;
        } else {
            const auto appendFloat = [&](float value) {
                uint32_t bits = 0;
                std::memcpy(&bits, &value, sizeof(bits));
                for (int shift = 0; shift < 32; shift += 8)
                    binaryDoc.binary_tail.push_back(static_cast<uint8_t>((bits >> shift) & 0xffu));
            };
            const float vertexData[] = {
                -1,0,0, 0,0,1, 0,0,
                 1,0,0, 0,0,1, 1,0,
                 0,1,0, 0,0,1, 0.5f,1
            };
            for (float value : vertexData) appendFloat(value);
            for (uint16_t index : {uint16_t(0), uint16_t(1), uint16_t(2)}) {
                binaryDoc.binary_tail.push_back(static_cast<uint8_t>(index & 0xffu));
                binaryDoc.binary_tail.push_back(static_cast<uint8_t>((index >> 8) & 0xffu));
            }
            // Eight-byte PNG signature is sufficient for container ownership
            // validation; the runtime image decoder validates actual image data.
            const uint8_t pngSignature[] = {0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a};
            const uint64_t textureOffset = binaryDoc.binary_tail.size();
            binaryDoc.binary_tail.insert(binaryDoc.binary_tail.end(), std::begin(pngSignature), std::end(pngSignature));

            BinaryAssetRef meshRef;
            meshRef.id = "mesh-main";
            meshRef.kind = "mesh";
            meshRef.instance_id = binaryDoc.instances.back().id;
            meshRef.vertex_format = "P3N3UV2F32";
            meshRef.index_format = "U16";
            meshRef.vertex_count = 3;
            meshRef.vertex_stride = 32;
            meshRef.vertex_offset = 0;
            meshRef.vertex_length = 96;
            meshRef.index_offset = 96;
            meshRef.index_length = 6;
            meshRef.index_count = 3;
            meshRef.asset_role = "accessory";
            meshRef.attachment_name = "HatAttachment";
            meshRef.attachment_translation[1] = 0.05f;
            meshRef.base_color[0] = 0.25f;
            meshRef.emissive[1] = 0.1f;
            meshRef.metallic = 0.6f;
            meshRef.roughness = 0.35f;
            meshRef.alpha_cutoff = 0.4f;
            meshRef.normal_scale = 0.75f;
            meshRef.occlusion_strength = 0.8f;
            meshRef.alpha_mode = "MASK";
            meshRef.double_sided = true;
            binaryDoc.binary_assets.push_back(meshRef);

            BinaryAssetRef textureRef;
            textureRef.id = "texture-base";
            textureRef.kind = "texture";
            textureRef.owner_asset_id = "mesh-main";
            textureRef.texture_slot = "baseColor";
            textureRef.mime_type = "image/png";
            textureRef.data_offset = textureOffset;
            textureRef.data_length = sizeof(pngSignature);
            binaryDoc.binary_assets.push_back(textureRef);

            const auto manifestPath = dir / "binary-manifest.atpf";
            ATDocument decoded;
            std::string manifestError;
            if (!write_atpf(manifestPath.string(), binaryDoc, manifestError) ||
                !read_atpf(manifestPath.string(), decoded, manifestError) ||
                decoded.binary_assets.size() != 2 || decoded.binary_tail != binaryDoc.binary_tail ||
                decoded.binary_assets.front().attachment_name != "HatAttachment" ||
                decoded.binary_assets.front().asset_role != "accessory" ||
                decoded.binary_assets.front().attachment_translation[1] != 0.05f ||
                decoded.binary_assets.front().base_color[0] != 0.25f ||
                decoded.binary_assets.front().emissive[1] != 0.1f ||
                decoded.binary_assets.front().metallic != 0.6f ||
                decoded.binary_assets.front().roughness != 0.35f ||
                decoded.binary_assets.front().normal_scale != 0.75f ||
                decoded.binary_assets.front().occlusion_strength != 0.8f ||
                decoded.binary_assets.front().alpha_mode != "MASK" ||
                !decoded.binary_assets.front().double_sided ||
                decoded.binary_assets.back().owner_asset_id != "mesh-main") {
                std::cerr << "ATPF binary manifest round-trip failed: " << manifestError << '\n';
                ok = false;
            }

            ATDocument invalidIndices = binaryDoc;
            invalidIndices.binary_tail[100] = 0xff;
            invalidIndices.binary_tail[101] = 0x7f;
            if (write_atpf((dir / "bad-binary-index.atpf").string(), invalidIndices, manifestError)) {
                std::cerr << "ATPF writer accepted a binary index outside the vertex range\n";
                ok = false;
            }

            ATDocument invalidTexture = binaryDoc;
            invalidTexture.binary_assets.back().owner_asset_id = "missing-mesh";
            if (write_atpf((dir / "bad-binary-texture-owner.atpf").string(), invalidTexture, manifestError)) {
                std::cerr << "ATPF writer accepted a texture with a missing mesh owner\n";
                ok = false;
            }
        }
    }

    // In-memory readers are used by the platform downloader and must behave
    // exactly like the file-based parsers.
    {
        std::ifstream input(dir / "roundtrip.atpm", std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        ATDocument decoded;
        std::string memoryError;
        if (!read_atpm_bytes(bytes, decoded, memoryError) || decoded.name != document.name) {
            std::cerr << "ATPM in-memory reader failed: " << memoryError << '\n';
            ok = false;
        }
    }

    // All four in-memory entry points must accept the same bytes as their
    // corresponding file readers; Player downloads should not need temp files.
    {
        struct MemoryReaderCase {
            const char* fileName;
            bool (*reader)(const std::string&, ATDocument&, std::string&);
        };
        const MemoryReaderCase cases[] = {
            {"roundtrip.atpf", read_atpf_bytes},
            {"roundtrip.atpm", read_atpm_bytes},
            {"roundtrip.atml", read_atml_bytes},
            {"roundtrip.atxm", read_atxm_bytes},
        };
        for (const auto& testCase : cases) {
            std::ifstream input(dir / testCase.fileName, std::ios::binary);
            const std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
            ATDocument decoded;
            std::string memoryError;
            if (!input || !testCase.reader(bytes, decoded, memoryError) || decoded.name != document.name) {
                std::cerr << "in-memory reader failed for " << testCase.fileName << ": " << memoryError << '\n';
                ok = false;
            }
        }
    }

    // Updating a string property must not flatten or discard typed data that
    // the editor has not touched (booleans, numbers, arrays and nested objects).
    {
        ATDocument typed = document;
        typed.instances.back().properties_json =
            "{\"enabled\":true,\"mass\":12.5,\"tags\":[\"a\",\"b\"],\"nested\":{\"x\":1},\"name\":\"before\"}";
        typed.instances.back().properties["name"] = "after";
        const auto typedPath = dir / "typed-properties.atpf";
        std::string typedError;
        ATDocument decoded;
        if (!write_atpf(typedPath.string(), typed, typedError) ||
            !read_atpf(typedPath.string(), decoded, typedError) || decoded.instances.empty()) {
            std::cerr << "typed property round-trip failed: " << typedError << '\n';
            ok = false;
        } else {
            const std::string& properties = decoded.instances.back().properties_json;
            if (properties.find("\"enabled\":true") == std::string::npos ||
                properties.find("\"mass\":12.5") == std::string::npos ||
                properties.find("\"tags\":[\"a\",\"b\"]") == std::string::npos ||
                properties.find("\"nested\":{\"x\":1}") == std::string::npos ||
                decoded.instances.back().properties["name"] != "after") {
                std::cerr << "typed JSON properties were not preserved/overlaid correctly\n";
                ok = false;
            }
        }
    }

    // Transform floats are serialized with round-trip precision, not the
    // default six significant digits of an iostream.
    {
        ATDocument precision = document;
        precision.instances.back().transform[12] = 0.123456791f;
        const auto precisionPath = dir / "transform-precision.atpf";
        std::string precisionError;
        ATDocument decoded;
        if (!write_atpf(precisionPath.string(), precision, precisionError) ||
            !read_atpf(precisionPath.string(), decoded, precisionError) || decoded.instances.empty() ||
            decoded.instances.back().transform[12] != precision.instances.back().transform[12]) {
            std::cerr << "transform float precision was not preserved: " << precisionError << '\n';
            ok = false;
        }
    }

    // XML attribute order/quote style and base64 whitespace are legal in XML.
    {
        std::ifstream input(dir / "roundtrip.atxm", std::ios::binary);
        std::string xml((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        const auto start = xml.find("<altoria");
        const auto end = xml.find('>', start);
        if (start == std::string::npos || end == std::string::npos) {
            std::cerr << "generated ATXM root could not be located\n";
            ok = false;
        } else {
            xml.replace(start, end - start + 1, "<altoria version='1' format='atxm'>");
            const auto payloadStart = xml.find("<payload>");
            const auto payloadEnd = xml.find("</payload>", payloadStart);
            if (payloadStart != std::string::npos && payloadEnd != std::string::npos) {
                const std::string payload = xml.substr(payloadStart + 9, payloadEnd - payloadStart - 9);
                std::string wrapped;
                for (std::size_t i = 0; i < payload.size(); ++i) {
                    wrapped.push_back(payload[i]);
                    if (i % 64 == 63) wrapped.push_back('\n');
                }
                xml.replace(payloadStart + 9, payloadEnd - payloadStart - 9, wrapped);
                ATDocument decoded;
                std::string xmlError;
                if (!read_atxm_bytes(xml, decoded, xmlError) || decoded.name != document.name) {
                    std::cerr << "ATXM in-memory reader rejected legal XML formatting: " << xmlError << '\n';
                    ok = false;
                }
            }
        }
    }
    {
        const std::string invalidXml = "<altoria format='atxm' version='1'><payload>SGVsbG8$=</payload></altoria>";
        ATDocument decoded;
        std::string xmlError;
        if (read_atxm_bytes(invalidXml, decoded, xmlError)) {
            std::cerr << "ATXM parser accepted invalid base64 characters\n";
            ok = false;
        }
    }

    // Hierarchy validation must reject broken references and cycles before writing.
    ATDocument invalid = document;
    invalid.instances.back().parent_id = "missing-parent";
    std::string hierarchyError;
    if (write_atpf((dir / "invalid-parent.atpf").string(), invalid, hierarchyError)) {
        std::cerr << "ATPF writer accepted a missing parent reference\n";
        ok = false;
    }
    invalid = document;
    if (invalid.instances.size() >= 2) {
        invalid.instances[0].parent_id = invalid.instances[1].id;
        invalid.instances[1].parent_id = invalid.instances[0].id;
        hierarchyError.clear();
        if (write_atml((dir / "cyclic-model.atml").string(), invalid, hierarchyError)) {
            std::cerr << "ATML writer accepted a parent cycle\n";
            ok = false;
        }
    }

    // Basic DataModel operations maintain stable IDs and remove descendants.
    ATDocument tree = make_default_document("DataModel Test");
    const Instance* treeWorkspace = find_service(tree, "Workspace");
    if (!treeWorkspace) {
        std::cerr << "default DataModel is missing Workspace\n";
        ok = false;
    } else {
        Instance folder;
        folder.id = generate_instance_id();
        folder.class_name = "Folder";
        folder.name = "Folder";
        const std::string folderId = folder.id;
        if (!add_instance(tree, folder, treeWorkspace->id, hierarchyError)) {
            std::cerr << "could not add DataModel folder: " << hierarchyError << '\n';
            ok = false;
        } else {
            Instance nested;
            nested.id = generate_instance_id();
            nested.class_name = "Part";
            nested.name = "NestedPart";
            if (!add_instance(tree, nested, folderId, hierarchyError) || !remove_instance_tree(tree, folderId) || find_instance(tree, folderId)) {
                std::cerr << "DataModel subtree removal failed\n";
                ok = false;
            }
        }
    }
    fs::remove_all(dir);
    if (!ok) return 1;
    std::cout << "ATPF/ATML/ATPM/ATXM round-trip tests passed.\n";
    return 0;
}

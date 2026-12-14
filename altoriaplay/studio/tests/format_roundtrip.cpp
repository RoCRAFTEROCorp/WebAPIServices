#include "core/datamodel/datamodel.hpp"
#include "formats/atpf.hpp"

#include <filesystem>
#include <fstream>
#include <cstdint>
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

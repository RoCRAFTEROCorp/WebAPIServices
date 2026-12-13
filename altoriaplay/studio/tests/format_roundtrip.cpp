#include "core/datamodel/datamodel.hpp"
#include "formats/atpf.hpp"

#include <filesystem>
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

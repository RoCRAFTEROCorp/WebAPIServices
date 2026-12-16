#include "tools/editor.hpp"
#include "core/datamodel/datamodel.hpp"

namespace altoria {

void Editor::add_part(ATDocument& doc, float x, float y, float z) {
    Instance inst;
    inst.id = generate_instance_id();
    inst.class_name = "Part";
    inst.name = "Part" + std::to_string(doc.instances.size() + 1);
    inst.transform[12] = x; inst.transform[13] = y; inst.transform[14] = z;
    inst.properties["size"] = "4,1,2";
    inst.properties["anchored"] = "true";
    const Instance* workspace = nullptr;
    for (const auto& candidate : doc.instances) if (candidate.class_name == "Workspace" && candidate.parent_id.empty()) { workspace = &candidate; break; }
    inst.parent_id = workspace ? workspace->id : std::string{};
    inst.properties_json.clear();
    doc.instances.push_back(std::move(inst));
}

void Editor::add_folder(ATDocument& doc, const std::string& parent_id) {
    Instance inst;
    inst.id = generate_instance_id();
    inst.class_name = "Folder";
    inst.name = "Folder" + std::to_string(doc.instances.size() + 1);
    inst.parent_id = parent_id;
    doc.instances.push_back(std::move(inst));
}

void Editor::add_script(ATDocument& doc, const std::string& parent_id, bool local_script) {
    Instance inst;
    inst.id = generate_instance_id();
    inst.class_name = local_script ? "LocalScript" : "Script";
    inst.name = inst.class_name + std::to_string(doc.instances.size() + 1);
    inst.parent_id = parent_id;
    inst.properties["source"] = "print(\"Hello from AltoriaPlay Luau!\")";
    doc.instances.push_back(std::move(inst));
}

void Editor::translate(ATDocument& doc, size_t index, float dx, float dy, float dz) {
    if (index >= doc.instances.size()) return;
    auto& t = doc.instances[index].transform;
    t[12] += dx; t[13] += dy; t[14] += dz;
    doc.instances[index].properties_json.clear();
}

} // namespace altoria

#include "tools/editor.hpp"

namespace altoria {

void Editor::add_part(ATDocument& doc, float x, float y, float z) {
    Instance inst;
    inst.class_name = "Part";
    inst.name = "Part" + std::to_string(doc.instances.size() + 1);
    inst.transform[12] = x; inst.transform[13] = y; inst.transform[14] = z;
    inst.properties["size"] = "4,1,2";
    inst.properties["anchored"] = "true";
    doc.instances.push_back(std::move(inst));
}

void Editor::translate(ATDocument& doc, size_t index, float dx, float dy, float dz) {
    if (index >= doc.instances.size()) return;
    auto& t = doc.instances[index].transform;
    t[12] += dx; t[13] += dy; t[14] += dz;
}

} // namespace altoria

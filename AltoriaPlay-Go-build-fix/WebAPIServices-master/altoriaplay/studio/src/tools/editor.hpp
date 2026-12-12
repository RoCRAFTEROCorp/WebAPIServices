#pragma once
#include "formats/atpf.hpp"
#include <string>

namespace altoria {

enum class Tool { Select, Move, Rotate, Scale, AddPart };

class Editor {
public:
    void set_tool(Tool t) { tool_ = t; }
    void add_part(ATDocument& doc, float x, float y, float z);
    void translate(ATDocument& doc, size_t index, float dx, float dy, float dz);
    Tool tool() const { return tool_; }
private:
    Tool tool_ = Tool::Select;
};

} // namespace altoria

#pragma once

#include "formats/atpf.hpp"
#include <string>

namespace altoria {

struct ScriptResult {
    bool ok = false;
    std::string output;
};

// Executes a Luau chunk in a restricted VM with a read-only DataModel snapshot.
// This is an editor-time script runner; simulation events and mutable engine
// bindings are intentionally supplied by later runtime phases.
class LuauRuntime {
public:
    ScriptResult execute(const std::string& source, const ATDocument& document,
                         int time_limit_ms = 2000) const;
    static bool available();
};

} // namespace altoria

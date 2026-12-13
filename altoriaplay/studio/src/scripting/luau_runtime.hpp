#pragma once

#include "formats/atpf.hpp"
#include <string>

namespace altoria {

struct ScriptResult {
    bool ok = false;
    std::string output;
};

// Executes Luau in a restricted, short-lived editor/test VM. The mutable
// overload exposes controlled DataModel mutation APIs; a const overload keeps
// source compatibility by executing against a private document copy.
class LuauRuntime {
public:
    ScriptResult execute(const std::string& source, ATDocument& document,
                         int time_limit_ms = 2000) const;
    ScriptResult execute(const std::string& source, const ATDocument& document,
                         int time_limit_ms = 2000) const;
    static bool available();
};

} // namespace altoria

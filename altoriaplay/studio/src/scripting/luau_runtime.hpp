#pragma once

#include "formats/atpf.hpp"
#include <string>
#include <memory>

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

enum class LuauScriptContext { Server, Client };

// Persistent play-session VM. Scripts run in managed Luau coroutines and may
// yield with task.wait(); each tick resumes only the coroutines whose wait has
// elapsed. Server and client sessions use separate globals/VMs.
class LuauPlaySession {
public:
    struct Impl;
    LuauPlaySession();
    ~LuauPlaySession();
    LuauPlaySession(LuauPlaySession&&) noexcept;
    LuauPlaySession& operator=(LuauPlaySession&&) noexcept;
    LuauPlaySession(const LuauPlaySession&) = delete;
    LuauPlaySession& operator=(const LuauPlaySession&) = delete;

    bool begin(ATDocument& document, LuauScriptContext context,
               int per_resume_budget_ms, std::string& error);
    ScriptResult start_script(const std::string& script_name, const std::string& source);
    ScriptResult step(double delta_seconds);
    ScriptResult fire_event(const std::string& event_instance_id, double delta_seconds);
    ScriptResult fire_event_instance(const std::string& event_instance_id, const std::string& argument_instance_id);
    bool running() const;
    void stop();

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace altoria

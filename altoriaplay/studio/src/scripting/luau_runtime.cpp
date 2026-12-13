#include "scripting/luau_runtime.hpp"

#include <chrono>
#include <sstream>
#include <string>

#ifdef ALTORIA_HAS_LUAU
extern "C" {
#include "lua.h"
#include "lualib.h"
#include "luacode.h"
}
#include <cstdlib>
#include <cstring>
#include <algorithm>

namespace altoria {
namespace {
struct ExecutionContext {
    const ATDocument* document = nullptr;
    std::chrono::steady_clock::time_point deadline;
    std::string output;
};

void execution_interrupt(lua_State* state, int) {
    auto* context = static_cast<ExecutionContext*>(lua_callbacks(state)->userdata);
    if (context && std::chrono::steady_clock::now() > context->deadline)
        luaL_error(state, "AltoriaPlay script execution time limit exceeded");
}

int script_print(lua_State* state) {
    auto* context = static_cast<ExecutionContext*>(lua_callbacks(state)->userdata);
    if (!context) return 0;
    const int count = lua_gettop(state);
    for (int i = 1; i <= count; ++i) {
        if (i > 1) context->output += "\t";
        size_t length = 0;
        const char* text = luaL_tolstring(state, i, &length);
        if (text) context->output.append(text, length);
        lua_pop(state, 1);
    }
    context->output += "\n";
    return 0;
}

const Instance* find_service_const(const ATDocument& document, const std::string& name) {
    for (const auto& instance : document.instances) {
        if (instance.parent_id.empty() && (instance.name == name || instance.class_name == name))
            return &instance;
    }
    return nullptr;
}

void push_instance(lua_State* state, const ATDocument& document,
                   const Instance& instance, int depth) {
    lua_newtable(state);
    const int table_index = lua_gettop(state);
    lua_pushstring(state, instance.class_name.c_str());
    lua_setfield(state, table_index, "ClassName");
    lua_pushstring(state, instance.name.c_str());
    lua_setfield(state, table_index, "Name");
    lua_pushstring(state, instance.id.c_str());
    lua_setfield(state, table_index, "Id");

    lua_newtable(state);
    const int position_index = lua_gettop(state);
    lua_pushnumber(state, instance.transform[12]); lua_setfield(state, position_index, "X");
    lua_pushnumber(state, instance.transform[13]); lua_setfield(state, position_index, "Y");
    lua_pushnumber(state, instance.transform[14]); lua_setfield(state, position_index, "Z");
    lua_setreadonly(state, position_index, 1);
    lua_setfield(state, table_index, "Position");

    lua_newtable(state);
    const int children_index = lua_gettop(state);
    if (depth < 32) {
        int child_index = 1;
        for (const auto& child : document.instances) {
            if (child.parent_id == instance.id) {
                push_instance(state, document, child, depth + 1);
                lua_rawseti(state, children_index, child_index++);
            }
        }
    }
    lua_setreadonly(state, children_index, 1);
    lua_setfield(state, table_index, "Children");
    lua_setreadonly(state, table_index, 1);
}

int game_get_service(lua_State* state) {
    auto* document = static_cast<const ATDocument*>(lua_touserdata(state, lua_upvalueindex(1)));
    const char* name = luaL_checkstring(state, 1);
    if (!document || !name) { lua_pushnil(state); return 1; }
    const Instance* service = find_service_const(*document, name);
    if (!service) { lua_pushnil(state); return 1; }
    push_instance(state, *document, *service, 0);
    return 1;
}

void install_datamodel(lua_State* state, const ATDocument& document) {
    lua_newtable(state);
    const int game_index = lua_gettop(state);
    lua_pushstring(state, document.name.c_str());
    lua_setfield(state, game_index, "Name");

    for (const char* service_name : {"Workspace", "Players", "Lighting", "ReplicatedStorage",
                                     "ServerScriptService", "StarterGui", "SoundService",
                                     "ServerStorage", "StarterPlayer"}) {
        const Instance* service = find_service_const(document, service_name);
        if (service) {
            push_instance(state, document, *service, 0);
            lua_setfield(state, game_index, service_name);
        }
    }
    lua_pushlightuserdata(state, const_cast<ATDocument*>(&document));
    lua_pushcclosure(state, game_get_service, "game:GetService", 1);
    lua_setfield(state, game_index, "GetService");
    lua_setreadonly(state, game_index, 1);
    lua_setglobal(state, "game");

    const Instance* workspace = find_service_const(document, "Workspace");
    if (workspace) {
        push_instance(state, document, *workspace, 0);
        lua_setglobal(state, "workspace");
    }
}

void remove_global(lua_State* state, const char* name) {
    lua_pushnil(state);
    lua_setglobal(state, name);
}
} // namespace

bool LuauRuntime::available() { return true; }

ScriptResult LuauRuntime::execute(const std::string& source, const ATDocument& document,
                                  int time_limit_ms) const {
    ScriptResult result;
    if (source.size() > 1024 * 1024) {
        result.output = "Script exceeds the 1 MiB editor execution limit.";
        return result;
    }
    lua_State* state = luaL_newstate();
    if (!state) { result.output = "Could not create Luau VM."; return result; }

    ExecutionContext context;
    context.document = &document;
    context.deadline = std::chrono::steady_clock::now() +
        std::chrono::milliseconds(std::max(100, time_limit_ms));
    lua_callbacks(state)->userdata = &context;
    lua_callbacks(state)->interrupt = execution_interrupt;

    // Luau's standard libraries are loaded, then process, filesystem/debug and
    // dynamic-loading entry points are removed before any project code runs.
    luaL_openlibs(state);
    for (const char* unsafe_name : {"os", "io", "package", "debug", "require", "loadstring",
                                    "load", "loadfile", "dofile", "collectgarbage"})
        remove_global(state, unsafe_name);
    lua_pushcfunction(state, script_print, "print");
    lua_setglobal(state, "print");
    install_datamodel(state, document);

    lua_CompileOptions options{};
    options.optimizationLevel = 1;
    options.debugLevel = 2;
    size_t bytecode_size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), &options, &bytecode_size);
    if (!bytecode) {
        result.output = "Luau compiler could not allocate bytecode.";
        lua_close(state);
        return result;
    }

    const int load_status = luau_load(state, "AltoriaPlayScript", bytecode, bytecode_size, 0);
    std::free(bytecode);
    if (load_status != LUA_OK) {
        const char* error = lua_tostring(state, -1);
        result.output = error ? error : "Luau bytecode loading failed.";
        lua_close(state);
        return result;
    }

    const int call_status = lua_pcall(state, 0, 0, 0);
    if (call_status != LUA_OK) {
        const char* error = lua_tostring(state, -1);
        if (error) {
            if (!context.output.empty()) context.output += "\n";
            context.output += "ERROR: ";
            context.output += error;
            context.output += "\n";
        }
    }
    result.ok = call_status == LUA_OK;
    result.output = std::move(context.output);
    if (result.output.empty() && result.ok) result.output = "Script completed without output.\n";
    lua_close(state);
    return result;
}

} // namespace altoria
#else
namespace altoria {
bool LuauRuntime::available() { return false; }
ScriptResult LuauRuntime::execute(const std::string&, const ATDocument&, int) const {
    return {false, "Luau runtime was not included in this build. Configure with ALTORIA_ENABLE_LUAU=ON and an Internet connection."};
}
} // namespace altoria
#endif

#include "scripting/luau_runtime.hpp"
#include "core/datamodel/datamodel.hpp"

#include <chrono>
#include <sstream>
#include <cstring>
#include <cmath>
#include <set>
#include <string>
#include <map>
#include <vector>
#include <list>
#include <memory>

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
struct ScheduledScript {
    lua_State* thread = nullptr;
    int reference = LUA_NOREF;
    double wake_time = 0.0;
    double wait_started_at = 0.0;
    bool waiting_on_task_wait = false;
    bool finished = false;
    std::string name;
};

struct ExecutionContext {
    ATDocument* document = nullptr;
    std::chrono::steady_clock::time_point deadline;
    std::string output;
    lua_State* state = nullptr;
    std::map<std::string, std::vector<int>> eventCallbacks;
    double scheduler_time = 0.0;
    std::chrono::steady_clock::time_point tick_deadline{};
    bool server_context = true;
    std::list<ScheduledScript>* scheduled_scripts = nullptr;
};

struct MemoryBudget {
    size_t used = 0;
    size_t limit = 64u * 1024u * 1024u;
};

void* budget_allocator(void* userData, void* pointer, size_t oldSize, size_t newSize) {
    auto* budget = static_cast<MemoryBudget*>(userData);
    if (newSize == 0) {
        std::free(pointer);
        if (budget) budget->used = oldSize > budget->used ? 0 : budget->used - oldSize;
        return nullptr;
    }
    if (!pointer) oldSize = 0; // Lua's osize is a type tag, not a byte count on first allocation.
    if (budget && newSize > oldSize && newSize - oldSize > budget->limit - std::min(budget->used, budget->limit))
        return nullptr;
    void* resized = std::realloc(pointer, newSize);
    if (resized && budget) {
        budget->used = budget->used >= oldSize ? budget->used - oldSize : 0;
        budget->used += newSize;
    }
    return resized;
}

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

ExecutionContext* context_from_upvalue(lua_State* state) {
    return static_cast<ExecutionContext*>(lua_touserdata(state, lua_upvalueindex(1)));
}

std::string id_from_upvalue(lua_State* state) {
    const char* value = lua_tostring(state, lua_upvalueindex(2));
    return value ? value : "";
}

// Instance methods are closures bound to a DataModel id. Support idiomatic
// Luau colon calls (instance:Method(...)) as well as explicit dot calls.
int method_argument_start(lua_State* state, const std::string& boundId) {
    if (!lua_istable(state, 1)) return 1;
    lua_getfield(state, 1, "Id");
    const char* selfId = lua_tostring(state, -1);
    const bool isBoundSelf = selfId && boundId == selfId;
    lua_pop(state, 1);
    return isBoundSelf ? 2 : 1;
}

void push_vector3(lua_State* state, float x, float y, float z) {
    lua_newtable(state);
    lua_pushnumber(state, x); lua_setfield(state, -2, "X");
    lua_pushnumber(state, y); lua_setfield(state, -2, "Y");
    lua_pushnumber(state, z); lua_setfield(state, -2, "Z");
    lua_setreadonly(state, -1, 1);
}

bool read_vector3(lua_State* state, int index, float& x, float& y, float& z) {
    if (lua_istable(state, index)) {
        const int absolute = lua_absindex(state, index);
        lua_getfield(state, absolute, "X"); x = static_cast<float>(luaL_checknumber(state, -1)); lua_pop(state, 1);
        lua_getfield(state, absolute, "Y"); y = static_cast<float>(luaL_checknumber(state, -1)); lua_pop(state, 1);
        lua_getfield(state, absolute, "Z"); z = static_cast<float>(luaL_checknumber(state, -1)); lua_pop(state, 1);
    } else {
        x = static_cast<float>(luaL_checknumber(state, index));
        y = static_cast<float>(luaL_checknumber(state, index + 1));
        z = static_cast<float>(luaL_checknumber(state, index + 2));
    }
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
}

int vector3_new(lua_State* state) {
    float x = 0, y = 0, z = 0;
    if (!read_vector3(state, 1, x, y, z)) {
        lua_pushnil(state);
        return 1;
    }
    push_vector3(state, x, y, z);
    return 1;
}

int runservice_is_server(lua_State* state);
int runservice_is_client(lua_State* state);
int players_get_players(lua_State* state);

void push_instance(lua_State* state, ExecutionContext& context,
                   const Instance& instance, int depth);

void push_method(lua_State* state, ExecutionContext& context, const std::string& id,
                 lua_CFunction function, const char* name, int tableIndex) {
    lua_pushlightuserdata(state, &context);
    lua_pushstring(state, id.c_str());
    lua_pushcclosure(state, function, name, 2);
    lua_setfield(state, tableIndex, name);
}

int instance_get_children(lua_State* state) {
    ExecutionContext* context = context_from_upvalue(state);
    const std::string id = id_from_upvalue(state);
    lua_newtable(state);
    if (!context || !context->document) return 1;
    int index = 1;
    for (const auto& child : context->document->instances) {
        if (child.parent_id == id) {
            push_instance(state, *context, child, 0);
            lua_rawseti(state, -2, index++);
        }
    }
    return 1;
}

int instance_find_first_child(lua_State* state) {
    ExecutionContext* context = context_from_upvalue(state);
    const std::string id = id_from_upvalue(state);
    const int argument = method_argument_start(state, id);
    const char* name = luaL_checkstring(state, argument);
    if (!context || !context->document || !name) { lua_pushnil(state); return 1; }
    for (const auto& child : context->document->instances) {
        if (child.parent_id == id && child.name == name) {
            push_instance(state, *context, child, 0);
            return 1;
        }
    }
    lua_pushnil(state);
    return 1;
}

int instance_set_property(lua_State* state) {
    ExecutionContext* context = context_from_upvalue(state);
    const std::string id = id_from_upvalue(state);
    const int argument = method_argument_start(state, id);
    const char* key = luaL_checkstring(state, argument);
    if (!context || !context->document || !key) return 0;
    Instance* instance = find_instance(*context->document, id);
    if (!instance) return 0;
    size_t length = 0;
    const char* value = luaL_tolstring(state, argument + 1, &length);
    if (!value) return 0;
    const std::string normalized(value, length);
    if (std::strcmp(key, "Name") == 0) {
        if (!normalized.empty() && normalized.size() <= 128) instance->name = normalized;
    } else if (std::strcmp(key, "Position") == 0) {
        lua_pop(state, 1);
        float x = 0, y = 0, z = 0;
        if (read_vector3(state, argument + 1, x, y, z)) {
            instance->transform[12] = x; instance->transform[13] = y; instance->transform[14] = z;
        }
        instance->properties_json.clear();
        return 0;
    } else if (std::strcmp(key, "ClassName") != 0 && std::strcmp(key, "Id") != 0) {
        std::string propertyKey(key);
        if (propertyKey == "Size") propertyKey = "size";
        else if (propertyKey == "Anchored") propertyKey = "anchored";
        else if (propertyKey == "Color") propertyKey = "color";
        else if (propertyKey == "Material") propertyKey = "material";
        else if (propertyKey == "Source") propertyKey = "source";
        else if (propertyKey == "Value") propertyKey = "value";
        instance->properties[propertyKey] = normalized;
    }
    instance->properties_json.clear();
    lua_pop(state, 1);
    return 0;
}

int instance_get_property(lua_State* state) {
    ExecutionContext* context = context_from_upvalue(state);
    const std::string id = id_from_upvalue(state);
    const int argument = method_argument_start(state, id);
    const char* key = luaL_checkstring(state, argument);
    if (!context || !context->document || !key) { lua_pushnil(state); return 1; }
    const Instance* instance = find_instance(*context->document, id);
    if (!instance) { lua_pushnil(state); return 1; }
    if (std::strcmp(key, "Name") == 0) lua_pushstring(state, instance->name.c_str());
    else if (std::strcmp(key, "ClassName") == 0) lua_pushstring(state, instance->class_name.c_str());
    else if (std::strcmp(key, "Id") == 0) lua_pushstring(state, instance->id.c_str());
    else if (std::strcmp(key, "Character") == 0 && instance->class_name == "Player") {
        const auto character = instance->properties.find("character_id");
        const Instance* model = character == instance->properties.end() ? nullptr : find_instance(*context->document, character->second);
        if (model) push_instance(state, *context, *model, 0); else lua_pushnil(state);
    }
    else if (std::strcmp(key, "UserId") == 0 && instance->class_name == "Player") {
        const auto userId = instance->properties.find("user_id");
        lua_pushinteger(state, userId == instance->properties.end() ? 0 : std::strtoll(userId->second.c_str(), nullptr, 10));
    }
    else if (std::strcmp(key, "Position") == 0)
        push_vector3(state, instance->transform[12], instance->transform[13], instance->transform[14]);
    else {
        std::string propertyKey(key);
        if (propertyKey == "Size") propertyKey = "size";
        else if (propertyKey == "Anchored") propertyKey = "anchored";
        else if (propertyKey == "Color") propertyKey = "color";
        else if (propertyKey == "Material") propertyKey = "material";
        else if (propertyKey == "Source") propertyKey = "source";
        else if (propertyKey == "Value") propertyKey = "value";
        const auto it = instance->properties.find(propertyKey);
        if (it == instance->properties.end()) lua_pushnil(state);
        else lua_pushstring(state, it->second.c_str());
    }
    return 1;
}

int instance_set_position(lua_State* state) {
    ExecutionContext* context = context_from_upvalue(state);
    const std::string id = id_from_upvalue(state);
    if (!context || !context->document) return 0;
    Instance* instance = find_instance(*context->document, id);
    if (!instance) return 0;
    const int argument = method_argument_start(state, id);
    float x = 0, y = 0, z = 0;
    if (read_vector3(state, argument, x, y, z)) {
        instance->transform[12] = x; instance->transform[13] = y; instance->transform[14] = z;
        instance->properties_json.clear();
    }
    return 0;
}

int instance_set_attribute(lua_State* state) {
    ExecutionContext* context = context_from_upvalue(state);
    const std::string id = id_from_upvalue(state);
    const int argument = method_argument_start(state, id);
    const char* key = luaL_checkstring(state, argument);
    if (!context || !context->document || !key || std::strlen(key) > 128) return 0;
    Instance* instance = find_instance(*context->document, id);
    if (!instance) return 0;
    size_t length = 0;
    const char* value = luaL_tolstring(state, argument + 1, &length);
    if (value) instance->properties[std::string("attribute:") + key] = std::string(value, length);
    lua_pop(state, 1);
    instance->properties_json.clear();
    return 0;
}

int instance_get_attribute(lua_State* state) {
    ExecutionContext* context = context_from_upvalue(state);
    const std::string id = id_from_upvalue(state);
    const int argument = method_argument_start(state, id);
    const char* key = luaL_checkstring(state, argument);
    if (!context || !context->document || !key) { lua_pushnil(state); return 1; }
    const Instance* instance = find_instance(*context->document, id);
    if (!instance) { lua_pushnil(state); return 1; }
    const auto it = instance->properties.find(std::string("attribute:") + key);
    if (it == instance->properties.end()) lua_pushnil(state);
    else lua_pushstring(state, it->second.c_str());
    return 1;
}

int event_disconnect(lua_State* state) {
    auto* context = static_cast<ExecutionContext*>(lua_touserdata(state, lua_upvalueindex(1)));
    const char* eventIdRaw = lua_tostring(state, lua_upvalueindex(2));
    const int reference = static_cast<int>(lua_tointeger(state, lua_upvalueindex(3)));
    if (!context || !context->state || !eventIdRaw) return 0;
    const std::string eventId(eventIdRaw);
    auto it = context->eventCallbacks.find(eventId);
    if (it != context->eventCallbacks.end()) {
        auto& refs = it->second;
        const auto refIt = std::find(refs.begin(), refs.end(), reference);
        if (refIt != refs.end()) {
            refs.erase(refIt);
            lua_unref(context->state, reference);
        }
        if (refs.empty()) context->eventCallbacks.erase(it);
    }
    // RBXScriptConnection:Disconnect() must reflect its disconnected state to Luau.
    if (lua_istable(state, 1)) {
        lua_setreadonly(state, 1, false);
        lua_pushboolean(state, false);
        lua_setfield(state, 1, "Connected");
        lua_setreadonly(state, 1, true);
    }
    return 0;
}

int instance_connect(lua_State* state) {
    ExecutionContext* context = context_from_upvalue(state);
    const std::string eventId = id_from_upvalue(state);
    const int argument = method_argument_start(state, eventId);
    if (!context || !context->document || !context->state || !lua_isfunction(state, argument)) return 0;
    const Instance* event = find_instance(*context->document, eventId);
    if (!event || event->class_name != "BindableEvent") return 0;
    lua_pushvalue(state, argument);
    const int reference = lua_ref(state, -1);
    lua_pop(state, 1);
    context->eventCallbacks[eventId].push_back(reference);
    lua_newtable(state);
    lua_pushboolean(state, 1); lua_setfield(state, -2, "Connected");
    lua_pushlightuserdata(state, context);
    lua_pushstring(state, eventId.c_str());
    lua_pushinteger(state, reference);
    lua_pushcclosure(state, event_disconnect, "RBXScriptConnection:Disconnect", 3);
    lua_setfield(state, -2, "Disconnect");
    lua_setreadonly(state, -1, 1);
    return 1;
}

int instance_fire(lua_State* state) {
    ExecutionContext* context = context_from_upvalue(state);
    const std::string eventId = id_from_upvalue(state);
    if (!context || !context->document || !context->state) return 0;
    const Instance* event = find_instance(*context->document, eventId);
    if (!event || event->class_name != "BindableEvent") return 0;
    const int argument = method_argument_start(state, eventId);
    const int argumentCount = lua_gettop(state) - argument + 1;
    const auto it = context->eventCallbacks.find(eventId);
    if (it == context->eventCallbacks.end()) return 0;
    const std::vector<int> callbacks = it->second;
    for (const int reference : callbacks) {
        lua_getref(state, reference);
        for (int i = 0; i < argumentCount; ++i) lua_pushvalue(state, argument + i);
        if (lua_pcall(state, argumentCount, 0, 0) != LUA_OK) {
            const char* message = lua_tostring(state, -1);
            if (!context->output.empty()) context->output += "\n";
            context->output += "EVENT ERROR: ";
            context->output += message ? message : "BindableEvent callback failed";
            context->output += "\n";
            lua_pop(state, 1);
        }
    }
    return 0;
}

int instance_destroy(lua_State* state) {
    ExecutionContext* context = context_from_upvalue(state);
    const std::string id = id_from_upvalue(state);
    if (context && context->document) {
        auto it = context->eventCallbacks.find(id);
        if (it != context->eventCallbacks.end()) {
            for (const int reference : it->second) lua_unref(context->state, reference);
            context->eventCallbacks.erase(it);
        }
        remove_instance_tree(*context->document, id);
    }
    return 0;
}

int instance_set_parent(lua_State* state) {
    ExecutionContext* context = context_from_upvalue(state);
    const std::string id = id_from_upvalue(state);
    if (!context || !context->document) return 0;
    Instance* instance = find_instance(*context->document, id);
    if (!instance) return 0;
    const int argument = method_argument_start(state, id);
    std::string parentId;
    if (!lua_isnil(state, argument) && lua_istable(state, argument)) {
        lua_getfield(state, argument, "Id");
        const char* value = lua_tostring(state, -1);
        if (value) parentId = value;
        lua_pop(state, 1);
    }
    if (!parentId.empty() && !find_instance(*context->document, parentId)) return 0;
    if (parentId == id) return 0;
    for (std::string cursor = parentId; !cursor.empty();) {
        if (cursor == id) return 0;
        const Instance* parent = find_instance(*context->document, cursor);
        cursor = parent ? parent->parent_id : std::string{};
    }
    instance->parent_id = parentId;
    instance->properties_json.clear();
    return 0;
}

int instance_new(lua_State* state) {
    ExecutionContext* context = static_cast<ExecutionContext*>(lua_touserdata(state, lua_upvalueindex(1)));
    const char* className = luaL_checkstring(state, 1);
    if (!context || !context->document || !className) { lua_pushnil(state); return 1; }
    static const std::set<std::string> allowed = {
        "Part", "Model", "Folder", "Script", "LocalScript", "BoolValue", "StringValue",
        "NumberValue", "IntValue", "Vector3Value", "BindableEvent"
    };
    if (!allowed.count(className) || context->document->instances.size() >= 100000) {
        lua_pushnil(state); return 1;
    }
    Instance instance;
    instance.id = generate_instance_id();
    instance.class_name = className;
    instance.name = className;
    if (auto* workspace = find_service(*context->document, "Workspace")) instance.parent_id = workspace->id;
    if (instance.class_name == "Part") {
        instance.properties["size"] = "4,1,2";
        instance.properties["anchored"] = "true";
        instance.properties["color"] = "#5b9bd5";
    } else if (instance.class_name == "Script" || instance.class_name == "LocalScript") {
        instance.properties["source"] = "print(\"Hello from Luau\")";
    }
    std::string error;
    if (!add_instance(*context->document, std::move(instance),
                       find_service(*context->document, "Workspace") ? find_service(*context->document, "Workspace")->id : std::string{}, error)) {
        lua_pushnil(state); return 1;
    }
    const Instance& created = context->document->instances.back();
    push_instance(state, *context, created, 0);
    return 1;
}

void push_instance(lua_State* state, ExecutionContext& context,
                   const Instance& instance, int depth) {
    lua_newtable(state);
    const int table_index = lua_gettop(state);
    lua_pushstring(state, instance.class_name.c_str()); lua_setfield(state, table_index, "ClassName");
    lua_pushstring(state, instance.name.c_str()); lua_setfield(state, table_index, "Name");
    lua_pushstring(state, instance.id.c_str()); lua_setfield(state, table_index, "Id");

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
        for (const auto& child : context.document->instances) {
            if (child.parent_id == instance.id) {
                push_instance(state, context, child, depth + 1);
                lua_rawseti(state, children_index, child_index++);
            }
        }
    }
    lua_setreadonly(state, children_index, 1);
    lua_setfield(state, table_index, "Children");

    const std::string id = instance.id;
    push_method(state, context, id, instance_get_children, "GetChildren", table_index);
    push_method(state, context, id, instance_find_first_child, "FindFirstChild", table_index);
    push_method(state, context, id, instance_set_property, "SetProperty", table_index);
    push_method(state, context, id, instance_get_property, "GetProperty", table_index);
    push_method(state, context, id, instance_set_position, "SetPosition", table_index);
    push_method(state, context, id, instance_set_attribute, "SetAttribute", table_index);
    push_method(state, context, id, instance_get_attribute, "GetAttribute", table_index);
    push_method(state, context, id, instance_destroy, "Destroy", table_index);
    push_method(state, context, id, instance_set_parent, "SetParent", table_index);
    push_method(state, context, id, instance_connect, "Connect", table_index);
    push_method(state, context, id, instance_fire, "Fire", table_index);
    if (instance.class_name == "Players") {
        push_method(state, context, id, players_get_players, "GetPlayers", table_index);
        if (!context.server_context && depth < 32) {
            for (const auto& child : context.document->instances) {
                if (child.parent_id == instance.id && child.class_name == "Player" &&
                    child.properties.count("local_player") && child.properties.at("local_player") == "true") {
                    push_instance(state, context, child, depth + 1);
                    lua_setfield(state, table_index, "LocalPlayer");
                    break;
                }
            }
        }
    }
    if (instance.class_name == "Player") {
        const auto character = instance.properties.find("character_id");
        const Instance* characterModel = character == instance.properties.end() ? nullptr : find_instance(*context.document, character->second);
        if (characterModel) {
            push_instance(state, context, *characterModel, depth + 1);
            lua_setfield(state, table_index, "Character");
        } else {
            lua_pushnil(state); lua_setfield(state, table_index, "Character");
        }
        const auto userId = instance.properties.find("user_id");
        lua_pushinteger(state, userId == instance.properties.end() ? 0 : std::strtoll(userId->second.c_str(), nullptr, 10));
        lua_setfield(state, table_index, "UserId");
        if (depth < 32) {
            for (const auto& child : context.document->instances) {
                if (child.parent_id == instance.id && child.class_name == "BindableEvent" && child.name == "CharacterAdded") {
                    push_instance(state, context, child, depth + 1);
                    lua_setfield(state, table_index, "CharacterAdded");
                }
            }
        }
    }
    if (instance.class_name == "RunService") {
        lua_pushlightuserdata(state, &context);
        lua_pushcclosure(state, runservice_is_server, "RunService:IsServer", 1);
        lua_setfield(state, table_index, "IsServer");
        lua_pushlightuserdata(state, &context);
        lua_pushcclosure(state, runservice_is_client, "RunService:IsClient", 1);
        lua_setfield(state, table_index, "IsClient");
        if (depth < 32) {
            for (const auto& child : context.document->instances) {
                if (child.parent_id == instance.id && child.class_name == "BindableEvent") {
                    push_instance(state, context, child, depth + 1);
                    lua_setfield(state, table_index, child.name.c_str());
                }
            }
        }
    }
    lua_setreadonly(state, table_index, 1);
}

int players_get_players(lua_State* state) {
    ExecutionContext* context = context_from_upvalue(state);
    const std::string playersId = id_from_upvalue(state);
    lua_newtable(state);
    if (!context || !context->document) return 1;
    int index = 1;
    for (const auto& child : context->document->instances) {
        if (child.parent_id == playersId && child.class_name == "Player") {
            push_instance(state, *context, child, 0);
            lua_rawseti(state, -2, index++);
        }
    }
    lua_setreadonly(state, -1, 1);
    return 1;
}

int runservice_is_server(lua_State* state) {
    auto* context = static_cast<ExecutionContext*>(lua_touserdata(state, lua_upvalueindex(1)));
    lua_pushboolean(state, context && context->server_context);
    return 1;
}

int runservice_is_client(lua_State* state) {
    auto* context = static_cast<ExecutionContext*>(lua_touserdata(state, lua_upvalueindex(1)));
    lua_pushboolean(state, context && !context->server_context);
    return 1;
}

int task_wait(lua_State* state) {
    auto* context = static_cast<ExecutionContext*>(lua_callbacks(state)->userdata);
    auto* task = static_cast<ScheduledScript*>(lua_getthreaddata(state));
    if (!context || !task) {
        luaL_error(state, "task.wait can only be called from a Studio-managed Script/LocalScript coroutine");
        return 0;
    }
    double seconds = 1.0 / 60.0;
    if (lua_gettop(state) >= 1) seconds = luaL_checknumber(state, 1);
    if (!std::isfinite(seconds)) seconds = 1.0 / 60.0;
    seconds = std::clamp(seconds, 0.0, 60.0);
    task->wait_started_at = context->scheduler_time;
    task->wake_time = context->scheduler_time + seconds;
    task->waiting_on_task_wait = true;
    return lua_yield(state, 0);
}

ScheduledScript* schedule_task(lua_State* state, int functionIndex, double delaySeconds) {
    auto* context = static_cast<ExecutionContext*>(lua_callbacks(state)->userdata);
    if (!context || !context->state || !context->scheduled_scripts) {
        luaL_error(state, "task scheduler is not available");
        return nullptr;
    }
    if (!lua_isfunction(state, functionIndex)) {
        luaL_typeerror(state, functionIndex, "function");
        return nullptr;
    }
    if (context->scheduled_scripts->size() >= 512) {
        luaL_error(state, "AltoriaPlay playtest coroutine limit (512) exceeded");
        return nullptr;
    }
    const int argumentCount = lua_gettop(state) - functionIndex + 1;
    context->scheduled_scripts->emplace_back();
    ScheduledScript& task = context->scheduled_scripts->back();
    task.name = "task.spawn";
    task.wake_time = context->scheduler_time + std::clamp(delaySeconds, 1.0 / 60.0, 60.0);
    task.thread = lua_newthread(context->state);
    task.reference = lua_ref(context->state, -1);
    lua_pop(context->state, 1);
    lua_setthreaddata(task.thread, &task);
    luaL_sandboxthread(task.thread);
    for (int index = functionIndex; index <= lua_gettop(state); ++index)
        lua_pushvalue(state, index);
    lua_xmove(state, task.thread, argumentCount);
    lua_pushthread(task.thread);
    lua_xmove(task.thread, state, 1);
    return &task;
}

int task_spawn(lua_State* state) {
    schedule_task(state, 1, 1.0 / 60.0);
    return 1;
}

int task_defer(lua_State* state) {
    schedule_task(state, 1, 1.0 / 60.0);
    return 1;
}

int task_delay(lua_State* state) {
    const double delay = std::clamp(luaL_checknumber(state, 1), 0.0, 60.0);
    schedule_task(state, 2, delay);
    return 1;
}

int task_cancel(lua_State* state) {
    auto* context = static_cast<ExecutionContext*>(lua_callbacks(state)->userdata);
    if (!context || !context->scheduled_scripts || !lua_isthread(state, 1)) return 0;
    lua_State* target = lua_tothread(state, 1);
    for (auto& task : *context->scheduled_scripts) {
        if (task.thread == target && !task.finished) {
            task.finished = true;
            if (task.reference != LUA_NOREF) {
                lua_unref(context->state, task.reference);
                task.reference = LUA_NOREF;
            }
            break;
        }
    }
    return 0;
}

void install_task_api(lua_State* state) {
    lua_newtable(state);
    lua_pushcfunction(state, task_wait, "task.wait"); lua_setfield(state, -2, "wait");
    lua_pushcfunction(state, task_spawn, "task.spawn"); lua_setfield(state, -2, "spawn");
    lua_pushcfunction(state, task_defer, "task.defer"); lua_setfield(state, -2, "defer");
    lua_pushcfunction(state, task_delay, "task.delay"); lua_setfield(state, -2, "delay");
    lua_pushcfunction(state, task_cancel, "task.cancel"); lua_setfield(state, -2, "cancel");
    lua_setreadonly(state, -1, 1);
    lua_setglobal(state, "task");
}

int game_get_service(lua_State* state) {
    auto* context = static_cast<ExecutionContext*>(lua_touserdata(state, lua_upvalueindex(1)));
    const int argument = lua_istable(state, 1) ? 2 : 1;
    const char* name = luaL_checkstring(state, argument);
    if (!context || !context->document || !name) { lua_pushnil(state); return 1; }
    const Instance* service = find_service_const(*context->document, name);
    if (!service) { lua_pushnil(state); return 1; }
    push_instance(state, *context, *service, 0);
    return 1;
}

void install_datamodel(lua_State* state, ExecutionContext& context) {
    lua_newtable(state);
    const int game_index = lua_gettop(state);
    lua_pushstring(state, context.document->name.c_str()); lua_setfield(state, game_index, "Name");
    for (const char* service_name : {"Workspace", "Players", "Lighting", "ReplicatedStorage",
                                     "ServerScriptService", "StarterGui", "SoundService", "RunService",
                                     "ServerStorage", "StarterPlayer"}) {
        const Instance* service = find_service_const(*context.document, service_name);
        if (service) {
            push_instance(state, context, *service, 0);
            lua_setfield(state, game_index, service_name);
        }
    }
    lua_pushlightuserdata(state, &context);
    lua_pushcclosure(state, game_get_service, "game:GetService", 1);
    lua_setfield(state, game_index, "GetService");
    lua_setreadonly(state, game_index, 1);
    lua_setglobal(state, "game");

    lua_newtable(state);
    lua_pushlightuserdata(state, &context);
    lua_pushcclosure(state, instance_new, "Instance.new", 1);
    lua_setfield(state, -2, "new");
    lua_setreadonly(state, -1, 1);
    lua_setglobal(state, "Instance");

    lua_newtable(state);
    lua_pushcfunction(state, vector3_new, "Vector3.new");
    lua_setfield(state, -2, "new");
    lua_setreadonly(state, -1, 1);
    lua_setglobal(state, "Vector3");

    const Instance* workspace = find_service_const(*context.document, "Workspace");
    if (workspace) {
        push_instance(state, context, *workspace, 0);
        lua_setglobal(state, "workspace");
    }
}

void remove_global(lua_State* state, const char* name) {
    lua_pushnil(state);
    lua_setglobal(state, name);
}
} // namespace

struct LuauPlaySession::Impl {
    MemoryBudget memory_budget;
    ExecutionContext context;
    lua_State* main_state = nullptr;
    std::list<ScheduledScript> scripts;
    int per_resume_budget_ms = 4;
};

namespace {
void append_script_error(ExecutionContext& context, ScheduledScript& script, lua_State* state,
                         const char* fallback) {
    if (!context.output.empty() && context.output.back() != '\n') context.output += "\n";
    context.output += "ERROR [" + script.name + "]: ";
    const char* message = lua_tostring(state, -1);
    context.output += message ? message : fallback;
    context.output += "\n";
    script.finished = true;
}

void release_script_reference(LuauPlaySession::Impl& impl, ScheduledScript& script) {
    if (script.reference != LUA_NOREF && impl.main_state) {
        lua_unref(impl.main_state, script.reference);
        script.reference = LUA_NOREF;
    }
}

int resume_scheduled_script(LuauPlaySession::Impl& impl, ScheduledScript& script) {
    const auto now = std::chrono::steady_clock::now();
    int budgetMs = std::max(1, impl.per_resume_budget_ms);
    if (impl.context.tick_deadline != std::chrono::steady_clock::time_point{}) {
        if (now >= impl.context.tick_deadline ||
            impl.context.tick_deadline - now < std::chrono::milliseconds(1))
            return -1;
        const auto remainingMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            impl.context.tick_deadline - now).count();
        budgetMs = std::min(budgetMs, std::max(1, static_cast<int>(remainingMs)));
    }
    impl.context.deadline = now + std::chrono::milliseconds(budgetMs);
    int argumentCount = 0;
    if (script.waiting_on_task_wait) {
        const double elapsed = std::max(0.0, impl.context.scheduler_time - script.wait_started_at);
        lua_pushnumber(script.thread, elapsed);
        script.waiting_on_task_wait = false;
        argumentCount = 1;
    }
    const int status = lua_resume(script.thread, nullptr, argumentCount);
    if (status == LUA_OK) {
        script.finished = true;
        release_script_reference(impl, script);
    } else if (status == LUA_YIELD) {
        if (script.wake_time <= impl.context.scheduler_time)
            script.wake_time = impl.context.scheduler_time + 1.0 / 60.0;
    } else {
        append_script_error(impl.context, script, script.thread, "Luau coroutine failed without an error message");
        release_script_reference(impl, script);
    }
    return status;
}
} // namespace

LuauPlaySession::LuauPlaySession() = default;
LuauPlaySession::~LuauPlaySession() { stop(); }
LuauPlaySession::LuauPlaySession(LuauPlaySession&&) noexcept = default;
LuauPlaySession& LuauPlaySession::operator=(LuauPlaySession&&) noexcept = default;

bool LuauPlaySession::begin(ATDocument& document, LuauScriptContext scriptContext,
                            int perResumeBudgetMs, std::string& error) {
    stop();
    impl_ = std::make_unique<Impl>();
    impl_->context.document = &document;
    impl_->context.server_context = scriptContext == LuauScriptContext::Server;
    impl_->context.scheduled_scripts = &impl_->scripts;
    impl_->per_resume_budget_ms = std::clamp(perResumeBudgetMs, 1, 100);
    impl_->main_state = lua_newstate(budget_allocator, &impl_->memory_budget);
    if (!impl_->main_state) {
        error = "Could not create persistent Luau VM (64 MiB memory budget).";
        impl_.reset();
        return false;
    }
    impl_->context.state = impl_->main_state;
    impl_->context.deadline = std::chrono::steady_clock::now() +
        std::chrono::milliseconds(impl_->per_resume_budget_ms);
    lua_callbacks(impl_->main_state)->userdata = &impl_->context;
    lua_callbacks(impl_->main_state)->interrupt = execution_interrupt;
    luaL_openlibs(impl_->main_state);
    for (const char* unsafe_name : {"os", "io", "package", "debug", "require", "loadstring",
                                    "load", "loadfile", "dofile", "collectgarbage"})
        remove_global(impl_->main_state, unsafe_name);
    lua_pushcfunction(impl_->main_state, script_print, "print");
    lua_setglobal(impl_->main_state, "print");
    install_datamodel(impl_->main_state, impl_->context);
    install_task_api(impl_->main_state);
    luaL_sandbox(impl_->main_state);
    error.clear();
    return true;
}

ScriptResult LuauPlaySession::start_script(const std::string& scriptName, const std::string& source) {
    ScriptResult result;
    if (!impl_ || !impl_->main_state) {
        result.output = "Luau play session has not been started.";
        return result;
    }
    if (source.size() > 1024 * 1024) {
        result.output = "Script '" + scriptName + "' exceeds the 1 MiB source limit.";
        return result;
    }
    lua_CompileOptions options{};
    options.optimizationLevel = 1;
    options.debugLevel = 2;
    size_t bytecodeSize = 0;
    char* bytecode = luau_compile(source.data(), source.size(), &options, &bytecodeSize);
    if (!bytecode) {
        result.output = "ERROR [" + scriptName + "]: Luau compiler could not allocate bytecode.\n";
        result.ok = false;
        return result;
    }

    impl_->scripts.emplace_back();
    ScheduledScript& task = impl_->scripts.back();
    task.name = scriptName;
    task.wake_time = impl_->context.scheduler_time;
    task.thread = lua_newthread(impl_->main_state);
    task.reference = lua_ref(impl_->main_state, -1);
    lua_pop(impl_->main_state, 1);
    lua_setthreaddata(task.thread, &task);
    lua_callbacks(task.thread)->userdata = &impl_->context;
    luaL_sandboxthread(task.thread);
    const int loadStatus = luau_load(task.thread, scriptName.c_str(), bytecode, bytecodeSize, 0);
    std::free(bytecode);
    if (loadStatus != LUA_OK) {
        append_script_error(impl_->context, task, task.thread, "Luau bytecode loading failed");
        release_script_reference(*impl_, task);
        result.ok = false;
        result.output = std::move(impl_->context.output);
        impl_->context.output.clear();
        return result;
    }

    impl_->context.tick_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(8);
    resume_scheduled_script(*impl_, task);
    result.ok = !task.finished || impl_->context.output.find("ERROR [" + scriptName + "]:") == std::string::npos;
    result.output = std::move(impl_->context.output);
    impl_->context.output.clear();
    return result;
}

ScriptResult LuauPlaySession::step(double deltaSeconds) {
    ScriptResult result;
    if (!impl_ || !impl_->main_state) {
        result.output = "Luau play session is not running.";
        return result;
    }
    if (!std::isfinite(deltaSeconds) || deltaSeconds < 0.0) deltaSeconds = 0.0;
    impl_->context.scheduler_time += std::min(deltaSeconds, 0.25);
    impl_->context.tick_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(8);
    for (auto& task : impl_->scripts) {
        if (task.finished || task.wake_time > impl_->context.scheduler_time) continue;
        if (resume_scheduled_script(*impl_, task) == -1) break;
    }
    impl_->scripts.remove_if([](const ScheduledScript& task) { return task.finished; });
    result.output = std::move(impl_->context.output);
    impl_->context.output.clear();
    result.ok = result.output.find("ERROR [") == std::string::npos &&
                result.output.find("EVENT ERROR:") == std::string::npos;
    if (!result.ok && result.output.empty()) result.output = "Luau play session reported an error.";
    return result;
}

ScriptResult LuauPlaySession::fire_event(const std::string& eventInstanceId, double deltaSeconds) {
    ScriptResult result;
    if (!impl_ || !impl_->main_state) {
        result.output = "Luau play session is not running.";
        return result;
    }
    const Instance* event = find_instance(*impl_->context.document, eventInstanceId);
    if (!event || event->class_name != "BindableEvent") {
        result.output = "RunService signal instance was not found.";
        return result;
    }
    const auto it = impl_->context.eventCallbacks.find(eventInstanceId);
    if (it == impl_->context.eventCallbacks.end()) { result.ok = true; return result; }
    const std::vector<int> callbacks = it->second;
    impl_->context.tick_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(8);
    for (const int reference : callbacks) {
        if (impl_->scripts.size() >= 512) {
            impl_->context.output += "EVENT ERROR: playtest coroutine limit (512) exceeded\n";
            break;
        }
        impl_->scripts.emplace_back();
        ScheduledScript& task = impl_->scripts.back();
        task.name = "RunService." + event->name;
        task.wake_time = impl_->context.scheduler_time;
        task.thread = lua_newthread(impl_->main_state);
        task.reference = lua_ref(impl_->main_state, -1);
        lua_pop(impl_->main_state, 1);
        lua_setthreaddata(task.thread, &task);
        luaL_sandboxthread(task.thread);
        lua_getref(impl_->main_state, reference);
        lua_pushnumber(impl_->main_state, std::clamp(deltaSeconds, 0.0, 0.25));
        lua_xmove(impl_->main_state, task.thread, 2);
        if (resume_scheduled_script(*impl_, task) == -1) break;
    }
    result.output = std::move(impl_->context.output);
    impl_->context.output.clear();
    result.ok = result.output.find("EVENT ERROR:") == std::string::npos;
    return result;
}

ScriptResult LuauPlaySession::fire_event_instance(const std::string& eventInstanceId,
                                                    const std::string& argumentInstanceId) {
    ScriptResult result;
    if (!impl_ || !impl_->main_state) {
        result.output = "Luau play session is not running.";
        return result;
    }
    const Instance* event = find_instance(*impl_->context.document, eventInstanceId);
    if (!event || event->class_name != "BindableEvent") {
        result.output = "BindableEvent instance was not found.";
        return result;
    }
    const Instance* argument = find_instance(*impl_->context.document, argumentInstanceId);
    if (!argument) {
        result.output = "BindableEvent argument instance was not found.";
        return result;
    }
    const auto it = impl_->context.eventCallbacks.find(eventInstanceId);
    if (it == impl_->context.eventCallbacks.end()) { result.ok = true; return result; }
    const std::vector<int> callbacks = it->second;
    impl_->context.tick_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(8);
    for (const int reference : callbacks) {
        if (impl_->scripts.size() >= 512) {
            impl_->context.output += "EVENT ERROR: playtest coroutine limit (512) exceeded\n";
            break;
        }
        impl_->scripts.emplace_back();
        ScheduledScript& task = impl_->scripts.back();
        task.name = event->name;
        task.wake_time = impl_->context.scheduler_time;
        task.thread = lua_newthread(impl_->main_state);
        task.reference = lua_ref(impl_->main_state, -1);
        lua_pop(impl_->main_state, 1);
        lua_setthreaddata(task.thread, &task);
        luaL_sandboxthread(task.thread);
        lua_getref(impl_->main_state, reference);
        push_instance(impl_->main_state, impl_->context, *argument, 0);
        lua_xmove(impl_->main_state, task.thread, 2);
        if (resume_scheduled_script(*impl_, task) == -1) break;
    }
    result.output = std::move(impl_->context.output);
    impl_->context.output.clear();
    result.ok = result.output.find("EVENT ERROR:") == std::string::npos;
    return result;
}

bool LuauPlaySession::running() const { return impl_ && impl_->main_state; }

void LuauPlaySession::stop() {
    if (!impl_) return;
    if (impl_->main_state) {
        for (const auto& callbacks : impl_->context.eventCallbacks)
            for (const int reference : callbacks.second) lua_unref(impl_->main_state, reference);
        lua_close(impl_->main_state);
        impl_->main_state = nullptr;
    }
    impl_.reset();
}

bool LuauRuntime::available() { return true; }

ScriptResult LuauRuntime::execute(const std::string& source, ATDocument& document,
                                  int time_limit_ms) const {
    ScriptResult result;
    if (source.size() > 1024 * 1024) {
        result.output = "Script exceeds the 1 MiB editor execution limit.";
        return result;
    }
    MemoryBudget memoryBudget;
    lua_State* state = lua_newstate(budget_allocator, &memoryBudget);
    if (!state) { result.output = "Could not create Luau VM (64 MiB memory budget)."; return result; }

    ExecutionContext context;
    context.document = &document;
    context.state = state;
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
    install_datamodel(state, context);
    luaL_sandbox(state);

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

ScriptResult LuauRuntime::execute(const std::string& source, const ATDocument& document,
                                  int time_limit_ms) const {
    ATDocument workingCopy = document;
    return execute(source, workingCopy, time_limit_ms);
}

} // namespace altoria
#else
namespace altoria {
struct LuauPlaySession::Impl {};
LuauPlaySession::LuauPlaySession() = default;
LuauPlaySession::~LuauPlaySession() = default;
LuauPlaySession::LuauPlaySession(LuauPlaySession&&) noexcept = default;
LuauPlaySession& LuauPlaySession::operator=(LuauPlaySession&&) noexcept = default;
bool LuauPlaySession::begin(ATDocument&, LuauScriptContext, int, std::string& error) {
    error = "Luau runtime was not included in this build.";
    return false;
}
ScriptResult LuauPlaySession::start_script(const std::string&, const std::string&) {
    return {false, "Luau runtime was not included in this build."};
}
ScriptResult LuauPlaySession::step(double) {
    return {false, "Luau runtime was not included in this build."};
}
ScriptResult LuauPlaySession::fire_event(const std::string&, double) {
    return {false, "Luau runtime was not included in this build."};
}
ScriptResult LuauPlaySession::fire_event_instance(const std::string&, const std::string&) {
    return {false, "Luau runtime was not included in this build."};
}
bool LuauPlaySession::running() const { return false; }
void LuauPlaySession::stop() { impl_.reset(); }
bool LuauRuntime::available() { return false; }
ScriptResult LuauRuntime::execute(const std::string&, ATDocument&, int) const {
    return {false, "Luau runtime was not included in this build. Configure with ALTORIA_ENABLE_LUAU=ON and an Internet connection."};
}
ScriptResult LuauRuntime::execute(const std::string&, const ATDocument&, int) const {
    return {false, "Luau runtime was not included in this build. Configure with ALTORIA_ENABLE_LUAU=ON and an Internet connection."};
}
} // namespace altoria
#endif

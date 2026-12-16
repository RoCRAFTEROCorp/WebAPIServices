#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/godot.hpp>
#include <lua.h>
#include <lualib.h>
#include <Luau/Compiler.h>
#include <string>

using namespace godot;

class AltoriaLuauRuntime : public RefCounted {
    GDCLASS(AltoriaLuauRuntime, RefCounted)
protected:
    static void _bind_methods() {
        ClassDB::bind_method(D_METHOD("compile", "source"), &AltoriaLuauRuntime::compile);
        ClassDB::bind_method(D_METHOD("execute", "source"), &AltoriaLuauRuntime::execute);
    }
public:
    PackedByteArray compile(const String &source) {
        Luau::CompileOptions options;
        options.optimizationLevel = 1;
        options.debugLevel = 1;
        const std::string utf8 = source.utf8().get_data();
        const std::string bytecode = Luau::compile(utf8, options);
        PackedByteArray output;
        output.resize(static_cast<int64_t>(bytecode.size()));
        for (int64_t i = 0; i < static_cast<int64_t>(bytecode.size()); ++i)
            output.set(i, static_cast<uint8_t>(bytecode[static_cast<size_t>(i)]));
        return output;
    }

    Dictionary execute(const String &source) {
        Dictionary result;
        lua_State *state = luaL_newstate();
        if (!state) {
            result["ok"] = false;
            result["error"] = "Could not allocate Luau VM state";
            return result;
        }
        // Intentionally expose only deterministic language libraries. Scripts
        // cannot access OS, IO, package loading, debug hooks or filesystem APIs.
        luaL_openlibs(state);
        const char *blocked[] = {"io", "os", "debug", "package", "require", "dofile", "loadfile"};
        for (const char *name : blocked) {
            lua_pushnil(state);
            lua_setglobal(state, name);
        }
        const std::string utf8 = source.utf8().get_data();
        Luau::CompileOptions options;
        options.optimizationLevel = 1;
        options.debugLevel = 1;
        const std::string bytecode = Luau::compile(utf8, options);
        const int load_status = luau_load(state, "AltoriaScript", bytecode.data(), bytecode.size(), 0);
        if (load_status != 0) {
            result["ok"] = false;
            result["error"] = String(lua_tostring(state, -1) ? lua_tostring(state, -1) : "Luau compile/load error");
            lua_close(state);
            return result;
        }
        const int call_status = lua_pcall(state, 0, 0, 0);
        result["ok"] = call_status == 0;
        if (call_status != 0)
            result["error"] = String(lua_tostring(state, -1) ? lua_tostring(state, -1) : "Luau runtime error");
        lua_close(state);
        return result;
    }
};

static void initialize_altoria_luau(ModuleInitializationLevel level) {
    if (level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
    ClassDB::register_class<AltoriaLuauRuntime>();
}
static void uninitialize_altoria_luau(ModuleInitializationLevel) {}

extern "C" {
GDExtensionBool GDE_EXPORT altoria_luau_library_init(
    GDExtensionInterfaceGetProcAddress get_proc_address,
    const GDExtensionClassLibraryPtr library,
    GDExtensionInitialization *initialization) {
    GDExtensionBinding::InitObject init_obj(get_proc_address, library, initialization);
    init_obj.register_initializer(initialize_altoria_luau);
    init_obj.register_terminator(uninitialize_altoria_luau);
    init_obj.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return init_obj.init();
}
}

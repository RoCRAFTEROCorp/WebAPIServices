#include "core/datamodel/datamodel.hpp"
#include "physics/physics.hpp"
#include "engine/character.hpp"
#include "scripting/luau_runtime.hpp"

#include <cmath>
#include <iostream>
#include <string>

int main() {
    using namespace altoria;
    bool ok = true;

    ATDocument document = make_default_document("Engine Smoke Test");
    const Instance* workspace = find_service(document, "Workspace");
    if (!workspace) {
        std::cerr << "Workspace service missing\n";
        return 1;
    }

    Instance object;
    object.class_name = "Part";
    object.name = "RuntimeProbe";
    object.properties["anchored"] = "false";
    object.properties["size"] = "2,2,2";
    std::string error;
    if (!add_instance(document, object, workspace->id, error)) {
        std::cerr << "Could not add Part: " << error << '\n';
        return 1;
    }
    const std::string objectId = document.instances.back().id;
    if (!find_instance(document, objectId)) ok = false;

    auto physics = create_physics_world();
    if (!physics || !physics->init(PhysicsConfig{})) {
        std::cerr << "Physics backend could not initialize\n";
        ok = false;
    } else {
        RigidBodyDesc platform;
        platform.type = BodyType::Static;
        platform.shape = ShapeType::Box;
        platform.position = {0.0f, 1.5f, 0.0f};
        platform.half_extents = {5.0f, 0.5f, 5.0f};
        platform.use_gravity = false;
        physics->add_body(platform);

        RigidBodyDesc body;
        body.type = BodyType::Dynamic;
        body.shape = ShapeType::Box;
        body.position = {0.0f, 5.0f, 0.0f};
        body.half_extents = {0.5f, 0.5f, 0.5f};
        const BodyID id = physics->add_body(body);
        for (int i = 0; i < 600; ++i) physics->step(1.0f / 60.0f);
        const Transform settled = physics->get_transform(id);
        if (std::fabs(settled.position.y - 2.5f) > 0.08f) {
            std::cerr << "Dynamic box did not settle on the static platform: y="
                      << settled.position.y << '\n';
            ok = false;
        }
        RigidBodyDesc capsule;
        capsule.type = BodyType::Dynamic;
        capsule.shape = ShapeType::Capsule;
        capsule.position = {2.0f, 7.0f, 0.0f};
        capsule.radius = 0.35f;
        capsule.capsule_half_height = 0.65f;
        capsule.linear_damping = 0.1f;
        const BodyID capsuleId = physics->add_body(capsule);
        for (int i = 0; i < 600; ++i) physics->step(1.0f / 60.0f);
        const Transform capsuleSettled = physics->get_transform(capsuleId);
        if (std::fabs(capsuleSettled.position.y - 3.0f) > 0.12f) {
            std::cerr << "Dynamic capsule did not settle on platform: y=" << capsuleSettled.position.y << '\n';
            ok = false;
        }

        RigidBodyDesc zeroGravity;
        zeroGravity.type = BodyType::Dynamic;
        zeroGravity.position = {8.0f, 10.0f, 0.0f};
        zeroGravity.gravity_scale = 0.0f;
        const BodyID zeroGravityId = physics->add_body(zeroGravity);
        for (int i = 0; i < 120; ++i) physics->step(1.0f / 60.0f);
        const Transform zeroGravityTransform = physics->get_transform(zeroGravityId);
        if (std::fabs(zeroGravityTransform.position.y - 10.0f) > 0.02f) {
            std::cerr << "Physics gravity_scale=0 was not respected\n";
            ok = false;
        }
        physics->shutdown();
    }

    engine::CharacterController character;
    character.respawn(0.0f, 0.0f, 0.0f);
    engine::CharacterInput moveRight;
    moveRight.move_x = 1.0f;
    character.step(0.1f, moveRight, 0.0f);
    character.resolve_aabb(1.0f, 1.0f, 0.0f, 0.5f, 0.5f, 0.5f);
    if (character.motion().x > 0.101f || character.motion().velocity_x != 0.0f) {
        std::cerr << "Character capsule broad-phase collision did not stop movement\n";
        ok = false;
    }

    const bool luauAvailable = LuauRuntime::available();
    if (luauAvailable) {
        const std::string source =
            "local p = Instance.new('Part')\n"
            "p:SetProperty('Name', 'CreatedByLuau')\n"
            "p:SetProperty('Position', Vector3.new(3, 5, 7))\n"
            "p:SetAttribute('smoke', 'ok')\n"
            "local found = workspace:FindFirstChild('CreatedByLuau')\n"
            "assert(found ~= nil)\n"
            "assert(found:GetAttribute('smoke') == 'ok')\n"
            "local event = Instance.new('BindableEvent')\n"
            "local count = 0\n"
            "local connection = event:Connect(function(amount) count += amount end)\n"
            "event:Fire(3)\n"
            "connection:Disconnect()\n"
            "assert(connection.Connected == false)\n"
            "event:Fire(9)\n"
            "assert(count == 3)\n";
        const ScriptResult result = LuauRuntime{}.execute(source, document, 1000);
        if (!result.ok) {
            std::cerr << "Mutable Luau DataModel smoke test failed: " << result.output << '\n';
            ok = false;
        }
        bool found = false;
        for (const auto& instance : document.instances) {
            if (instance.name == "CreatedByLuau" && instance.transform[12] == 3.0f &&
                instance.transform[13] == 5.0f && instance.transform[14] == 7.0f &&
                instance.properties.count("attribute:smoke") &&
                instance.properties.at("attribute:smoke") == "ok") found = true;
        }
        if (!found) {
            std::cerr << "Luau changes were not applied to the document DataModel\n";
            ok = false;
        }
    } else {
        const ScriptResult result = LuauRuntime{}.execute("print('test')", document, 1000);
        if (result.ok || result.output.empty()) {
            std::cerr << "Unavailable Luau runtime did not report its missing dependency\n";
            ok = false;
        }
    }

    if (!ok) return 1;
    std::cout << "DataModel and physics smoke checks passed.\n";
    if (luauAvailable) std::cout << "Mutable Luau DataModel/event smoke test executed.\n";
    else std::cout << "Luau-disabled build correctly reported the missing VM dependency.\n";
    return 0;
}

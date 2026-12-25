#include "core/datamodel/datamodel.hpp"
#include "physics/physics.hpp"
#include "engine/character.hpp"
#include "engine/mesh.hpp"
#include "scripting/luau_runtime.hpp"

#include <cmath>
#include <cstring>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <vector>


namespace {
void append_u32_le(std::string& bytes, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8)
        bytes.push_back(static_cast<char>((value >> shift) & 0xffu));
}
void append_u16_le(std::string& bytes, std::uint16_t value) {
    bytes.push_back(static_cast<char>(value & 0xffu));
    bytes.push_back(static_cast<char>((value >> 8u) & 0xffu));
}
void append_f32_le(std::string& bytes, float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    append_u32_le(bytes, bits);
}
std::string wrap_glb(const std::string& json, const std::string& binary) {
    std::string paddedJson = json;
    while ((paddedJson.size() & 3u) != 0u) paddedJson.push_back(' ');
    std::string paddedBinary = binary;
    while ((paddedBinary.size() & 3u) != 0u) paddedBinary.push_back('\0');
    const std::uint32_t total = static_cast<std::uint32_t>(12u + 8u + paddedJson.size() + 8u + paddedBinary.size());
    std::string output;
    append_u32_le(output, 0x46546c67u);
    append_u32_le(output, 2u);
    append_u32_le(output, total);
    append_u32_le(output, static_cast<std::uint32_t>(paddedJson.size()));
    append_u32_le(output, 0x4e4f534au);
    output += paddedJson;
    append_u32_le(output, static_cast<std::uint32_t>(paddedBinary.size()));
    append_u32_le(output, 0x004e4942u);
    output += paddedBinary;
    return output;
}
}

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

    // Mesh pose evaluation: bind-pose node transforms, joint skinning and
    // glTF animation clips must all produce transformed CPU vertex buffers.
    {
        engine::MeshData skinned;
        skinned.vertices.resize(3);
        skinned.vertices[0].position[0] = 0.0f;
        skinned.vertices[1].position[0] = 1.0f;
        skinned.vertices[2].position[1] = 1.0f;
        for (auto& vertex : skinned.vertices) vertex.normal[2] = 1.0f;
        skinned.indices = {0, 1, 2};
        engine::MeshPrimitive primitive;
        primitive.index_count = 3;
        primitive.vertex_count = 3;
        primitive.skin_index = 0;
        primitive.node_index = 0;
        skinned.primitives.push_back(primitive);
        skinned.nodes.resize(2);
        skinned.nodes[0].mesh_index = 0;
        skinned.nodes[1].parent = 0;
        engine::MeshSkin skin;
        skin.joints = {1};
        engine::SkinMatrix inverseBind;
        inverseBind.values = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        skin.inverse_bind_matrices.push_back(inverseBind);
        skinned.skins.push_back(skin);
        skinned.influences.resize(3);
        for (auto& influence : skinned.influences) {
            influence.joints = {0,0,0,0};
            influence.weights = {1.0f,0.0f,0.0f,0.0f};
        }
        engine::MeshAnimation clip;
        clip.name = "MoveBone";
        clip.duration = 1.0f;
        engine::MeshAnimationTrack track;
        track.node_index = 1;
        track.path = engine::AnimationPath::Translation;
        track.value_width = 3;
        track.times = {0.0f, 1.0f};
        track.values = {{{0.0f,0.0f,0.0f,0.0f}}, {{2.0f,0.0f,0.0f,0.0f}}};
        clip.tracks.push_back(track);
        skinned.animations.push_back(clip);
        std::vector<engine::MeshVertex> pose;
        if (!engine::evaluate_mesh_animation(skinned, (std::numeric_limits<std::size_t>::max)(), 0.0f, pose, error) ||
            pose.size() != 3 || std::fabs(pose[0].position[0]) > 0.0001f) {
            std::cerr << "bind-pose skin evaluation failed: " << error << '\n';
            ok = false;
        }
        if (!engine::evaluate_mesh_animation(skinned, 0, 0.5f, pose, error) ||
            pose.size() != 3 || std::fabs(pose[0].position[0] - 1.0f) > 0.001f) {
            std::cerr << "animated joint skinning failed: " << error << '\n';
            ok = false;
        }
        engine::MeshVertex normalVertex;
        normalVertex.normal[0] = 0.70710678f;
        normalVertex.normal[1] = 0.70710678f;
        engine::JointInfluence normalInfluence;
        normalInfluence.joints = {0,0,0,0};
        normalInfluence.weights = {1,0,0,0};
        engine::SkinMatrix nonUniform;
        nonUniform.values = {2,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        std::vector<engine::MeshVertex> normalOutput;
        if (!engine::skin_vertices({normalVertex}, {normalInfluence}, {nonUniform}, normalOutput, error) ||
            normalOutput.size() != 1 || std::fabs(normalOutput[0].normal[0] - 0.4472136f) > 0.01f ||
            std::fabs(normalOutput[0].normal[1] - 0.8944272f) > 0.01f) {
            std::cerr << "skinned normals were not transformed by the inverse-transpose matrix: " << error << '\n';
            ok = false;
        }
        engine::MeshVertex eightWeightVertex;
        engine::JointInfluence eightWeightInfluence;
        eightWeightInfluence.joints = {0,1,0,1,0,1,0,1};
        eightWeightInfluence.weights.fill(0.125f);
        engine::SkinMatrix identityJoint;
        identityJoint.values = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        engine::SkinMatrix translatedJoint = identityJoint;
        translatedJoint.values[12] = 2.0f;
        std::vector<engine::MeshVertex> eightWeightOutput;
        if (!engine::skin_vertices({eightWeightVertex}, {eightWeightInfluence},
                                   {identityJoint, translatedJoint}, eightWeightOutput, error) ||
            eightWeightOutput.size() != 1 || std::fabs(eightWeightOutput[0].position[0] - 1.0f) > 0.001f) {
            std::cerr << "eight-influence skinning failed: " << error << '\n';
            ok = false;
        }

        engine::MeshData rigid;
        rigid.vertices.resize(3);
        rigid.vertices[0].position[0] = 1.0f;
        rigid.vertices[1].position[0] = 2.0f;
        rigid.vertices[2].position[1] = 1.0f;
        rigid.primitives.push_back(primitive);
        rigid.primitives[0].skin_index = -1;
        rigid.primitives[0].node_index = 0;
        rigid.nodes.resize(1);
        rigid.nodes[0].translation[0] = 3.0f;
        if (!engine::evaluate_mesh_animation(rigid, (std::numeric_limits<std::size_t>::max)(), 0.0f, pose, error) ||
            pose.size() != 3 || std::fabs(pose[0].position[0] - 4.0f) > 0.001f) {
            std::cerr << "static GLB node transform evaluation failed: " << error << '\n';
            ok = false;
        }

        engine::MeshAnimationTrack cubic;
        cubic.path = engine::AnimationPath::Translation;
        cubic.value_width = 3;
        cubic.cubic_spline = true;
        cubic.times = {0.0f, 1.0f};
        cubic.values = {{{0.0f,0.0f,0.0f,0.0f}}, {{1.0f,0.0f,0.0f,0.0f}}};
        cubic.in_tangents.resize(2);
        cubic.out_tangents.resize(2);
        engine::MeshAnimation cubicClip;
        cubicClip.duration = 1.0f;
        cubicClip.tracks.push_back(cubic);
        rigid.animations = {cubicClip};
        rigid.nodes[0].translation[0] = 0.0f;
        if (!engine::evaluate_mesh_animation(rigid, 0, 0.5f, pose, error) ||
            pose.size() != 3 || std::fabs(pose[0].position[0] - 1.5f) > 0.01f) {
            std::cerr << "CUBICSPLINE interpolation failed: " << error << '\n';
            ok = false;
        }
    }


    // GLB rigid meshes are imported in local space and receive the node
    // transform exactly once during evaluation.
    {
        std::string binary;
        const float positions[] = {1,0,0, 2,0,0, 1,1,0};
        for (float value : positions) append_f32_le(binary, value);
        for (std::uint16_t index : {std::uint16_t(0), std::uint16_t(1), std::uint16_t(2)}) append_u16_le(binary, index);
        while ((binary.size() & 3u) != 0u) binary.push_back('\0');
        const std::string json = R"JSON({
          "asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
          "nodes":[{"name":"RigidMesh","translation":[3,0,0],"mesh":0}],
          "meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],
          "buffers":[{"byteLength":44}],
          "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],
          "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]
        })JSON";
        engine::MeshData imported;
        std::string parseError;
        std::vector<engine::MeshVertex> pose;
        if (!engine::parse_glb(wrap_glb(json, binary), imported, parseError) ||
            imported.vertices.size() != 3 || std::fabs(imported.vertices[0].position[0] - 1.0f) > 0.001f ||
            !engine::evaluate_mesh_animation(imported, (std::numeric_limits<std::size_t>::max)(), 0.0f, pose, parseError) ||
            pose.size() != 3 || std::fabs(pose[0].position[0] - 4.0f) > 0.001f) {
            std::cerr << "GLB rigid node transform was skipped or applied twice: " << parseError << '\n';
            ok = false;
        }
    }

    // End-to-end GLB import regression: vertices must remain mesh-local,
    // then be transformed exactly once by the node hierarchy or joint palette.
    {
        std::string binary;
        const float positions[] = {1,0,0, 2,0,0, 1,1,0};
        for (float value : positions) append_f32_le(binary, value);
        for (int vertex = 0; vertex < 3; ++vertex)
            for (int component = 0; component < 4; ++component)
                binary.push_back(static_cast<char>(0));
        const float weights[] = {1,0,0,0, 1,0,0,0, 1,0,0,0};
        for (float value : weights) append_f32_le(binary, value);
        for (std::uint16_t index : {std::uint16_t(0), std::uint16_t(1), std::uint16_t(2)}) append_u16_le(binary, index);
        while ((binary.size() & 3u) != 0u) binary.push_back('\0');
        float inverseBind[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 5,0,0,1};
        for (float value : inverseBind) append_f32_le(binary, value);
        append_f32_le(binary, 0.0f);
        append_f32_le(binary, 1.0f);
        const float translations[] = {5,0,0, 7,0,0};
        for (float value : translations) append_f32_le(binary, value);
        const unsigned char pngSignature[] = {0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a};
        binary.append(reinterpret_cast<const char*>(pngSignature), sizeof(pngSignature));

        const std::string gltfJson = R"JSON({
          "asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],
          "nodes":[
            {"name":"AvatarBody","translation":[10,0,0],"mesh":0,"skin":0,"extras":{"altoriaRole":"fullbody"}},
            {"name":"RootJoint","translation":[5,0,0]}
          ],
          "meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2},"indices":3,"material":0}]}],
          "skins":[{"joints":[1],"inverseBindMatrices":4}],
          "animations":[{"name":"MoveRoot","samplers":[{"input":5,"output":6,"interpolation":"LINEAR"}],"channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}]}],
          "materials":[{"pbrMetallicRoughness":{"baseColorFactor":[0.2,0.3,0.4,1],"metallicFactor":0.65,"roughnessFactor":0.35,"baseColorTexture":{"index":0},"metallicRoughnessTexture":{"index":0}},"normalTexture":{"index":0,"scale":0.8},"occlusionTexture":{"index":0,"strength":0.75},"emissiveFactor":[0.1,0.2,0.3],"emissiveTexture":{"index":0}}],
          "images":[{"bufferView":7,"mimeType":"image/png"}],"textures":[{"source":0}],
          "buffers":[{"byteLength":208}],
          "bufferViews":[
            {"buffer":0,"byteOffset":0,"byteLength":36},
            {"buffer":0,"byteOffset":36,"byteLength":12},
            {"buffer":0,"byteOffset":48,"byteLength":48},
            {"buffer":0,"byteOffset":96,"byteLength":6},
            {"buffer":0,"byteOffset":104,"byteLength":64},
            {"buffer":0,"byteOffset":168,"byteLength":8},
            {"buffer":0,"byteOffset":176,"byteLength":24},
            {"buffer":0,"byteOffset":200,"byteLength":8}
          ],
          "accessors":[
            {"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
            {"bufferView":1,"componentType":5121,"count":3,"type":"VEC4"},
            {"bufferView":2,"componentType":5126,"count":3,"type":"VEC4"},
            {"bufferView":3,"componentType":5123,"count":3,"type":"SCALAR"},
            {"bufferView":4,"componentType":5126,"count":1,"type":"MAT4"},
            {"bufferView":5,"componentType":5126,"count":2,"type":"SCALAR"},
            {"bufferView":6,"componentType":5126,"count":2,"type":"VEC3"}
          ]
        })JSON";
        const std::string glb = wrap_glb(gltfJson, binary);
        engine::MeshData imported;
        std::string glbError;
        if (!engine::parse_glb(glb, imported, glbError) || imported.vertices.size() != 3 ||
            imported.asset_role != "fullbody" || imported.textures.size() != 1 || imported.materials.empty() ||
            imported.materials[0].base_color_texture != 0 || imported.materials[0].normal_texture != 0 ||
            std::fabs(imported.materials[0].metallic - 0.65f) > 0.001f ||
            std::fabs(imported.materials[0].normal_scale - 0.8f) > 0.001f ||
            std::fabs(imported.vertices[0].position[0] - 1.0f) > 0.001f) {
            std::cerr << "GLB skinned/PBR/role import failed: " << glbError << '\n';
            ok = false;
        } else {
            std::vector<engine::MeshVertex> pose;
            if (!engine::evaluate_mesh_animation(imported, (std::numeric_limits<std::size_t>::max)(), 0.0f, pose, glbError) ||
                pose.size() != 3 || std::fabs(pose[0].position[0] - 11.0f) > 0.01f) {
                std::cerr << "GLB skin bind pose was not evaluated in scene space: " << glbError << '\n';
                ok = false;
            }
            if (!engine::evaluate_mesh_animation(imported, 0, 0.5f, pose, glbError) ||
                pose.size() != 3 || std::fabs(pose[0].position[0] - 12.0f) > 0.01f) {
                std::cerr << "GLB skin animation produced an incorrect joint transform: " << glbError << '\n';
                ok = false;
            }
        }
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

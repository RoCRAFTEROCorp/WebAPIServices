#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace altoria::engine {

struct MeshVertex {
    float position[3]{};
    float normal[3]{};
    float uv[2]{};
};

struct JointInfluence {
    std::array<uint16_t, 8> joints{};
    std::array<float, 8> weights{1.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f,0.0f};
};

struct SkinMatrix { std::array<float,16> values{}; };

struct MeshTexture {
    std::string mime_type;
    std::vector<std::uint8_t> bytes;
};

struct MeshMaterial {
    std::string name;
    float base_color[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float emissive[3]{0.0f, 0.0f, 0.0f};
    float metallic = 0.0f;
    float roughness = 1.0f;
    int base_color_texture = -1;
    int metallic_roughness_texture = -1;
    int normal_texture = -1;
    int occlusion_texture = -1;
    int emissive_texture = -1;
    float normal_scale = 1.0f;
    float occlusion_strength = 1.0f;
    float alpha_cutoff = 0.5f;
    bool alpha_blend = false;
    bool alpha_mask = false;
    bool double_sided = false;
};

struct MeshPrimitive {
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    uint32_t material_index = 0;
    uint32_t first_vertex = 0;
    uint32_t vertex_count = 0;
    int32_t skin_index = -1;
    int32_t node_index = -1;
};

struct MeshNode {
    std::string name;
    int32_t parent = -1;
    int32_t mesh_index = -1;
    int32_t skin_index = -1;
    std::array<float, 3> translation{0.0f, 0.0f, 0.0f};
    std::array<float, 4> rotation{0.0f, 0.0f, 0.0f, 1.0f};
    std::array<float, 3> scale{1.0f, 1.0f, 1.0f};
    std::array<float, 16> local_matrix{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    std::array<float, 16> world_matrix{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    bool has_matrix = false;
};

struct MeshSkin {
    std::string name;
    std::vector<uint32_t> joints;
    std::vector<SkinMatrix> inverse_bind_matrices;
    int32_t skeleton_root = -1;
};

enum class AnimationPath : uint8_t { Translation, Rotation, Scale, Weights };
struct MeshAnimationTrack {
    uint32_t node_index = 0;
    AnimationPath path = AnimationPath::Translation;
    bool step_interpolation = false;
    bool cubic_spline = false;
    uint8_t value_width = 3;
    std::vector<float> times;
    std::vector<std::array<float, 4>> values;
    std::vector<std::array<float, 4>> in_tangents;
    std::vector<std::array<float, 4>> out_tangents;
};
struct MeshAnimation {
    std::string name;
    float duration = 0.0f;
    std::vector<MeshAnimationTrack> tracks;
};

struct MeshAttachment {
    std::string name;
    std::array<float, 3> translation{0.0f, 0.0f, 0.0f};
    std::array<float, 4> rotation{0.0f, 0.0f, 0.0f, 1.0f};
    std::array<float, 3> scale{1.0f, 1.0f, 1.0f};
    bool valid = false;
};

struct MeshData {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<JointInfluence> influences; // empty for an unskinned mesh; otherwise one entry per vertex
    std::vector<MeshMaterial> materials;
    std::vector<MeshTexture> textures;
    std::vector<MeshPrimitive> primitives;
    std::vector<MeshNode> nodes;
    std::vector<MeshSkin> skins;
    std::vector<MeshAnimation> animations;
    MeshAttachment attachment;
    std::string asset_role; // optional Altoria avatar role: fullbody, head, torso, accessory, layered_clothing, etc.
    float bounds_min[3]{};
    float bounds_max[3]{};
};

bool parse_obj(const std::string& source, MeshData& output, std::string& error,
               std::size_t max_vertices = 2'000'000);
bool parse_stl(const std::string& source, MeshData& output, std::string& error,
               std::size_t max_vertices = 2'000'000);
bool parse_ply_ascii(const std::string& source, MeshData& output, std::string& error,
                     std::size_t max_vertices = 2'000'000);
// Imports embedded glTF 2.0 binary geometry, PBR maps, node hierarchy, skins and animations.
bool parse_glb(const std::string& source, MeshData& output, std::string& error,
               std::size_t max_vertices = 2'000'000);
bool is_glb(const std::string& source);
bool encode_glb(const MeshData& mesh, std::string& output, std::string& error,
                const std::string& name = "Altoria Model",
                std::size_t max_bytes = 128u * 1024u * 1024u);
bool skin_vertices(const std::vector<MeshVertex>& source,
                   const std::vector<JointInfluence>& influences,
                   const std::vector<SkinMatrix>& palette,
                   std::vector<MeshVertex>& output, std::string& error);
// Evaluates one glTF animation clip and applies its node transforms and skin
// palettes on the CPU. Pass SIZE_MAX for the unanimated bind pose. The output
// preserves primitive/index layout and is in the mesh resource's local space.
bool evaluate_mesh_animation(const MeshData& mesh, std::size_t animation_index, float time_seconds,
                             std::vector<MeshVertex>& output, std::string& error);

} // namespace altoria::engine

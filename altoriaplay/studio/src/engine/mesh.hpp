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

struct MeshMaterial {
    std::string name;
    float base_color[4]{1.0f, 1.0f, 1.0f, 1.0f};
    float metallic = 0.0f;
    float roughness = 1.0f;
};

struct MeshPrimitive {
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    uint32_t material_index = 0;
};

struct MeshData {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<MeshMaterial> materials;
    std::vector<MeshPrimitive> primitives;
    float bounds_min[3]{};
    float bounds_max[3]{};
};

struct JointInfluence {
    std::array<uint16_t, 4> joints{};
    std::array<float, 4> weights{1.0f,0.0f,0.0f,0.0f};
};

struct SkinMatrix { std::array<float,16> values{}; };

// Parses Wavefront OBJ geometry (v/vt/vn, positive and negative face indices).
// Faces are triangulated as a fan; malformed and oversized meshes are rejected.
bool parse_obj(const std::string& source, MeshData& output, std::string& error,
               std::size_t max_vertices = 2'000'000);
// ASCII and binary STL, and ASCII PLY geometry import. All parsers enforce
// bounded geometry counts and reject non-finite or out-of-range values.
bool parse_stl(const std::string& source, MeshData& output, std::string& error,
               std::size_t max_vertices = 2'000'000);
bool parse_ply_ascii(const std::string& source, MeshData& output, std::string& error,
                     std::size_t max_vertices = 2'000'000);
// glTF 2.0 binary container (.glb). Imports triangle primitives, node transforms,
// normals, texture coordinates and metallic/roughness base-colour factors.
bool parse_glb(const std::string& source, MeshData& output, std::string& error,
               std::size_t max_vertices = 2'000'000);
bool is_glb(const std::string& source);
bool encode_glb(const MeshData& mesh, std::string& output, std::string& error,
                const std::string& name = "Altoria Model",
                std::size_t max_bytes = 128u * 1024u * 1024u);

// CPU reference skinning implementation. The same joint palette/weights can be
// uploaded to a GPU shader by a renderer; this is also useful for tests/tools.
bool skin_vertices(const std::vector<MeshVertex>& source,
                   const std::vector<JointInfluence>& influences,
                   const std::vector<SkinMatrix>& palette,
                   std::vector<MeshVertex>& output, std::string& error);

} // namespace altoria::engine

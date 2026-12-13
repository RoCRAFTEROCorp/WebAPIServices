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

struct MeshData {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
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

// CPU reference skinning implementation. The same joint palette/weights can be
// uploaded to a GPU shader by a renderer; this is also useful for tests/tools.
bool skin_vertices(const std::vector<MeshVertex>& source,
                   const std::vector<JointInfluence>& influences,
                   const std::vector<SkinMatrix>& palette,
                   std::vector<MeshVertex>& output, std::string& error);

} // namespace altoria::engine

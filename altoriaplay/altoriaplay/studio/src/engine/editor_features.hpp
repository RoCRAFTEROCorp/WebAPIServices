#pragma once

#include "formats/atpf.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace altoria::engine {

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Ray {
    Vec3 origin;
    Vec3 direction;
};

struct RayHit {
    std::string instance_id;
    float distance = 0.0f;
};

// Ray-vs-oriented-Part test. The instance transform is treated as an affine
// basis and the Part's size property supplies the local-space half extents.
bool ray_intersect_instance(const Ray& ray, const Instance& instance, float& distance);
std::vector<RayHit> ray_pick(const Ray& ray, const ATDocument& document,
                             float max_distance = 100000.0f);

class SelectionSet {
public:
    void clear();
    void set(const std::string& id);
    void toggle(const std::string& id);
    void add(const std::string& id);
    void remove(const std::string& id);
    bool contains(const std::string& id) const;
    const std::vector<std::string>& ids() const { return ids_; }
    void prune(const ATDocument& document);
private:
    std::vector<std::string> ids_;
};

struct SnapSettings {
    bool enabled = true;
    float move = 0.5f;
    float rotate_degrees = 15.0f;
    float scale = 0.25f;
};

float snap_value(float value, float increment);
Vec3 snap_vector(Vec3 value, float increment);
bool transform_selection(ATDocument& document, const SelectionSet& selection,
                         Vec3 translation, float yaw_radians, float scale_factor,
                         const SnapSettings& snap);

enum class AlignmentMode { Minimum, Center, Maximum };

// Model hierarchy operations preserve world-space transforms because the
// current DataModel stores transforms in world space rather than local space.
bool duplicate_selection(ATDocument& document, const SelectionSet& selection,
                         Vec3 offset, SelectionSet& duplicated, std::string& error);
bool group_selection(ATDocument& document, const SelectionSet& selection,
                     const std::string& group_name, std::string& group_id,
                     std::string& error);
bool ungroup_selection(ATDocument& document, const SelectionSet& selection,
                       SelectionSet& ungrouped, std::string& error);
bool align_selection(ATDocument& document, const SelectionSet& selection,
                     char axis, AlignmentMode mode, std::string& error);
bool set_selection_pivot(ATDocument& document, const SelectionSet& selection,
                         Vec3 world_pivot, std::string& error);
bool reset_selection_pivot(ATDocument& document, const SelectionSet& selection);

// Persistent heightfield data stored in a Terrain Instance's string properties.
class TerrainGrid {
public:
    static constexpr std::size_t kMaxDimension = 128;
    bool create(std::size_t width, std::size_t depth, float cell_size,
                float initial_height = 0.0f);
    bool valid() const;
    std::size_t width() const { return width_; }
    std::size_t depth() const { return depth_; }
    float cell_size() const { return cell_size_; }
    float height(std::size_t x, std::size_t z) const;
    const std::string& material(std::size_t x, std::size_t z) const;
    bool sculpt(float center_x, float center_z, float radius, float strength,
                const std::string& mode, float flatten_height = 0.0f);
    bool paint(float center_x, float center_z, float radius, const std::string& material);
    std::string encode_heights() const;
    std::string encode_materials() const;
    bool decode(const std::string& heights, const std::string& materials,
                std::string& error);
    void apply_to(Instance& terrain) const;
    static bool from_instance(const Instance& terrain, TerrainGrid& out,
                              std::string& error);
private:
    std::size_t index(std::size_t x, std::size_t z) const;
    std::size_t width_ = 0;
    std::size_t depth_ = 0;
    float cell_size_ = 4.0f;
    std::vector<float> heights_;
    std::vector<std::string> materials_;
};

} // namespace altoria::engine

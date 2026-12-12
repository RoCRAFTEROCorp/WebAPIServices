#include "physics/physics.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace altoria {
namespace {

struct Body {
    BodyID        id{};
    RigidBodyDesc desc{};
    Vec3          position{};
    Vec3          velocity{};
    float         inv_mass{};
    bool          is_static{};
};

class BuiltinPhysicsWorld final : public PhysicsWorld {
public:
    bool init(const PhysicsConfig& cfg) override {
        cfg_ = cfg;
        if (cfg_.fixed_step <= 0) cfg_.fixed_step = 1.0f / 60.0f;
        if (cfg_.substeps   <= 0) cfg_.substeps   = 1;
        return true;
    }

    BodyID add_body(const RigidBodyDesc& desc) override {
        Body b;
        b.id        = next_id_++;
        b.desc      = desc;
        b.position  = desc.position;
        b.velocity  = {0, 0, 0};
        b.is_static = (desc.type == BodyType::Static);
        b.inv_mass  = b.is_static ? 0.0f : (desc.mass > 0.0f ? 1.0f / desc.mass : 0.0f);
        bodies_[b.id] = b;
        return b.id;
    }

    void remove_body(BodyID id) override { bodies_.erase(id); }

    void step(float dt) override {
        if (dt <= 0) return;
        const float h = dt / static_cast<float>(cfg_.substeps);
        for (int i = 0; i < cfg_.substeps; ++i) step_once(h);
    }

    Transform get_transform(BodyID id) const override {
        auto it = bodies_.find(id);
        if (it == bodies_.end()) return {};
        Transform t;
        t.position = it->second.position;
        return t;
    }

    void apply_impulse(BodyID id, const Vec3& impulse) override {
        auto it = bodies_.find(id);
        if (it == bodies_.end() || it->second.is_static) return;
        it->second.velocity.x += impulse.x * it->second.inv_mass;
        it->second.velocity.y += impulse.y * it->second.inv_mass;
        it->second.velocity.z += impulse.z * it->second.inv_mass;
    }

    size_t      body_count()   const override { return bodies_.size(); }
    const char* backend_name() const override { return "Built-in"; }
    void        shutdown()           override { bodies_.clear(); }

private:
    void step_once(float h) {
        // 1. integrate
        for (auto& [id, b] : bodies_) {
            (void)id;
            if (b.is_static) continue;
            if (b.desc.use_gravity) {
                b.velocity.x += cfg_.gravity.x * h;
                b.velocity.y += cfg_.gravity.y * h;
                b.velocity.z += cfg_.gravity.z * h;
            }
            // light horizontal damping
            b.velocity.x *= 0.99f;
            b.velocity.z *= 0.99f;

            b.position.x += b.velocity.x * h;
            b.position.y += b.velocity.y * h;
            b.position.z += b.velocity.z * h;
        }

        // 2. ground plane at y = 0
        for (auto& [id, b] : bodies_) {
            (void)id;
            if (b.is_static) continue;
            const float rest_y = (b.desc.shape == ShapeType::Sphere)
                               ? b.desc.radius
                               : b.desc.half_extents.y;
            if (b.position.y < rest_y) {
                b.position.y = rest_y;
                if (b.velocity.y < 0) {
                    b.velocity.y = -b.velocity.y * b.desc.restitution;
                    b.velocity.x *= (1.0f - b.desc.friction * 0.5f);
                    b.velocity.z *= (1.0f - b.desc.friction * 0.5f);
                    if (std::fabs(b.velocity.y) < 0.05f) b.velocity.y = 0.0f;
                }
            }
        }

        // 3. dynamic↔dynamic collisions
        for (auto& [idA, a] : bodies_) {
            (void)idA;
            if (a.is_static) continue;
            for (auto& [idB, b] : bodies_) {
                if (a.id >= b.id) continue;
                if (b.is_static) continue;
                if (a.desc.shape == ShapeType::Sphere && b.desc.shape == ShapeType::Sphere) {
                    resolve_sphere_sphere(a, b);
                } else if (a.desc.shape == ShapeType::Box && b.desc.shape == ShapeType::Box) {
                    resolve_box_box(a, b);
                }
            }
        }
    }

    static void resolve_sphere_sphere(Body& a, Body& b) {
        const float dx = b.position.x - a.position.x;
        const float dy = b.position.y - a.position.y;
        const float dz = b.position.z - a.position.z;
        const float dist2 = dx*dx + dy*dy + dz*dz;
        const float rsum  = a.desc.radius + b.desc.radius;
        if (dist2 >= rsum * rsum || dist2 <= 1e-6f) return;

        const float dist = std::sqrt(dist2);
        const Vec3  n    {dx / dist, dy / dist, dz / dist};
        const float overlap = rsum - dist;

        const float total_inv = a.inv_mass + b.inv_mass;
        if (total_inv <= 0) return;

        // position correction
        const float corr_a = overlap * (a.inv_mass / total_inv);
        const float corr_b = overlap * (b.inv_mass / total_inv);
        a.position.x -= n.x * corr_a; a.position.y -= n.y * corr_a; a.position.z -= n.z * corr_a;
        b.position.x += n.x * corr_b; b.position.y += n.y * corr_b; b.position.z += n.z * corr_b;

        // velocity impulse
        const float rel_v = (b.velocity.x - a.velocity.x) * n.x
                          + (b.velocity.y - a.velocity.y) * n.y
                          + (b.velocity.z - a.velocity.z) * n.z;
        if (rel_v > 0) return;                       // separating
        const float e = std::min(a.desc.restitution, b.desc.restitution);
        const float j = -(1.0f + e) * rel_v / total_inv;
        a.velocity.x -= j * n.x * a.inv_mass; a.velocity.y -= j * n.y * a.inv_mass; a.velocity.z -= j * n.z * a.inv_mass;
        b.velocity.x += j * n.x * b.inv_mass; b.velocity.y += j * n.y * b.inv_mass; b.velocity.z += j * n.z * b.inv_mass;
    }

    static void resolve_box_box(Body& a, Body& b) {
        const float dx = b.position.x - a.position.x;
        const float dy = b.position.y - a.position.y;
        const float dz = b.position.z - a.position.z;
        const float ox = a.desc.half_extents.x + b.desc.half_extents.x - std::fabs(dx);
        const float oy = a.desc.half_extents.y + b.desc.half_extents.y - std::fabs(dy);
        const float oz = a.desc.half_extents.z + b.desc.half_extents.z - std::fabs(dz);
        if (ox <= 0 || oy <= 0 || oz <= 0) return;

        float  min_pen; int axis;
        if      (ox < oy && ox < oz) { min_pen = ox; axis = 0; }
        else if (oy < oz)            { min_pen = oy; axis = 1; }
        else                         { min_pen = oz; axis = 2; }

        const float total_inv = a.inv_mass + b.inv_mass;
        if (total_inv <= 0) return;

        float sign = 1.0f;
        if (axis == 0) sign = dx < 0 ? -1.0f : 1.0f;
        if (axis == 1) sign = dy < 0 ? -1.0f : 1.0f;
        if (axis == 2) sign = dz < 0 ? -1.0f : 1.0f;

        // position correction on least-penetration axis
        const float corr_a = sign * min_pen * (a.inv_mass / total_inv);
        const float corr_b = sign * min_pen * (b.inv_mass / total_inv);
        if (axis == 0) { a.position.x -= corr_a; b.position.x += corr_b; }
        if (axis == 1) { a.position.y -= corr_a; b.position.y += corr_b; }
        if (axis == 2) { a.position.z -= corr_a; b.position.z += corr_b; }

        // velocity impulse if approaching
        float rel_v = 0.0f;
        if (axis == 0) rel_v = b.velocity.x - a.velocity.x;
        if (axis == 1) rel_v = b.velocity.y - a.velocity.y;
        if (axis == 2) rel_v = b.velocity.z - a.velocity.z;
        if (sign * rel_v > 0) return;                // separating

        const float e = std::min(a.desc.restitution, b.desc.restitution);
        const float j = -(1.0f + e) * rel_v / total_inv;
        if (axis == 0) { a.velocity.x -= j * a.inv_mass; b.velocity.x += j * b.inv_mass; }
        if (axis == 1) { a.velocity.y -= j * a.inv_mass; b.velocity.y += j * b.inv_mass; }
        if (axis == 2) { a.velocity.z -= j * a.inv_mass; b.velocity.z += j * b.inv_mass; }
    }

    PhysicsConfig cfg_{};
    BodyID next_id_ = 1;
    std::unordered_map<BodyID, Body> bodies_;
};

} // namespace

std::unique_ptr<PhysicsWorld> create_physics_world() {
#ifdef ALTORIA_HAS_JOLT
    if (auto jolt = create_jolt_physics_world()) return jolt;
#endif
    return std::make_unique<BuiltinPhysicsWorld>();
}

#ifndef ALTORIA_HAS_JOLT
std::unique_ptr<PhysicsWorld> create_jolt_physics_world() { return nullptr; }
#endif

} // namespace altoria
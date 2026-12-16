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
        if (!std::isfinite(cfg_.fixed_step) || cfg_.fixed_step <= 0.0f) cfg_.fixed_step = 1.0f / 60.0f;
        cfg_.fixed_step = std::clamp(cfg_.fixed_step, 1.0f / 240.0f, 1.0f / 10.0f);
        cfg_.substeps = std::clamp(cfg_.substeps, 1, 8);
        cfg_.max_catchup_steps = std::clamp(cfg_.max_catchup_steps, 1, 16);
        if (!std::isfinite(cfg_.gravity.x)) cfg_.gravity.x = 0.0f;
        if (!std::isfinite(cfg_.gravity.y)) cfg_.gravity.y = -9.81f;
        if (!std::isfinite(cfg_.gravity.z)) cfg_.gravity.z = 0.0f;
        accumulator_ = 0.0f;
        return true;
    }

    BodyID add_body(const RigidBodyDesc& desc) override {
        Body b;
        if (!std::isfinite(desc.position.x) || !std::isfinite(desc.position.y) ||
            !std::isfinite(desc.position.z)) return kInvalidBody;
        b.id = next_id_++;
        b.desc = desc;
        b.desc.mass = std::isfinite(desc.mass) ? std::clamp(desc.mass, 0.001f, 1000000.0f) : 1.0f;
        b.desc.radius = std::isfinite(desc.radius) ? std::clamp(desc.radius, 0.01f, 10000.0f) : 0.5f;
        b.desc.capsule_half_height = std::isfinite(desc.capsule_half_height)
            ? std::clamp(desc.capsule_half_height, 0.0f, 10000.0f) : 0.5f;
        b.desc.half_extents.x = std::isfinite(desc.half_extents.x) ? std::clamp(std::fabs(desc.half_extents.x), 0.01f, 10000.0f) : 0.5f;
        b.desc.half_extents.y = std::isfinite(desc.half_extents.y) ? std::clamp(std::fabs(desc.half_extents.y), 0.01f, 10000.0f) : 0.5f;
        b.desc.half_extents.z = std::isfinite(desc.half_extents.z) ? std::clamp(std::fabs(desc.half_extents.z), 0.01f, 10000.0f) : 0.5f;
        b.desc.restitution = std::isfinite(desc.restitution) ? std::clamp(desc.restitution, 0.0f, 1.0f) : 0.2f;
        b.desc.friction = std::isfinite(desc.friction) ? std::clamp(desc.friction, 0.0f, 1.0f) : 0.5f;
        b.desc.linear_damping = std::isfinite(desc.linear_damping) ? std::clamp(desc.linear_damping, 0.0f, 20.0f) : 0.05f;
        b.desc.angular_damping = std::isfinite(desc.angular_damping) ? std::clamp(desc.angular_damping, 0.0f, 20.0f) : 0.05f;
        b.desc.gravity_scale = std::isfinite(desc.gravity_scale) ? std::clamp(desc.gravity_scale, -10.0f, 10.0f) : 1.0f;
        b.position = desc.position;
        b.velocity = {0, 0, 0};
        b.is_static = (desc.type == BodyType::Static);
        b.inv_mass = b.is_static ? 0.0f : 1.0f / b.desc.mass;
        bodies_[b.id] = b;
        return b.id;
    }

    void remove_body(BodyID id) override { bodies_.erase(id); }

    void step(float dt) override {
        if (!std::isfinite(dt) || dt <= 0.0f) return;
        accumulator_ = std::min(accumulator_ + std::min(dt, 0.25f),
                                cfg_.fixed_step * static_cast<float>(cfg_.max_catchup_steps));
        int steps = 0;
        while (accumulator_ >= cfg_.fixed_step && steps < cfg_.max_catchup_steps) {
            const float h = cfg_.fixed_step / static_cast<float>(cfg_.substeps);
            for (int i = 0; i < cfg_.substeps; ++i) step_once(h);
            accumulator_ -= cfg_.fixed_step;
            ++steps;
        }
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
    void        shutdown()           override { bodies_.clear(); accumulator_ = 0.0f; }

private:
    void step_once(float h) {
        // 1. integrate
        for (auto& [id, b] : bodies_) {
            (void)id;
            if (b.is_static) continue;
            if (b.desc.use_gravity) {
                b.velocity.x += cfg_.gravity.x * b.desc.gravity_scale * h;
                b.velocity.y += cfg_.gravity.y * b.desc.gravity_scale * h;
                b.velocity.z += cfg_.gravity.z * b.desc.gravity_scale * h;
            }
            const float damping = std::exp(-b.desc.linear_damping * h);
            b.velocity.x *= damping;
            b.velocity.y *= damping;
            b.velocity.z *= damping;

            b.position.x += b.velocity.x * h;
            b.position.y += b.velocity.y * h;
            b.position.z += b.velocity.z * h;
        }

        // 2. ground plane at y = 0
        for (auto& [id, b] : bodies_) {
            (void)id;
            if (b.is_static) continue;
            const float rest_y = b.desc.shape == ShapeType::Sphere ? b.desc.radius
                : b.desc.shape == ShapeType::Capsule ? b.desc.radius + b.desc.capsule_half_height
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

        // Broadly phase all body pairs: anchored parts now collide with moving parts
        // as well as dynamic bodies colliding with each other. The built-in backend
        // uses axis-aligned bounds; Jolt provides oriented/continuous collision.
        for (auto& [idA, a] : bodies_) {
            (void)idA;
            for (auto& [idB, b] : bodies_) {
                if (a.id >= b.id || (a.is_static && b.is_static)) continue;
                resolve_aabb(a, b, collision_extents(a), collision_extents(b));
            }
        }
    }

    static Vec3 collision_extents(const Body& body) {
        if (body.desc.shape == ShapeType::Sphere) {
            const float radius = std::max(0.01f, body.desc.radius);
            return {radius, radius, radius};
        }
        if (body.desc.shape == ShapeType::Capsule) {
            const float radius = std::max(0.01f, body.desc.radius);
            return {radius, radius + std::max(0.0f, body.desc.capsule_half_height), radius};
        }
        return {std::max(0.01f, body.desc.half_extents.x),
                std::max(0.01f, body.desc.half_extents.y),
                std::max(0.01f, body.desc.half_extents.z)};
    }

    static void resolve_aabb(Body& a, Body& b, const Vec3& ea, const Vec3& eb) {
        const float dx = b.position.x - a.position.x;
        const float dy = b.position.y - a.position.y;
        const float dz = b.position.z - a.position.z;
        const float ox = ea.x + eb.x - std::fabs(dx);
        const float oy = ea.y + eb.y - std::fabs(dy);
        const float oz = ea.z + eb.z - std::fabs(dz);
        if (ox <= 0 || oy <= 0 || oz <= 0) return;

        float penetration = ox;
        int axis = 0;
        if (oy < penetration) { penetration = oy; axis = 1; }
        if (oz < penetration) { penetration = oz; axis = 2; }
        const float total_inv = a.inv_mass + b.inv_mass;
        if (total_inv <= 0) return;

        const float delta = axis == 0 ? dx : axis == 1 ? dy : dz;
        const float normalSign = delta < 0 ? -1.0f : 1.0f;
        const float correctionA = penetration * (a.inv_mass / total_inv);
        const float correctionB = penetration * (b.inv_mass / total_inv);
        if (axis == 0) { a.position.x -= normalSign * correctionA; b.position.x += normalSign * correctionB; }
        if (axis == 1) { a.position.y -= normalSign * correctionA; b.position.y += normalSign * correctionB; }
        if (axis == 2) { a.position.z -= normalSign * correctionA; b.position.z += normalSign * correctionB; }

        float relativeVelocity = axis == 0 ? b.velocity.x - a.velocity.x :
                                 axis == 1 ? b.velocity.y - a.velocity.y : b.velocity.z - a.velocity.z;
        if (normalSign * relativeVelocity > 0) return;
        const float restitution = std::min(a.desc.restitution, b.desc.restitution);
        const float impulse = -(1.0f + restitution) * relativeVelocity * normalSign / total_inv;
        if (axis == 0) { a.velocity.x -= impulse * normalSign * a.inv_mass; b.velocity.x += impulse * normalSign * b.inv_mass; }
        if (axis == 1) { a.velocity.y -= impulse * normalSign * a.inv_mass; b.velocity.y += impulse * normalSign * b.inv_mass; }
        if (axis == 2) { a.velocity.z -= impulse * normalSign * a.inv_mass; b.velocity.z += impulse * normalSign * b.inv_mass; }
    }

    PhysicsConfig cfg_{};
    float accumulator_ = 0.0f;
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
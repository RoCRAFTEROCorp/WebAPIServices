#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace altoria {

using BodyID = uint64_t;
constexpr BodyID kInvalidBody = 0;

enum class BodyType  { Static, Dynamic };
enum class ShapeType { Sphere, Box, Capsule };

struct Vec3 { float x = 0, y = 0, z = 0; };

struct Transform {
    Vec3 position{};
    Vec3 rotation{};          // euler radians
    Vec3 scale{1, 1, 1};
};

struct RigidBodyDesc {
    BodyType  type   = BodyType::Dynamic;
    ShapeType shape  = ShapeType::Box;
    Vec3      position{};
    Vec3      half_extents{0.5f, 0.5f, 0.5f};   // for Box
    float     radius       = 0.5f;              // for Sphere
    float     mass         = 1.0f;
    float     restitution  = 0.2f;
    float     friction     = 0.5f;
    bool      use_gravity  = true;
    // Capsule is aligned to the Y axis; half_height is the cylindrical section,
    // excluding the hemispherical caps.
    float     capsule_half_height = 0.5f;
    float     linear_damping = 0.05f;
    float     angular_damping = 0.05f;
    float     gravity_scale = 1.0f;
};

struct PhysicsConfig {
    Vec3  gravity    {0, -9.81f, 0};
    float fixed_step = 1.0f / 60.0f;
    int   substeps   = 1;
    int   max_catchup_steps = 8;
};

class PhysicsWorld {
public:
    virtual ~PhysicsWorld() = default;

    virtual bool      init(const PhysicsConfig& cfg)                = 0;
    virtual BodyID    add_body(const RigidBodyDesc& desc)           = 0;
    virtual void      remove_body(BodyID id)                        = 0;
    virtual void      step(float dt)                                = 0;
    virtual Transform get_transform(BodyID id) const                = 0;
    virtual void      apply_impulse(BodyID id, const Vec3& impulse) = 0;
    virtual size_t    body_count() const                            = 0;
    virtual const char* backend_name() const                        = 0;
    virtual void      shutdown()                                    = 0;
};

// Tries Jolt first (if compiled in), else returns the built-in world.
std::unique_ptr<PhysicsWorld> create_physics_world();
std::unique_ptr<PhysicsWorld> create_jolt_physics_world();   // nullptr if unavailable

} // namespace altoria
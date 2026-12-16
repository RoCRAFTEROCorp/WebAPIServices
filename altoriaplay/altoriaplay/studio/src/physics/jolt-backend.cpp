#include "physics/physics.hpp"
#ifdef ALTORIA_HAS_JOLT

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <unordered_map>
#include <thread>
#include <algorithm>
#include <cmath>

namespace altoria {
namespace {

// Layer setup (matches Jolt's recommended tutorial pattern)
namespace Layers {
    static constexpr JPH::ObjectLayer NON_MOVING = 0;
    static constexpr JPH::ObjectLayer MOVING     = 1;
    static constexpr JPH::ObjectLayer COUNT      = 2;
}
namespace BPLayers {
    static constexpr JPH::BroadPhaseLayer NON_MOVING{0};
    static constexpr JPH::BroadPhaseLayer MOVING{1};
    static constexpr unsigned int COUNT = 2;
}

class JoltWorld final : public PhysicsWorld {
public:
    bool init(const PhysicsConfig& cfg) override {
        JPH::RegisterDefaultAllocator();
        if (!JPH::Factory::sInstance) {
            JPH::Factory::sInstance = new JPH::Factory();
            JPH::RegisterTypes();
        }

        cfg_ = cfg;
        if (!std::isfinite(cfg_.fixed_step) || cfg_.fixed_step <= 0.0f)
            cfg_.fixed_step = 1.0f / 60.0f;
        cfg_.fixed_step = std::clamp(cfg_.fixed_step, 1.0f / 240.0f, 1.0f / 10.0f);
        cfg_.substeps = std::clamp(cfg_.substeps, 1, 8);
        accumulator_ = 0.0f;
        temp_allocator_ = std::make_unique<JPH::TempAllocatorImpl>(10 * 1024 * 1024);
        const unsigned int hardwareThreads = std::thread::hardware_concurrency();
        const int workerThreads = static_cast<int>(std::max(1u, hardwareThreads > 1 ? hardwareThreads - 1 : 1u));
        job_system_ = std::make_unique<JPH::JobSystemThreadPool>(
            JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, workerThreads);

        bp_layer_iface_   = std::make_unique<JPH::BroadPhaseLayerInterfaceTable>(Layers::COUNT, BPLayers::COUNT);
        bp_layer_iface_->MapObjectToBroadPhaseLayer(Layers::NON_MOVING, BPLayers::NON_MOVING);
        bp_layer_iface_->MapObjectToBroadPhaseLayer(Layers::MOVING,     BPLayers::MOVING);

        // Jolt 5.x requires the ObjectLayerPairFilter as the third argument
        // and the number of object layers as the fourth argument. Construct
        // the pair filter first because ObjectVsBroadPhaseLayerFilterTable
        // builds its lookup table from it during construction.
        obj_pair_filter_ = std::make_unique<JPH::ObjectLayerPairFilterTable>(Layers::COUNT);
        obj_pair_filter_->EnableCollision(Layers::NON_MOVING, Layers::MOVING);
        obj_pair_filter_->EnableCollision(Layers::MOVING,     Layers::MOVING);

        obj_vs_bp_ = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(
            *bp_layer_iface_, BPLayers::COUNT, *obj_pair_filter_, Layers::COUNT);

        system_ = std::make_unique<JPH::PhysicsSystem>();
        system_->Init(1024, 0, 1024, 1024,
                      *bp_layer_iface_, *obj_vs_bp_, *obj_pair_filter_);
        system_->SetGravity(JPH::Vec3(cfg.gravity.x, cfg.gravity.y, cfg.gravity.z));
        body_iface_ = &system_->GetBodyInterface();
        return true;
    }

    BodyID add_body(const RigidBodyDesc& input) override {
        if (!body_iface_ || !std::isfinite(input.position.x) || !std::isfinite(input.position.y) ||
            !std::isfinite(input.position.z)) return kInvalidBody;
        RigidBodyDesc d = input;
        d.mass = std::isfinite(d.mass) ? std::clamp(d.mass, 0.001f, 1000000.0f) : 1.0f;
        d.radius = std::isfinite(d.radius) ? std::clamp(d.radius, 0.01f, 10000.0f) : 0.5f;
        d.half_extents.x = std::isfinite(d.half_extents.x) ? std::clamp(std::fabs(d.half_extents.x), 0.01f, 10000.0f) : 0.5f;
        d.half_extents.y = std::isfinite(d.half_extents.y) ? std::clamp(std::fabs(d.half_extents.y), 0.01f, 10000.0f) : 0.5f;
        d.half_extents.z = std::isfinite(d.half_extents.z) ? std::clamp(std::fabs(d.half_extents.z), 0.01f, 10000.0f) : 0.5f;
        d.restitution = std::isfinite(d.restitution) ? std::clamp(d.restitution, 0.0f, 1.0f) : 0.2f;
        d.friction = std::isfinite(d.friction) ? std::clamp(d.friction, 0.0f, 1.0f) : 0.5f;
        d.capsule_half_height = std::isfinite(d.capsule_half_height) ? std::clamp(d.capsule_half_height, 0.0f, 10000.0f) : 0.5f;
        d.linear_damping = std::isfinite(d.linear_damping) ? std::clamp(d.linear_damping, 0.0f, 20.0f) : 0.05f;
        d.angular_damping = std::isfinite(d.angular_damping) ? std::clamp(d.angular_damping, 0.0f, 20.0f) : 0.05f;
        d.gravity_scale = std::isfinite(d.gravity_scale) ? std::clamp(d.gravity_scale, -10.0f, 10.0f) : 1.0f;
        JPH::ShapeRefC shape;
        if (d.shape == ShapeType::Sphere) {
            JPH::SphereShapeSettings settings(d.radius);
            auto result = settings.Create();
            if (result.HasError()) return kInvalidBody;
            shape = result.Get();
        } else if (d.shape == ShapeType::Capsule) {
            JPH::CapsuleShapeSettings settings(d.capsule_half_height, d.radius);
            auto result = settings.Create();
            if (result.HasError()) return kInvalidBody;
            shape = result.Get();
        } else {
            JPH::BoxShapeSettings settings(JPH::Vec3(d.half_extents.x, d.half_extents.y, d.half_extents.z));
            auto result = settings.Create();
            if (result.HasError()) return kInvalidBody;
            shape = result.Get();
        }
        const JPH::EMotionType mt = (d.type == BodyType::Static) ? JPH::EMotionType::Static
                                                                 : JPH::EMotionType::Dynamic;
        const JPH::ObjectLayer layer = (d.type == BodyType::Static) ? Layers::NON_MOVING : Layers::MOVING;
        JPH::BodyCreationSettings bcs(shape, JPH::RVec3(d.position.x, d.position.y, d.position.z),
                                      JPH::Quat::sIdentity(), mt, layer);
        bcs.mRestitution = d.restitution;
        bcs.mFriction = d.friction;
        bcs.mGravityFactor = d.use_gravity ? d.gravity_scale : 0.0f;
        bcs.mLinearDamping = d.linear_damping;
        bcs.mAngularDamping = d.angular_damping;
        if (mt == JPH::EMotionType::Dynamic) {
            bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            bcs.mMassPropertiesOverride.mMass = d.mass;
        }
        const JPH::BodyID id = body_iface_->CreateAndAddBody(bcs, JPH::EActivation::Activate);
        const BodyID out = id.GetIndexAndSequenceNumber();
        map_[out] = id;
        return out;
    }

    void remove_body(BodyID id) override {
        auto it = map_.find(id);
        if (it == map_.end()) return;
        body_iface_->RemoveBody(it->second);
        body_iface_->DestroyBody(it->second);
        map_.erase(it);
    }

    void step(float dt) override {
        if (!system_ || !temp_allocator_ || !job_system_ || !std::isfinite(dt) || dt <= 0.0f) return;
        // Fixed-step simulation avoids frame-rate-dependent physics and caps catch-up
        // work after stalls so a server cannot spiral into an unbounded update loop.
        accumulator_ = std::min(accumulator_ + std::min(dt, 0.25f), cfg_.fixed_step * 8.0f);
        int steps = 0;
        while (accumulator_ >= cfg_.fixed_step && steps < 8) {
            system_->Update(cfg_.fixed_step, cfg_.substeps, temp_allocator_.get(), job_system_.get());
            accumulator_ -= cfg_.fixed_step;
            ++steps;
        }
    }

    Transform get_transform(BodyID id) const override {
        auto it = map_.find(id);
        if (it == map_.end()) return {};
        const JPH::RVec3 p = body_iface_->GetPosition(it->second);
        Transform t;
        t.position = { (float)p.GetX(), (float)p.GetY(), (float)p.GetZ() };
        return t;
    }

    void apply_impulse(BodyID id, const Vec3& imp) override {
        auto it = map_.find(id);
        if (it == map_.end()) return;
        body_iface_->AddImpulse(it->second, JPH::Vec3(imp.x, imp.y, imp.z));
    }

    size_t      body_count()   const override { return map_.size(); }
    const char* backend_name() const override { return "Jolt"; }

    void shutdown() override {
        map_.clear();
        body_iface_ = nullptr;
        accumulator_ = 0.0f;
        system_.reset();
        obj_pair_filter_.reset();
        obj_vs_bp_.reset();
        bp_layer_iface_.reset();
        job_system_.reset();
        temp_allocator_.reset();
    }

private:
    PhysicsConfig cfg_{};
    float accumulator_ = 0.0f;
    std::unordered_map<BodyID, JPH::BodyID> map_;
    std::unique_ptr<JPH::TempAllocatorImpl>        temp_allocator_;
    std::unique_ptr<JPH::JobSystemThreadPool>      job_system_;
    std::unique_ptr<JPH::BroadPhaseLayerInterfaceTable> bp_layer_iface_;
    std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable> obj_vs_bp_;
    std::unique_ptr<JPH::ObjectLayerPairFilterTable>        obj_pair_filter_;
    std::unique_ptr<JPH::PhysicsSystem>            system_;
    JPH::BodyInterface*                            body_iface_ = nullptr;
};

} // namespace

std::unique_ptr<PhysicsWorld> create_jolt_physics_world() {
    auto w = std::make_unique<JoltWorld>();
    PhysicsConfig probe;
    if (!w->init(probe)) { w->shutdown(); return nullptr; }
    w->shutdown();     // caller will re-init
    return std::make_unique<JoltWorld>();
}

} // namespace altoria
#else
namespace altoria { std::unique_ptr<PhysicsWorld> create_jolt_physics_world() { return nullptr; } }
#endif
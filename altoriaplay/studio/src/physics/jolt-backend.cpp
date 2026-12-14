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
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <algorithm>
#include <unordered_map>
#include <thread>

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

        temp_allocator_ = std::make_unique<JPH::TempAllocatorImpl>(10 * 1024 * 1024);
        const unsigned int hardware_threads = std::thread::hardware_concurrency();
        const int worker_threads = static_cast<int>(hardware_threads > 1 ? hardware_threads - 1 : 1);
        job_system_ = std::make_unique<JPH::JobSystemThreadPool>(
            JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, worker_threads);

        bp_layer_iface_   = std::make_unique<JPH::BroadPhaseLayerInterfaceTable>(Layers::COUNT, BPLayers::COUNT);
        bp_layer_iface_->MapObjectToBroadPhaseLayer(Layers::NON_MOVING, BPLayers::NON_MOVING);
        bp_layer_iface_->MapObjectToBroadPhaseLayer(Layers::MOVING,     BPLayers::MOVING);

        // Build the object-layer pair rules first. Jolt 5.7.0 requires this
        // filter as the third argument when constructing the broad-phase table.
        obj_pair_filter_ = std::make_unique<JPH::ObjectLayerPairFilterTable>(Layers::COUNT);
        obj_pair_filter_->EnableCollision(Layers::NON_MOVING, Layers::MOVING);
        obj_pair_filter_->EnableCollision(Layers::MOVING,     Layers::MOVING);

        obj_vs_bp_ = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(
            *bp_layer_iface_,
            BPLayers::COUNT,
            *obj_pair_filter_,
            Layers::COUNT);

        system_ = std::make_unique<JPH::PhysicsSystem>();
        system_->Init(1024, 0, 1024, 1024,
                      *bp_layer_iface_, *obj_vs_bp_, *obj_pair_filter_);
        system_->SetGravity(JPH::Vec3(cfg.gravity.x, cfg.gravity.y, cfg.gravity.z));
        body_iface_ = &system_->GetBodyInterface();
        return true;
    }

    BodyID add_body(const RigidBodyDesc& d) override {
        JPH::ShapeRefC shape;
        if (d.shape == ShapeType::Sphere) {
            JPH::SphereShapeSettings s(d.radius);
            shape = s.Create().Get();
        } else {
            JPH::BoxShapeSettings s(JPH::Vec3(d.half_extents.x, d.half_extents.y, d.half_extents.z));
            shape = s.Create().Get();
        }
        const JPH::EMotionType mt = (d.type == BodyType::Static) ? JPH::EMotionType::Static
                                                                 : JPH::EMotionType::Dynamic;
        const JPH::ObjectLayer layer = (d.type == BodyType::Static) ? Layers::NON_MOVING : Layers::MOVING;
        JPH::BodyCreationSettings bcs(shape, JPH::RVec3(d.position.x, d.position.y, d.position.z),
                                      JPH::Quat::sIdentity(), mt, layer);
        bcs.mRestitution = d.restitution;
        bcs.mFriction    = d.friction;
        bcs.mGravityFactor = d.use_gravity ? 1.0f : 0.0f;
        if (mt == JPH::EMotionType::Dynamic) {
            bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            bcs.mMassPropertiesOverride.mMass = std::max(0.001f, d.mass);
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
        system_->Update(dt, 1, temp_allocator_.get(), job_system_.get());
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
        system_.reset();
        obj_vs_bp_.reset();
        obj_pair_filter_.reset();
        bp_layer_iface_.reset();
        job_system_.reset();
        temp_allocator_.reset();
    }

private:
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
    // Verify that the linked Jolt runtime can initialize before advertising it
    // as the selected backend. The caller initializes the returned world again
    // with its actual PhysicsConfig.
    auto probe = std::make_unique<JoltWorld>();
    if (!probe->init(PhysicsConfig{})) {
        probe->shutdown();
        return nullptr;
    }
    probe->shutdown();
    return std::make_unique<JoltWorld>();
}

} // namespace altoria
#else
namespace altoria { std::unique_ptr<PhysicsWorld> create_jolt_physics_world() { return nullptr; } }
#endif
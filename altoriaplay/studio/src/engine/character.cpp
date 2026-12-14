#include "engine/character.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace altoria::engine {

void CharacterController::configure(float walk_speed, float jump_power, float max_health) {
    if (std::isfinite(walk_speed)) walk_speed_ = std::clamp(walk_speed, 0.0f, 100.0f);
    if (std::isfinite(jump_power)) jump_power_ = std::clamp(jump_power, 0.0f, 200.0f);
    if (std::isfinite(max_health)) max_health_ = std::clamp(max_health, 1.0f, 100000.0f);
    health_ = std::clamp(health_, 0.0f, max_health_);
}

void CharacterController::configure_movement(float acceleration, float air_control,
                                               float gravity, float sprint_multiplier) {
    if (std::isfinite(acceleration)) acceleration_ = std::clamp(acceleration, 1.0f, 500.0f);
    if (std::isfinite(air_control)) air_control_ = std::clamp(air_control, 0.0f, 1.0f);
    if (std::isfinite(gravity)) gravity_ = std::clamp(gravity, 1.0f, 200.0f);
    if (std::isfinite(sprint_multiplier)) sprint_multiplier_ = std::clamp(sprint_multiplier, 1.0f, 3.0f);
}

void CharacterController::set_position(float x, float y, float z) {
    if (std::isfinite(x)) motion_.x = x;
    if (std::isfinite(y)) motion_.y = y;
    if (std::isfinite(z)) motion_.z = z;
}

void CharacterController::step(float dt, const CharacterInput& input, float ground_height) {
    if (!std::isfinite(dt) || dt <= 0.0f || !std::isfinite(ground_height) || !alive()) {
        if (!alive()) motion_.state = HumanoidState::Dead;
        return;
    }
    dt = std::min(dt, 0.05f);

    float localX = std::clamp(std::isfinite(input.move_x) ? input.move_x : 0.0f, -1.0f, 1.0f);
    float localZ = std::clamp(std::isfinite(input.move_z) ? input.move_z : 0.0f, -1.0f, 1.0f);
    const float inputLength = std::sqrt(localX * localX + localZ * localZ);
    if (inputLength > 1.0f) { localX /= inputLength; localZ /= inputLength; }

    const float yaw = std::isfinite(input.camera_yaw) ? input.camera_yaw : 0.0f;
    const float c = std::cos(yaw), sn = std::sin(yaw);
    const float desiredX = (localX * c + localZ * sn) * walk_speed_ * (input.sprint ? sprint_multiplier_ : 1.0f);
    const float desiredZ = (-localX * sn + localZ * c) * walk_speed_ * (input.sprint ? sprint_multiplier_ : 1.0f);

    if (motion_.grounded) coyote_time_ = 0.10f;
    else coyote_time_ = std::max(0.0f, coyote_time_ - dt);
    if (input.jump) jump_buffer_time_ = 0.12f;
    else jump_buffer_time_ = std::max(0.0f, jump_buffer_time_ - dt);

    const float control = motion_.grounded ? 1.0f : air_control_;
    const float maxDelta = acceleration_ * control * dt;
    const auto approach = [maxDelta](float current, float target) {
        return current < target ? std::min(current + maxDelta, target)
                                : std::max(current - maxDelta, target);
    };
    motion_.velocity_x = approach(motion_.velocity_x, desiredX);
    motion_.velocity_z = approach(motion_.velocity_z, desiredZ);

    if (inputLength < 0.001f && motion_.grounded) {
        const float damping = std::max(0.0f, 1.0f - 12.0f * dt);
        motion_.velocity_x *= damping;
        motion_.velocity_z *= damping;
    }

    if (jump_buffer_time_ > 0.0f && coyote_time_ > 0.0f) {
        // Interpret the historical JumpPower value as a velocity-like Roblox setting,
        // with a stable scale for the engine's metre-based world.
        motion_.velocity_y = jump_power_ * 0.23f;
        motion_.grounded = false;
        jump_buffer_time_ = 0.0f;
        coyote_time_ = 0.0f;
    } else if (motion_.grounded && motion_.velocity_y < 0.0f) {
        motion_.velocity_y = 0.0f;
    }

    motion_.velocity_y -= gravity_ * dt;
    motion_.x += motion_.velocity_x * dt;
    motion_.y += motion_.velocity_y * dt;
    motion_.z += motion_.velocity_z * dt;

    if (motion_.y <= ground_height) {
        motion_.y = ground_height;
        motion_.velocity_y = 0.0f;
        motion_.grounded = true;
        coyote_time_ = 0.10f;
    } else {
        motion_.grounded = false;
    }
    motion_.vertical_velocity = motion_.velocity_y;
    const float horizontalSpeed = std::sqrt(motion_.velocity_x * motion_.velocity_x +
                                            motion_.velocity_z * motion_.velocity_z);
    motion_.state = !motion_.grounded
        ? (motion_.velocity_y > 0.0f ? HumanoidState::Jumping : HumanoidState::Falling)
        : (horizontalSpeed > 0.15f ? HumanoidState::Running : HumanoidState::Idle);
}

void CharacterController::resolve_aabb(float centerX, float centerY, float centerZ,
                                        float halfX, float halfY, float halfZ) {
    if (!alive() || !std::isfinite(centerX) || !std::isfinite(centerY) || !std::isfinite(centerZ) ||
        !std::isfinite(halfX) || !std::isfinite(halfY) || !std::isfinite(halfZ) ||
        halfX <= 0.0f || halfY <= 0.0f || halfZ <= 0.0f) return;

    // CharacterMotion stores the feet position; this approximates an upright
    // capsule with a conservative bounding box for broad-phase scene collision.
    constexpr float radius = 0.4f;
    constexpr float halfHeight = 0.9f;
    const float playerCenterX = motion_.x;
    const float playerCenterY = motion_.y + halfHeight;
    const float playerCenterZ = motion_.z;
    const float dx = playerCenterX - centerX;
    const float dy = playerCenterY - centerY;
    const float dz = playerCenterZ - centerZ;
    const float overlapX = radius + halfX - std::fabs(dx);
    const float overlapY = halfHeight + halfY - std::fabs(dy);
    const float overlapZ = radius + halfZ - std::fabs(dz);
    if (overlapX <= 0.0f || overlapY <= 0.0f || overlapZ <= 0.0f) return;

    if (overlapY <= overlapX && overlapY <= overlapZ) {
        if (dy >= 0.0f) {
            motion_.y = centerY + halfY;
            motion_.velocity_y = 0.0f;
            motion_.grounded = true;
            coyote_time_ = 0.10f;
        } else {
            motion_.y = centerY - halfY - 2.0f * halfHeight;
            if (motion_.velocity_y > 0.0f) motion_.velocity_y = 0.0f;
            motion_.grounded = false;
            coyote_time_ = 0.0f;
        }
    } else if (overlapX <= overlapZ) {
        motion_.x = centerX + (dx >= 0.0f ? 1.0f : -1.0f) * (halfX + radius);
        motion_.velocity_x = 0.0f;
    } else {
        motion_.z = centerZ + (dz >= 0.0f ? 1.0f : -1.0f) * (halfZ + radius);
        motion_.velocity_z = 0.0f;
    }

    motion_.vertical_velocity = motion_.velocity_y;
    const float horizontalSpeed = std::sqrt(motion_.velocity_x * motion_.velocity_x +
                                            motion_.velocity_z * motion_.velocity_z);
    motion_.state = !motion_.grounded
        ? (motion_.velocity_y > 0.0f ? HumanoidState::Jumping : HumanoidState::Falling)
        : (horizontalSpeed > 0.15f ? HumanoidState::Running : HumanoidState::Idle);
}

void CharacterController::take_damage(float amount){if(!std::isfinite(amount)||amount<=0||!alive())return;health_=std::max(0.0f,health_-amount);if(health_<=0){motion_.state=HumanoidState::Dead;motion_.vertical_velocity=0;}}
void CharacterController::heal(float amount){if(!std::isfinite(amount)||amount<=0||!alive())return;health_=std::min(max_health_,health_+amount);}
void CharacterController::respawn(float x,float y,float z){health_=max_health_;motion_={};jump_buffer_time_=0.0f;coyote_time_=0.10f;set_position(x,y,z);motion_.grounded=true;motion_.state=HumanoidState::Idle;}

std::vector<Motor6DLink> default_r15_joints(){
    return {
        {"Root","HumanoidRootPart","LowerTorso",{0,0,0},{0,0,0}},
        {"Waist","LowerTorso","UpperTorso",{0,0.32f,0},{0,-0.625f,0}},
        {"Neck","UpperTorso","Head",{0,0.625f,0},{0,-0.5f,0}},
        {"LeftShoulder","UpperTorso","LeftUpperArm",{-0.675f,0.4f,0},{0,0.4f,0}},
        {"LeftElbow","LeftUpperArm","LeftLowerArm",{0,-0.4f,0},{0,0.4f,0}},
        {"LeftWrist","LeftLowerArm","LeftHand",{0,-0.4f,0},{0,0.15f,0}},
        {"RightShoulder","UpperTorso","RightUpperArm",{0.675f,0.4f,0},{0,0.4f,0}},
        {"RightElbow","RightUpperArm","RightLowerArm",{0,-0.4f,0},{0,0.4f,0}},
        {"RightWrist","RightLowerArm","RightHand",{0,-0.4f,0},{0,0.15f,0}},
        {"LeftHip","LowerTorso","LeftUpperLeg",{-0.34f,-0.325f,0},{0,0.475f,0}},
        {"LeftKnee","LeftUpperLeg","LeftLowerLeg",{0,-0.475f,0},{0,0.45f,0}},
        {"LeftAnkle","LeftLowerLeg","LeftFoot",{0,-0.45f,0},{0,0.175f,-0.08f}},
        {"RightHip","LowerTorso","RightUpperLeg",{0.34f,-0.325f,0},{0,0.475f,0}},
        {"RightKnee","RightUpperLeg","RightLowerLeg",{0,-0.475f,0},{0,0.45f,0}},
        {"RightAnkle","RightLowerLeg","RightFoot",{0,-0.45f,0},{0,0.175f,-0.08f}}
    };
}
void add_r15_joints(ATDocument& document,const std::string& model_id){
    for(const auto& joint:default_r15_joints()){
        Instance instance;instance.id=generate_instance_id();instance.parent_id=model_id;instance.class_name="Motor6D";instance.name=joint.name;
        instance.properties["part0"]=joint.part0;instance.properties["part1"]=joint.part1;
        std::ostringstream c0,c1;c0<<joint.c0[0]<<','<<joint.c0[1]<<','<<joint.c0[2];c1<<joint.c1[0]<<','<<joint.c1[1]<<','<<joint.c1[2];
        instance.properties["c0"]=c0.str();instance.properties["c1"]=c1.str();instance.properties["transform"]="0,0,0";instance.properties["enabled"]="true";
        document.instances.push_back(std::move(instance));
    }
}

bool AnimationTrack::set_keyframes(std::vector<AnimationKeyframe> frames,std::string& error){
    if(frames.empty()||frames.size()>10000){error="animation must contain between 1 and 10000 keyframes";return false;}
    std::sort(frames.begin(),frames.end(),[](const auto& a,const auto& b){return a.time<b.time;});float previous=-1.0f;
    for(const auto& frame:frames){if(!std::isfinite(frame.time)||frame.time<0||frame.time<=previous){error="animation keyframe times must be finite, non-negative and unique";return false;}previous=frame.time;for(float v:frame.translation)if(!std::isfinite(v)){error="animation translation must be finite";return false;}for(float v:frame.rotation)if(!std::isfinite(v)){error="animation rotation must be finite";return false;}}
    frames_=std::move(frames);return true;
}
AnimationSample AnimationTrack::sample(float time,bool looped)const{
    AnimationSample output{};if(frames_.empty()||!std::isfinite(time))return output;const float end=frames_.back().time;
    if(looped&&end>0){time=std::fmod(std::max(0.0f,time),end);}else time=std::clamp(time,0.0f,end);
    auto upper=std::upper_bound(frames_.begin(),frames_.end(),time,[](float t,const AnimationKeyframe& frame){return t<frame.time;});
    if(upper==frames_.begin()){for(int i=0;i<3;++i){output.translation[i]=frames_.front().translation[i];output.rotation[i]=frames_.front().rotation[i];}return output;}
    if(upper==frames_.end()) upper=std::prev(frames_.end());
    const auto& b=*upper;
    const auto& a=*std::prev(upper);
    const float span=b.time-a.time;
    const float alpha=span>1e-7f?std::clamp((time-a.time)/span,0.0f,1.0f):0.0f;
    for(int i=0;i<3;++i){output.translation[i]=a.translation[i]+(b.translation[i]-a.translation[i])*alpha;output.rotation[i]=a.rotation[i]+(b.rotation[i]-a.rotation[i])*alpha;}return output;
}

} // namespace altoria::engine

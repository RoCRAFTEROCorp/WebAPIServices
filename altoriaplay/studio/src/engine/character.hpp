#pragma once

#include "formats/atpf.hpp"

#include <string>
#include <vector>

namespace altoria::engine {

enum class HumanoidState { Idle, Running, Jumping, Falling, Dead };
struct CharacterInput { float move_x=0.0f, move_z=0.0f; bool jump=false; };
struct CharacterMotion { float x=0.0f,y=0.0f,z=0.0f; float vertical_velocity=0.0f; bool grounded=true; HumanoidState state=HumanoidState::Idle; };

class CharacterController {
public:
    void configure(float walk_speed,float jump_power,float max_health);
    void set_position(float x,float y,float z);
    void step(float dt,const CharacterInput& input,float ground_height=0.0f);
    void take_damage(float amount);
    void heal(float amount);
    void respawn(float x,float y,float z);
    float health() const { return health_; }
    float max_health() const { return max_health_; }
    bool alive() const { return health_>0.0f; }
    const CharacterMotion& motion() const { return motion_; }
private:
    float walk_speed_=16.0f;
    float jump_power_=50.0f;
    float max_health_=100.0f;
    float health_=100.0f;
    float gravity_=28.0f;
    CharacterMotion motion_{};
};

struct Motor6DLink { std::string name, part0, part1; float c0[3]{}; float c1[3]{}; };
std::vector<Motor6DLink> default_r15_joints();
void add_r15_joints(ATDocument& document,const std::string& model_id);

struct AnimationKeyframe { float time=0.0f; float translation[3]{}; float rotation[3]{}; };
struct AnimationSample { float translation[3]{}; float rotation[3]{}; };
class AnimationTrack {
public:
    bool set_keyframes(std::vector<AnimationKeyframe> frames,std::string& error);
    AnimationSample sample(float time,bool looped=true) const;
    float duration() const { return frames_.empty()?0.0f:frames_.back().time; }
private:
    std::vector<AnimationKeyframe> frames_;
};

} // namespace altoria::engine

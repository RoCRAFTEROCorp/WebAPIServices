#include "server/dedicated_server.hpp"
#include "core/datamodel/datamodel.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace altoria::server {
namespace {
std::string json_escape(const std::string& value){std::string out;out.reserve(value.size()+8);for(unsigned char c:value){switch(c){case '"':out+="\\\"";break;case '\\':out+="\\\\";break;case '\n':out+="\\n";break;case '\r':out+="\\r";break;case '\t':out+="\\t";break;default:if(c>=0x20)out+=char(c);}}return out;}
float number_property(const Instance& instance,const char* key,float fallback){const auto it=instance.properties.find(key);if(it==instance.properties.end())return fallback;char* end=nullptr;const float value=std::strtof(it->second.c_str(),&end);return end&&*end=='\0'&&std::isfinite(value)?value:fallback;}
}
DedicatedServer::DedicatedServer()=default;
DedicatedServer::~DedicatedServer(){shutdown();}
bool DedicatedServer::load_place(const std::string& path,std::string& error){shutdown();ATDocument loaded;if(!read_atpf(path,loaded,error))return false;document_=std::move(loaded);loaded_=true;return true;}
bool DedicatedServer::start(const DedicatedServerConfig& config,std::string& error){
    if(!loaded_){error="load a valid ATPF place before starting the game server";return false;}
    if(config.port==0||!std::isfinite(config.tick_rate)||config.tick_rate<10||config.tick_rate>240||config.max_players<1||config.max_players>256){error="invalid server port, tick rate (10-240), or player limit (1-256)";return false;}
    config_=config;stats_={};physics_=create_physics_world();if(!physics_||!physics_->init(PhysicsConfig{{0,-9.81f,0},1.0f/config_.tick_rate,2})){error="could not initialize physics backend";physics_.reset();return false;}
    bodies_.clear();for(const auto& instance:document_.instances){if(instance.class_name!="Part"&&instance.class_name!="MeshPart"&&instance.class_name!="SpawnLocation")continue;RigidBodyDesc body;const auto anchored=instance.properties.find("anchored");body.type=(anchored!=instance.properties.end()&&anchored->second=="true")?BodyType::Static:BodyType::Dynamic;body.use_gravity=body.type==BodyType::Dynamic;body.position={instance.transform[12],instance.transform[13],instance.transform[14]};std::istringstream dims(instance.properties.count("size")?instance.properties.at("size"):"4,1,2");char comma=',';float sx=4,sy=1,sz=2;if(dims>>sx>>comma>>sy>>comma>>sz)body.half_extents={std::max(0.05f,std::fabs(sx)*0.5f),std::max(0.05f,std::fabs(sy)*0.5f),std::max(0.05f,std::fabs(sz)*0.5f)};body.mass=std::max(0.01f,number_property(instance,"mass",1.0f));body.restitution=std::clamp(number_property(instance,"restitution",0.15f),0.0f,1.0f);body.friction=std::clamp(number_property(instance,"friction",0.65f),0.0f,1.0f);const BodyID id=physics_->add_body(body);if(id!=kInvalidBody)bodies_.emplace_back(instance.id,id);}
    network_=create_network_server();if(!network_||!network_->listen(config_.port)){error="could not bind TCP/ENet listen socket on port "+std::to_string(config_.port);shutdown();return false;}
    stats_.physics_bodies=bodies_.size();running_=true;return true;
}
void DedicatedServer::tick(float elapsed_seconds){if(!running_||!physics_||!network_)return;const float dt=std::clamp(std::isfinite(elapsed_seconds)?elapsed_seconds:0.0f,0.0f,0.25f);physics_->step(dt);for(const auto& pair:bodies_)if(auto* instance=find_instance(document_,pair.first)){const auto t=physics_->get_transform(pair.second);instance->transform[12]=t.position.x;instance->transform[13]=t.position.y;instance->transform[14]=t.position.z;}
    std::vector<NetworkEvent> events;network_->poll(events);for(const auto& event:events){if(event.type==NetworkEventType::Connected){if(stats_.players_connected>=static_cast<uint64_t>(config_.max_players)){network_->send(event.peer,"{\"type\":\"rejected\",\"reason\":\"server_full\"}");network_->kick(event.peer);}else{++stats_.players_connected;network_->send(event.peer,"{\"type\":\"welcome\",\"protocol\":1,\"tick_rate\":"+std::to_string(config_.tick_rate)+"}");}}
        else if(event.type==NetworkEventType::Disconnected){if(stats_.players_connected>0)--stats_.players_connected;}
        else if(event.type==NetworkEventType::Message){++stats_.messages_received;process_message(event.peer,event.data);}}
    ++stats_.ticks;if(stats_.ticks%3==0)broadcast_state();
}
void DedicatedServer::process_message(PeerID peer,const std::string& message){if(message.size()>64*1024){network_->kick(peer);return;}if(message.find("\"type\":\"ping\"")!=std::string::npos)network_->send(peer,"{\"type\":\"pong\",\"tick\":"+std::to_string(stats_.ticks)+"}");else if(message.find("\"type\":\"snapshot\"")!=std::string::npos){std::ostringstream o;o<<"{\"type\":\"snapshot\",\"place\":\""<<json_escape(document_.name)<<"\",\"entities\":"<<bodies_.size()<<"}";network_->send(peer,o.str());}else if(message.find("\"type\":\"join\"")==std::string::npos&&message.find("\"type\":\"input\"")==std::string::npos){network_->send(peer,"{\"type\":\"error\",\"message\":\"unsupported_message\"}");}}
void DedicatedServer::broadcast_state(){if(!network_)return;std::ostringstream out;out.precision(6);out<<"{\"type\":\"state\",\"tick\":"<<stats_.ticks<<",\"entities\":[";bool first=true;for(const auto& pair:bodies_){const auto* instance=find_instance(document_,pair.first);if(!instance)continue;if(!first)out<<',';first=false;out<<"{\"id\":\""<<json_escape(instance->id)<<"\",\"p\":["<<instance->transform[12]<<','<<instance->transform[13]<<','<<instance->transform[14]<<"]}";}out<<"]}";network_->broadcast(out.str());}
void DedicatedServer::shutdown(){running_=false;if(network_){network_->shutdown();network_.reset();}if(physics_){physics_->shutdown();physics_.reset();}bodies_.clear();stats_.physics_bodies=0;}
bool DedicatedServer::running()const{return running_;}
const char* DedicatedServer::network_backend()const{return network_?network_->backend_name():"not running";}

} // namespace altoria::server

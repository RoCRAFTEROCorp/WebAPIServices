#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <map>

namespace altoria {

struct Instance {
    std::string id;
    std::string parent_id;
    std::string class_name;
    std::string name;
    float transform[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    std::map<std::string,std::string> properties;
    std::string properties_json;
};

struct Asset { std::string kind; std::string id; std::string data_b64; };

struct ATDocument {
    std::string name;
    std::string description;
    uint64_t platform_game_id = 0;
    std::string engine_version = "altoria-1.0";
    std::vector<Instance> instances;
    std::vector<Asset> assets;
    std::string world_json;
    std::vector<uint8_t> binary_tail;
};

bool write_atpf(const std::string& path, const ATDocument& doc, std::string& err);
bool read_atpf (const std::string& path, ATDocument& doc, std::string& err);
bool read_atpf_bytes(const std::string& bytes, ATDocument& doc, std::string& err);
bool write_atpm(const std::string& path, const ATDocument& doc, std::string& err);
bool read_atpm (const std::string& path, ATDocument& doc, std::string& err);
bool read_atpm_bytes(const std::string& bytes, ATDocument& doc, std::string& err);
bool write_atml(const std::string& path, const ATDocument& doc, std::string& err);
bool read_atml (const std::string& path, ATDocument& doc, std::string& err);
bool read_atml_bytes(const std::string& bytes, ATDocument& doc, std::string& err);
std::string generate_instance_id();
bool write_atxm(const std::string& path, const ATDocument& doc, std::string& err);
bool read_atxm (const std::string& path, ATDocument& doc, std::string& err);
bool read_atxm_bytes(const std::string& bytes, ATDocument& doc, std::string& err);

} // namespace altoria

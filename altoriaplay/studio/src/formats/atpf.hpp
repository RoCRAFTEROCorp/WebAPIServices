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

// Self-describing reference into the ATPF binary tail. Offsets are relative to
// the beginning of binary_tail; the header contains metadata only.
struct BinaryAssetRef {
    std::string id;
    std::string kind = "mesh";
    std::string instance_id;
    std::string vertex_format = "P3N3UV2F32";
    std::string index_format = "U32";
    std::string mime_type;
    std::string owner_asset_id;
    std::string texture_slot = "baseColor";
    // Optional avatar metadata. role identifies body/clothing/accessory meshes;
    // attachment_name names a rig attachment such as HatAttachment.
    std::string asset_role = "mesh";
    std::string attachment_name;
    float attachment_translation[3] = {0.0f, 0.0f, 0.0f};
    float attachment_rotation[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float attachment_scale[3] = {1.0f, 1.0f, 1.0f};
    float base_color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float emissive[3] = {0.0f, 0.0f, 0.0f};
    float metallic = 0.0f;
    float roughness = 1.0f;
    float alpha_cutoff = 0.5f;
    float normal_scale = 1.0f;
    float occlusion_strength = 1.0f;
    std::string alpha_mode = "OPAQUE";
    bool double_sided = false;
    uint32_t material_index = 0;
    uint64_t vertex_offset = 0;
    uint64_t vertex_length = 0;
    uint64_t index_offset = 0;
    uint64_t index_length = 0;
    uint64_t data_offset = 0; // used by texture/image assets
    uint64_t data_length = 0;
    uint32_t vertex_count = 0;
    uint32_t vertex_stride = 32;
    uint32_t index_count = 0;
};

struct ATDocument {
    std::string name;
    std::string description;
    uint64_t platform_game_id = 0;
    std::string engine_version = "altoria-1.0";
    std::vector<Instance> instances;
    std::vector<Asset> assets;
    std::vector<BinaryAssetRef> binary_assets;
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

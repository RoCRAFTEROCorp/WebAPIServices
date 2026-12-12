#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <map>

namespace altoria {

struct Instance {
    std::string class_name;
    std::string name;
    float transform[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    std::map<std::string,std::string> properties;
};

struct ATDocument {
    std::string name;
    std::string engine_version = "altoria-1.0";
    std::vector<Instance> instances;
    std::vector<uint8_t> binary_tail;
};

bool write_atpf(const std::string& path, const ATDocument& doc, std::string& err);
bool read_atpf (const std::string& path, ATDocument& doc, std::string& err);
bool write_atpm(const std::string& path, const ATDocument& doc, std::string& err);
bool read_atpm (const std::string& path, ATDocument& doc, std::string& err);

} // namespace altoria

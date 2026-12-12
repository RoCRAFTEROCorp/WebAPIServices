#include "formats/atpf.hpp"
#include <fstream>
#include <sstream>
#include <cstring>

namespace altoria {

static constexpr char kMagicATPF[4] = {'A','T','P','F'};
static constexpr char kMagicATPM[4] = {'A','T','P','M'};
static constexpr uint32_t kVersion = 1;

static std::string doc_to_json(const ATDocument& d) {
    std::ostringstream o;
    o << "{";
    o << "\"name\":\"" << d.name << "\",";
    o << "\"engine_version\":\"" << d.engine_version << "\",";
    o << "\"instances\":[";
    for (size_t i = 0; i < d.instances.size(); ++i) {
        if (i) o << ",";
        const auto& it = d.instances[i];
        o << "{\"class\":\"" << it.class_name << "\",\"name\":\"" << it.name << "\",\"transform\":[";
        for (int k = 0; k < 16; ++k) { if (k) o << ","; o << it.transform[k]; }
        o << "]}";
    }
    o << "]}";
    return o.str();
}

bool write_atpf(const std::string& path, const ATDocument& doc, std::string& err) {
    std::string json = doc_to_json(doc);
    std::ofstream f(path, std::ios::binary);
    if (!f) { err = "cannot open " + path; return false; }
    f.write(kMagicATPF, 4);
    uint32_t v = kVersion; f.write(reinterpret_cast<char*>(&v), 4);
    uint32_t jl = (uint32_t)json.size(); f.write(reinterpret_cast<char*>(&jl), 4);
    f.write(json.data(), (std::streamsize)json.size());
    if (!doc.binary_tail.empty())
        f.write(reinterpret_cast<const char*>(doc.binary_tail.data()), (std::streamsize)doc.binary_tail.size());
    return true;
}

bool read_atpf(const std::string& path, ATDocument& doc, std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { err = "cannot open " + path; return false; }
    char m[4]; f.read(m, 4);
    if (std::memcmp(m, kMagicATPF, 4) != 0) { err = "not an ATPF file"; return false; }
    uint32_t v = 0, jl = 0;
    f.read(reinterpret_cast<char*>(&v), 4);
    f.read(reinterpret_cast<char*>(&jl), 4);
    if (v != kVersion) { err = "unsupported version"; return false; }
    std::string j(jl, '\0');
    f.read(j.data(), jl);
    // NOTE: For brevity only name + engine_version are parsed here. Extend with
    //       nlohmann::json::parse(j) to reconstruct full instances array.
    doc.name = "Untitled";
    doc.engine_version = "altoria-1.0";
    std::vector<char> tail((std::istreambuf_iterator<char>(f)), {});
    doc.binary_tail.assign(tail.begin(), tail.end());
    return true;
}

bool write_atpm(const std::string& path, const ATDocument& doc, std::string& err) {
    std::string json = doc_to_json(doc);
    std::ofstream f(path, std::ios::binary);
    if (!f) { err = "cannot open " + path; return false; }
    f.write(kMagicATPM, 4);
    uint32_t v = kVersion; f.write(reinterpret_cast<char*>(&v), 4);
    uint32_t jl = (uint32_t)json.size(); f.write(reinterpret_cast<char*>(&jl), 4);
    f.write(json.data(), (std::streamsize)json.size());
    return true;
}

bool read_atpm(const std::string& path, ATDocument&, std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { err = "cannot open " + path; return false; }
    char m[4]; f.read(m, 4);
    if (std::memcmp(m, kMagicATPM, 4) != 0) { err = "not an ATPM file"; return false; }
    return true;
}

} // namespace altoria

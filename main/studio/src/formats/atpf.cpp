#include "formats/atpf.hpp"
#include <fstream>
#include <sstream>
#include <cstring>
#include <cstdint>
#include <limits>
#include <variant>
#include <memory>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <locale>
#include <string_view>
#include <atomic>
#include <chrono>
#include <unordered_map>
#include <vector>

namespace altoria {
namespace {
static constexpr char kMagicATPF[4]={'A','T','P','F'}, kMagicATPM[4]={'A','T','P','M'}, kMagicATXM[4]={'A','T','X','M'}, kMagicATML[4]={'A','T','M','L'};
static constexpr uint32_t kVersion=1;
static constexpr uint32_t kMaxAssetBytes=50u*1024u*1024u;
static constexpr uint32_t kMaxPlaceBytes=200u*1024u*1024u;
void put_u32le(std::ostream& f,uint32_t v){char b[4]={(char)(v&255),(char)((v>>8)&255),(char)((v>>16)&255),(char)((v>>24)&255)};f.write(b,4);}
bool get_u32le(std::istream& f,uint32_t&v){unsigned char b[4];f.read((char*)b,4);if(!f)return false;v=(uint32_t)b[0]|((uint32_t)b[1]<<8)|((uint32_t)b[2]<<16)|((uint32_t)b[3]<<24);return true;}

std::string escape_json(const std::string&s){std::ostringstream o;for(unsigned char c:s){switch(c){case '"':o<<"\\\"";break;case '\\':o<<"\\\\";break;case '\b':o<<"\\b";break;case '\f':o<<"\\f";break;case '\n':o<<"\\n";break;case '\r':o<<"\\r";break;case '\t':o<<"\\t";break;default:if(c<0x20)o<<"\\u"<<std::hex<<(int)c<<std::dec;else o<<char(c);}}return o.str();}
struct J {using Arr=std::vector<J>;using Obj=std::map<std::string,J>;std::variant<std::nullptr_t,bool,double,std::string,Arr,Obj> v=nullptr;};
class Parser {
    const std::string& source_;
    size_t position_ = 0;

    void whitespace() {
        while (position_ < source_.size()) {
            const unsigned char ch = static_cast<unsigned char>(source_[position_]);
            if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') break;
            ++position_;
        }
    }

    static void append_utf8(std::string& output, uint32_t codepoint) {
        if (codepoint <= 0x7f) {
            output.push_back(static_cast<char>(codepoint));
        } else if (codepoint <= 0x7ff) {
            output.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
            output.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
        } else if (codepoint <= 0xffff) {
            output.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
            output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
            output.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
        } else {
            output.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
            output.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
            output.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
            output.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
        }
    }

    bool hex_quad(uint32_t& value) {
        if (position_ + 4 > source_.size()) return false;
        value = 0;
        for (int i = 0; i < 4; ++i) {
            const char ch = source_[position_++];
            uint32_t digit = 0;
            if (ch >= '0' && ch <= '9') digit = static_cast<uint32_t>(ch - '0');
            else if (ch >= 'a' && ch <= 'f') digit = static_cast<uint32_t>(ch - 'a' + 10);
            else if (ch >= 'A' && ch <= 'F') digit = static_cast<uint32_t>(ch - 'A' + 10);
            else return false;
            value = (value << 4) | digit;
        }
        return true;
    }

    bool string(std::string& output) {
        if (position_ >= source_.size() || source_[position_++] != '"') return false;
        while (position_ < source_.size()) {
            const unsigned char ch = static_cast<unsigned char>(source_[position_++]);
            if (ch == '"') return true;
            if (ch < 0x20) return false;
            if (ch != '\\') {
                output.push_back(static_cast<char>(ch));
                continue;
            }
            if (position_ >= source_.size()) return false;
            const char escape = source_[position_++];
            switch (escape) {
                case '"': output.push_back('"'); break;
                case '\\': output.push_back('\\'); break;
                case '/': output.push_back('/'); break;
                case 'b': output.push_back('\b'); break;
                case 'f': output.push_back('\f'); break;
                case 'n': output.push_back('\n'); break;
                case 'r': output.push_back('\r'); break;
                case 't': output.push_back('\t'); break;
                case 'u': {
                    uint32_t codepoint = 0;
                    if (!hex_quad(codepoint)) return false;
                    if (codepoint >= 0xd800 && codepoint <= 0xdbff) {
                        if (position_ + 2 > source_.size() || source_[position_] != '\\' || source_[position_ + 1] != 'u') return false;
                        position_ += 2;
                        uint32_t low = 0;
                        if (!hex_quad(low) || low < 0xdc00 || low > 0xdfff) return false;
                        codepoint = 0x10000 + ((codepoint - 0xd800) << 10) + (low - 0xdc00);
                    } else if (codepoint >= 0xdc00 && codepoint <= 0xdfff) {
                        return false;
                    }
                    append_utf8(output, codepoint);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }

    bool number(J& output) {
        const size_t start = position_;
        if (position_ < source_.size() && source_[position_] == '-') ++position_;
        if (position_ >= source_.size()) return false;
        if (source_[position_] == '0') {
            ++position_;
            if (position_ < source_.size() && source_[position_] >= '0' && source_[position_] <= '9') return false;
        } else {
            if (source_[position_] < '1' || source_[position_] > '9') return false;
            while (position_ < source_.size() && source_[position_] >= '0' && source_[position_] <= '9') ++position_;
        }
        if (position_ < source_.size() && source_[position_] == '.') {
            ++position_;
            const size_t fractionStart = position_;
            while (position_ < source_.size() && source_[position_] >= '0' && source_[position_] <= '9') ++position_;
            if (position_ == fractionStart) return false;
        }
        if (position_ < source_.size() && (source_[position_] == 'e' || source_[position_] == 'E')) {
            ++position_;
            if (position_ < source_.size() && (source_[position_] == '+' || source_[position_] == '-')) ++position_;
            const size_t exponentStart = position_;
            while (position_ < source_.size() && source_[position_] >= '0' && source_[position_] <= '9') ++position_;
            if (position_ == exponentStart) return false;
        }
        const std::string token = source_.substr(start, position_ - start);
        char* end = nullptr;
        const double parsed = std::strtod(token.c_str(), &end);
        if (!end || end != token.c_str() + token.size() || !std::isfinite(parsed)) return false;
        output.v = parsed;
        return true;
    }

    bool value(J& output, int depth) {
        if (depth > 64) return false;
        whitespace();
        if (position_ >= source_.size()) return false;
        const char ch = source_[position_];
        if (ch == '"') {
            std::string text;
            if (!string(text)) return false;
            output.v = std::move(text);
            return true;
        }
        if (ch == '{') {
            ++position_;
            J::Obj object;
            whitespace();
            if (position_ < source_.size() && source_[position_] == '}') {
                ++position_;
                output.v = std::move(object);
                return true;
            }
            for (;;) {
                whitespace();
                std::string key;
                if (!string(key)) return false;
                whitespace();
                if (position_ >= source_.size() || source_[position_++] != ':') return false;
                J item;
                if (!value(item, depth + 1)) return false;
                if (!object.emplace(std::move(key), std::move(item)).second) return false;
                whitespace();
                if (position_ >= source_.size()) return false;
                const char delimiter = source_[position_++];
                if (delimiter == '}') break;
                if (delimiter != ',') return false;
            }
            output.v = std::move(object);
            return true;
        }
        if (ch == '[') {
            ++position_;
            J::Arr array;
            whitespace();
            if (position_ < source_.size() && source_[position_] == ']') {
                ++position_;
                output.v = std::move(array);
                return true;
            }
            for (;;) {
                J item;
                if (!value(item, depth + 1)) return false;
                array.push_back(std::move(item));
                whitespace();
                if (position_ >= source_.size()) return false;
                const char delimiter = source_[position_++];
                if (delimiter == ']') break;
                if (delimiter != ',') return false;
            }
            output.v = std::move(array);
            return true;
        }
        if (source_.compare(position_, 4, "true") == 0) {
            position_ += 4;
            output.v = true;
            return true;
        }
        if (source_.compare(position_, 5, "false") == 0) {
            position_ += 5;
            output.v = false;
            return true;
        }
        if (source_.compare(position_, 4, "null") == 0) {
            position_ += 4;
            output.v = nullptr;
            return true;
        }
        return number(output);
    }

public:
    explicit Parser(const std::string& source) : source_(source) {}
    bool parse(J& output) {
        if (!value(output, 0)) return false;
        whitespace();
        return position_ == source_.size();
    }
};
std::string dump_json(const J&j){
 if(std::holds_alternative<std::nullptr_t>(j.v))return "null";
 if(auto*b=std::get_if<bool>(&j.v))return *b?"true":"false";
 if(auto*n=std::get_if<double>(&j.v)){std::ostringstream o;o<<std::setprecision(std::numeric_limits<double>::max_digits10)<<*n;return o.str();}
 if(auto*s=std::get_if<std::string>(&j.v))return "\""+escape_json(*s)+"\"";
 if(auto*a=std::get_if<J::Arr>(&j.v)){std::string o="[";for(size_t i=0;i<a->size();++i){if(i)o+=",";o+=dump_json((*a)[i]);}return o+"]";}
 auto*o=std::get_if<J::Obj>(&j.v);std::string out="{";bool first=true;for(const auto&kv:*o){if(!first)out+=",";first=false;out+="\""+escape_json(kv.first)+"\":"+dump_json(kv.second);}return out+"}";
}
bool merged_properties_json(const Instance& instance, std::string& output) {
    J::Obj merged;
    if (!instance.properties_json.empty()) {
        J parsed;
        Parser parser(instance.properties_json);
        if (!parser.parse(parsed)) return false;
        const auto* object = std::get_if<J::Obj>(&parsed.v);
        if (!object) return false;
        merged = *object;
    }
    // The string map is the editor/runtime's mutable view. Overlay it on the
    // original typed JSON object so edits are not lost while numbers, booleans,
    // arrays and nested objects that the editor does not understand survive.
    for (const auto& property : instance.properties) {
        J value;
        value.v = property.second;
        merged[property.first] = std::move(value);
    }
    J root;
    root.v = std::move(merged);
    output = dump_json(root);
    return true;
}

std::string doc_to_json(const ATDocument& d) {
    std::ostringstream o;
    o.imbue(std::locale::classic());
    o << std::setprecision(std::numeric_limits<float>::max_digits10);
    o << "{\"name\":\"" << escape_json(d.name)
      << "\",\"description\":\"" << escape_json(d.description)
      << "\",\"platform_game_id\":" << d.platform_game_id
      << ",\"engine_version\":\"" << escape_json(d.engine_version) << "\"";
    if (!d.world_json.empty()) {
        J world;
        Parser worldParser(d.world_json);
        if (!worldParser.parse(world)) return {};
        o << ",\"world\":" << dump_json(world);
    }
    o << ",\"instances\":[";
    for (size_t i = 0; i < d.instances.size(); ++i) {
        if (i) o << ',';
        const auto& instance = d.instances[i];
        o << "{\"id\":\"" << escape_json(instance.id)
          << "\",\"parent_id\":\"" << escape_json(instance.parent_id)
          << "\",\"class\":\"" << escape_json(instance.class_name)
          << "\",\"name\":\"" << escape_json(instance.name)
          << "\",\"transform\":[";
        for (int k = 0; k < 16; ++k) {
            if (k) o << ',';
            if (!std::isfinite(instance.transform[k])) return {};
            o << instance.transform[k];
        }
        std::string properties;
        if (!merged_properties_json(instance, properties)) return {};
        o << "],\"properties\":" << properties << '}';
    }
    o << "],\"assets\":[";
    for (size_t i = 0; i < d.assets.size(); ++i) {
        if (i) o << ',';
        const auto& asset = d.assets[i];
        o << "{\"kind\":\"" << escape_json(asset.kind)
          << "\",\"id\":\"" << escape_json(asset.id)
          << "\",\"data_b64\":\"" << escape_json(asset.data_b64) << "\"}";
    }
    o << "],\"binary_assets\":[";
    for (size_t i = 0; i < d.binary_assets.size(); ++i) {
        if (i) o << ',';
        const auto& asset = d.binary_assets[i];
        o << "{\"id\":\"" << escape_json(asset.id)
          << "\",\"kind\":\"" << escape_json(asset.kind)
          << "\",\"instance_id\":\"" << escape_json(asset.instance_id)
          << "\",\"vertex_format\":\"" << escape_json(asset.vertex_format)
          << "\",\"index_format\":\"" << escape_json(asset.index_format)
          << "\",\"mime_type\":\"" << escape_json(asset.mime_type)
          << "\",\"owner_asset_id\":\"" << escape_json(asset.owner_asset_id)
          << "\",\"texture_slot\":\"" << escape_json(asset.texture_slot)
          << "\",\"asset_role\":\"" << escape_json(asset.asset_role)
          << "\",\"attachment_name\":\"" << escape_json(asset.attachment_name)
          << "\",\"attachment_translation\":[" << asset.attachment_translation[0] << ',' << asset.attachment_translation[1] << ',' << asset.attachment_translation[2] << ']'
          << ",\"attachment_rotation\":[" << asset.attachment_rotation[0] << ',' << asset.attachment_rotation[1] << ',' << asset.attachment_rotation[2] << ',' << asset.attachment_rotation[3] << ']'
          << ",\"attachment_scale\":[" << asset.attachment_scale[0] << ',' << asset.attachment_scale[1] << ',' << asset.attachment_scale[2] << ']'
          << ",\"base_color\":[" << asset.base_color[0] << ',' << asset.base_color[1] << ',' << asset.base_color[2] << ',' << asset.base_color[3] << ']'
          << ",\"emissive\":[" << asset.emissive[0] << ',' << asset.emissive[1] << ',' << asset.emissive[2] << ']'
          << ",\"metallic\":" << asset.metallic
          << ",\"roughness\":" << asset.roughness
          << ",\"alpha_cutoff\":" << asset.alpha_cutoff
          << ",\"normal_scale\":" << asset.normal_scale
          << ",\"occlusion_strength\":" << asset.occlusion_strength
          << ",\"alpha_mode\":\"" << escape_json(asset.alpha_mode) << '\"'
          << ",\"double_sided\":" << (asset.double_sided ? "true" : "false")
          << ",\"material_index\":" << asset.material_index
          << ",\"vertex_offset\":" << asset.vertex_offset
          << ",\"vertex_length\":" << asset.vertex_length
          << ",\"index_offset\":" << asset.index_offset
          << ",\"index_length\":" << asset.index_length
          << ",\"data_offset\":" << asset.data_offset
          << ",\"data_length\":" << asset.data_length
          << ",\"vertex_count\":" << asset.vertex_count
          << ",\"vertex_stride\":" << asset.vertex_stride
          << ",\"index_count\":" << asset.index_count << '}';
    }
    o << "]}";
    return o.str();
}

const J* member(const J&j,const char*k){auto*o=std::get_if<J::Obj>(&j.v);if(!o)return nullptr;auto i=o->find(k);return i==o->end()?nullptr:&i->second;}
bool getstr(const J&j,const char*k,std::string&o){auto*x=member(j,k);if(!x)return false;auto*s=std::get_if<std::string>(&x->v);if(!s)return false;o=*s;return true;}
bool get_u64(const J& j, const char* key, uint64_t& out) {
    const J* value = member(j, key);
    if (!value) return false;
    const auto* number = std::get_if<double>(&value->v);
    if (!number || !std::isfinite(*number) || *number < 0.0 ||
        *number > 9007199254740991.0 || std::floor(*number) != *number) return false;
    out = static_cast<uint64_t>(*number);
    return true;
}
bool get_u32(const J& j, const char* key, uint32_t& out) {
    uint64_t value = 0;
    if (!get_u64(j, key, value) || value > std::numeric_limits<uint32_t>::max()) return false;
    out = static_cast<uint32_t>(value);
    return true;
}
bool get_optional_float_array(const J& j, const char* key, float* output, std::size_t count) {
    const J* value = member(j, key);
    if (!value) return true;
    const auto* array = std::get_if<J::Arr>(&value->v);
    if (!array || array->size() != count) return false;
    for (std::size_t i = 0; i < count; ++i) {
        const auto* number = std::get_if<double>(&(*array)[i].v);
        if (!number || !std::isfinite(*number) || std::fabs(*number) > std::numeric_limits<float>::max()) return false;
        output[i] = static_cast<float>(*number);
    }
    return true;
}
bool get_optional_float(const J& j, const char* key, float& output) {
    const J* value = member(j, key);
    if (!value) return true;
    const auto* number = std::get_if<double>(&value->v);
    if (!number || !std::isfinite(*number) || std::fabs(*number) > std::numeric_limits<float>::max()) return false;
    output = static_cast<float>(*number);
    return true;
}
bool get_optional_bool(const J& j, const char* key, bool& output) {
    const J* value = member(j, key);
    if (!value) return true;
    const auto* boolean = std::get_if<bool>(&value->v);
    if (!boolean) return false;
    output = *boolean;
    return true;
}
bool validate_instance_hierarchy(const ATDocument& doc, std::string& err);
bool parse_doc(const std::string&json,ATDocument&doc,std::string&err){J root;Parser p(json);if(!p.parse(root)){err="invalid JSON document";return false;}std::string name,engine;if(!getstr(root,"name",name)||!getstr(root,"engine_version",engine)){err="document name or engine_version missing";return false;}doc=ATDocument{};doc.name=name;getstr(root,"description",doc.description);if(const J* game_id=member(root,"platform_game_id")){if(auto* number=std::get_if<double>(&game_id->v);number && *number>=0 && *number<=9007199254740991.0)doc.platform_game_id=static_cast<uint64_t>(*number);}doc.engine_version=engine;
 if(const J* world=member(root,"world"))doc.world_json=dump_json(*world);
 auto*inst=member(root,"instances");if(!inst){err="instances array missing";return false;}auto*a=std::get_if<J::Arr>(&inst->v);if(!a||a->size()>100000){err="instances must be an array of at most 100000 entries";return false;}
 size_t instance_index=0;for(const auto&v:*a){Instance it;getstr(v,"id",it.id);getstr(v,"parent_id",it.parent_id);if(it.id.empty())it.id="legacy-"+std::to_string(++instance_index);if(!getstr(v,"class",it.class_name) && !getstr(v,"class_name",it.class_name)){err="instance class/class_name missing";return false;}if(!getstr(v,"name",it.name)||it.class_name.empty()||it.name.empty()||it.class_name.size()>128||it.name.size()>128){err="instance class/name must contain 1-128 characters";return false;}auto*t=member(v,"transform");if(t){auto*ta=std::get_if<J::Arr>(&t->v);if(!ta||ta->size()!=16){err="instance transform must contain 16 numbers when provided";return false;}for(int k=0;k<16;k++){auto*n=std::get_if<double>(&(*ta)[k].v);if(!n||!std::isfinite(*n)||std::fabs(*n)>std::numeric_limits<float>::max()){err="invalid transform number";return false;}it.transform[k]=static_cast<float>(*n);}}auto*props=member(v,"properties");if(props){auto*po=std::get_if<J::Obj>(&props->v);if(!po){err="instance properties must be an object";return false;}it.properties_json=dump_json(*props);for(const auto&kv:*po){auto*x=std::get_if<std::string>(&kv.second.v);if(x)it.properties[kv.first]=*x;}}doc.instances.push_back(std::move(it));}
 auto*assets=member(root,"assets");if(assets){auto*aa=std::get_if<J::Arr>(&assets->v);if(!aa||aa->size()>10000){err="assets must be an array of at most 10000 entries";return false;}for(const auto&v:*aa){Asset a;getstr(v,"kind",a.kind);getstr(v,"id",a.id);getstr(v,"data_b64",a.data_b64);doc.assets.push_back(std::move(a));}}
 auto*binaryAssets=member(root,"binary_assets");if(binaryAssets){auto*ba=std::get_if<J::Arr>(&binaryAssets->v);if(!ba||ba->size()>10000){err="binary_assets must be an array of at most 10000 entries";return false;}for(const auto&v:*ba){BinaryAssetRef a;getstr(v,"id",a.id);getstr(v,"kind",a.kind);getstr(v,"instance_id",a.instance_id);getstr(v,"vertex_format",a.vertex_format);getstr(v,"index_format",a.index_format);getstr(v,"mime_type",a.mime_type);getstr(v,"owner_asset_id",a.owner_asset_id);getstr(v,"texture_slot",a.texture_slot);getstr(v,"asset_role",a.asset_role);getstr(v,"attachment_name",a.attachment_name);if(!get_optional_float_array(v,"attachment_translation",a.attachment_translation,3)||!get_optional_float_array(v,"attachment_rotation",a.attachment_rotation,4)||!get_optional_float_array(v,"attachment_scale",a.attachment_scale,3)||!get_optional_float_array(v,"base_color",a.base_color,4)||!get_optional_float_array(v,"emissive",a.emissive,3)||!get_optional_float(v,"metallic",a.metallic)||!get_optional_float(v,"roughness",a.roughness)||!get_optional_float(v,"alpha_cutoff",a.alpha_cutoff)||!get_optional_float(v,"normal_scale",a.normal_scale)||!get_optional_float(v,"occlusion_strength",a.occlusion_strength)||!get_optional_bool(v,"double_sided",a.double_sided)){err="binary asset attachment/material fields contain invalid values";return false;}getstr(v,"alpha_mode",a.alpha_mode);if(!get_u32(v,"material_index",a.material_index)||!get_u64(v,"vertex_offset",a.vertex_offset)||!get_u64(v,"vertex_length",a.vertex_length)||!get_u64(v,"index_offset",a.index_offset)||!get_u64(v,"index_length",a.index_length)||!get_u64(v,"data_offset",a.data_offset)||!get_u64(v,"data_length",a.data_length)||!get_u32(v,"vertex_count",a.vertex_count)||!get_u32(v,"vertex_stride",a.vertex_stride)||!get_u32(v,"index_count",a.index_count)){err="binary asset metadata contains a missing or invalid integer field";return false;}doc.binary_assets.push_back(std::move(a));}}
 if (!validate_instance_hierarchy(doc, err)) return false;
 return true;
}
bool validate_instance_hierarchy(const ATDocument& doc, std::string& err) {
 if (doc.instances.size() > 100000) { err = "document contains more than 100000 instances"; return false; }
 std::unordered_map<std::string, size_t> ids;
 ids.reserve(doc.instances.size());
 for (size_t i = 0; i < doc.instances.size(); ++i) {
  const auto& instance = doc.instances[i];
  if (instance.id.size() > 128 || instance.parent_id.size() > 128) {
   err = "instance identifier exceeds 128 characters"; return false;
  }
  if (!instance.id.empty() && !ids.emplace(instance.id, i).second) {
   err = "duplicate instance identifier: " + instance.id; return false;
  }
 }
 for (size_t i = 0; i < doc.instances.size(); ++i) {
  const auto& instance = doc.instances[i];
  if (instance.parent_id.empty()) continue;
  if (instance.id.empty()) { err = "instance with a parent_id must also have an id"; return false; }
  if (instance.parent_id == instance.id) { err = "instance cannot be its own parent"; return false; }
  if (ids.find(instance.parent_id) == ids.end()) {
   err = "instance references a missing parent: " + instance.parent_id; return false;
  }
 }
 // An iterative color walk avoids unbounded recursion for deeply nested files.
 std::vector<unsigned char> state(doc.instances.size(), 0);
 for (size_t start = 0; start < doc.instances.size(); ++start) {
  if (state[start] == 2) continue;
  std::vector<size_t> path;
  size_t current = start;
  for (;;) {
   if (state[current] == 1) { err = "DataModel contains a parent cycle"; return false; }
   if (state[current] == 2) break;
   state[current] = 1;
   path.push_back(current);
   const auto& parent_id = doc.instances[current].parent_id;
   if (parent_id.empty()) break;
   current = ids.at(parent_id);
  }
  for (const size_t index : path) state[index] = 2;
 }
 return true;
}

bool validate_binary_assets(const ATDocument& doc, std::size_t tail_size, bool has_tail, std::string& err) {
 if (doc.binary_assets.size() > 10000) { err = "too many ATPF binary asset references"; return false; }
 if (!has_tail && !doc.binary_assets.empty()) { err = "binary_assets are only valid in ATPF places with a binary tail"; return false; }
 std::unordered_map<std::string, bool> ids;
 std::unordered_map<std::string, bool> meshIds;
 std::unordered_map<std::string, std::string> instances;
 for (const auto& instance : doc.instances) instances.emplace(instance.id, instance.class_name);
 for (const auto& asset : doc.binary_assets) {
  if (asset.id.empty() || asset.id.size() > 128 || !ids.emplace(asset.id, true).second) {
   err = "binary asset IDs must be unique non-empty strings of at most 128 characters"; return false;
  }
  if (asset.asset_role.size() > 64 || asset.attachment_name.size() > 128) {
   err = "binary asset role or attachment name exceeds its length limit"; return false;
  }
  for (float value : asset.attachment_translation) if (!std::isfinite(value)) { err = "binary asset attachment translation is non-finite"; return false; }
  for (float value : asset.attachment_rotation) if (!std::isfinite(value)) { err = "binary asset attachment rotation is non-finite"; return false; }
  for (float value : asset.attachment_scale) if (!std::isfinite(value) || std::fabs(value) > 10000.0f) { err = "binary asset attachment scale is invalid"; return false; }
  for (float value : asset.base_color) if (!std::isfinite(value) || value < 0.0f || value > 1.0f) { err = "binary mesh base color must use finite normalized channels"; return false; }
  for (float value : asset.emissive) if (!std::isfinite(value) || value < 0.0f || value > 1.0f) { err = "binary mesh emissive factor must use finite normalized channels"; return false; }
  if (!std::isfinite(asset.metallic) || asset.metallic < 0.0f || asset.metallic > 1.0f ||
      !std::isfinite(asset.roughness) || asset.roughness < 0.04f || asset.roughness > 1.0f ||
      !std::isfinite(asset.alpha_cutoff) || asset.alpha_cutoff < 0.0f || asset.alpha_cutoff > 1.0f ||
      !std::isfinite(asset.normal_scale) || asset.normal_scale < 0.0f || asset.normal_scale > 8.0f ||
      !std::isfinite(asset.occlusion_strength) || asset.occlusion_strength < 0.0f || asset.occlusion_strength > 1.0f ||
      (asset.alpha_mode != "OPAQUE" && asset.alpha_mode != "MASK" && asset.alpha_mode != "BLEND")) {
   err = "binary mesh PBR factors or alpha mode are outside supported ranges"; return false;
  }
  if (asset.kind == "mesh") {
   const uint32_t expectedStride = asset.vertex_format == "P3F32" ? 12u :
       asset.vertex_format == "P3N3F32" ? 24u : asset.vertex_format == "P3N3UV2F32" ? 32u : 0u;
   if (!expectedStride || asset.vertex_stride != expectedStride || asset.vertex_count == 0 || asset.index_count == 0 ||
       (asset.index_format != "U16" && asset.index_format != "U32") || asset.material_index > 1024u) {
    err = "binary mesh must use P3F32, P3N3F32 or P3N3UV2F32 vertices and U16/U32 indices"; return false;
   }
   const uint64_t expectedVertexBytes = static_cast<uint64_t>(asset.vertex_count) * asset.vertex_stride;
   const uint64_t expectedIndexBytes = static_cast<uint64_t>(asset.index_count) * (asset.index_format == "U16" ? 2u : 4u);
   if (expectedVertexBytes != asset.vertex_length || expectedIndexBytes != asset.index_length ||
       asset.vertex_offset > tail_size || asset.vertex_length > tail_size - asset.vertex_offset ||
       asset.index_offset > tail_size || asset.index_length > tail_size - asset.index_offset || asset.instance_id.empty()) {
    err = "binary mesh buffer ranges, counts, or instance_id do not match the ATPF tail"; return false;
   }
   const auto instance = instances.find(asset.instance_id);
   if (instance == instances.end() || instance->second != "MeshPart") {
    err = "binary mesh instance_id must reference an existing MeshPart instance"; return false;
   }
   if (asset.index_count % 3u != 0u) { err = "binary mesh index_count must describe complete triangles"; return false; }
   const auto* tail = doc.binary_tail.data();
   for (uint32_t index = 0; index < asset.index_count; ++index) {
    uint32_t vertexIndex = 0;
    const uint64_t offset = asset.index_offset + static_cast<uint64_t>(index) * (asset.index_format == "U16" ? 2u : 4u);
    if (asset.index_format == "U16") {
     vertexIndex = static_cast<uint32_t>(tail[offset]) | (static_cast<uint32_t>(tail[offset + 1]) << 8);
    } else {
     vertexIndex = static_cast<uint32_t>(tail[offset]) | (static_cast<uint32_t>(tail[offset + 1]) << 8) |
                   (static_cast<uint32_t>(tail[offset + 2]) << 16) | (static_cast<uint32_t>(tail[offset + 3]) << 24);
    }
    if (vertexIndex >= asset.vertex_count) { err = "binary mesh index references a vertex outside its declared vertex range"; return false; }
   }
   meshIds.emplace(asset.id, true);
  } else if (asset.kind == "texture") {
   if (asset.owner_asset_id.empty() || (asset.texture_slot != "baseColor" && asset.texture_slot != "metallicRoughness" && asset.texture_slot != "normal" && asset.texture_slot != "occlusion" && asset.texture_slot != "emissive") || asset.data_length == 0 || asset.data_offset > tail_size || asset.data_length > tail_size - asset.data_offset || asset.material_index > 1024u ||
       (asset.mime_type != "image/png" && asset.mime_type != "image/jpeg" && asset.mime_type != "image/webp")) {
    err = "binary texture must reference a bounded PNG, JPEG or WebP range in the ATPF tail"; return false;
   }
  } else {
   err = "unsupported ATPF binary asset kind (expected mesh or texture)"; return false;
  }
 }
 for (const auto& asset : doc.binary_assets) {
  if (asset.kind == "texture" && meshIds.find(asset.owner_asset_id) == meshIds.end()) {
   err = "binary texture owner_asset_id must reference a mesh binary asset in this place"; return false;
  }
 }
 return true;
}

bool read_container_bytes(const std::string& raw, const char magic[4], ATDocument& doc,
                          std::string& err, bool tail) {
    if (raw.size() < 12 || raw.size() > (tail ? kMaxPlaceBytes : kMaxAssetBytes) ||
        std::memcmp(raw.data(), magic, 4) != 0) {
        err = "invalid file magic/header or file exceeds its size limit";
        return false;
    }
    const auto* header = reinterpret_cast<const unsigned char*>(raw.data() + 4);
    const uint32_t version = static_cast<uint32_t>(header[0]) |
        (static_cast<uint32_t>(header[1]) << 8) |
        (static_cast<uint32_t>(header[2]) << 16) |
        (static_cast<uint32_t>(header[3]) << 24);
    const uint32_t payload_size = static_cast<uint32_t>(header[4]) |
        (static_cast<uint32_t>(header[5]) << 8) |
        (static_cast<uint32_t>(header[6]) << 16) |
        (static_cast<uint32_t>(header[7]) << 24);
    if (version != kVersion) { err = "unsupported format version"; return false; }
    const uint64_t remaining = static_cast<uint64_t>(raw.size() - 12);
    if (static_cast<uint64_t>(payload_size) > remaining || (!tail && payload_size != remaining)) {
        err = "format payload length is invalid or exceeds its size limit";
        return false;
    }
    const std::string json(raw.data() + 12, payload_size);
    ATDocument parsed;
    if (!parse_doc(json, parsed, err)) return false;
    if (tail) {
        parsed.binary_tail.assign(raw.begin() + static_cast<std::ptrdiff_t>(12u + payload_size), raw.end());
    }
    if (!validate_binary_assets(parsed, parsed.binary_tail.size(), tail, err)) return false;
    doc = std::move(parsed);
    return true;
}

bool read_container(const std::string& path, const char magic[4], ATDocument& doc,
                    std::string& err, bool tail) {
    std::ifstream file(path, std::ios::binary);
    if (!file) { err = "cannot open " + path; return false; }
    file.seekg(0, std::ios::end);
    const std::streamoff file_size = file.tellg();
    const uint64_t maximum = tail ? kMaxPlaceBytes : kMaxAssetBytes;
    if (file_size < 12 || static_cast<uint64_t>(file_size) > maximum) {
        err = "file is truncated or exceeds its size limit";
        return false;
    }
    file.seekg(0, std::ios::beg);
    std::string raw(static_cast<std::size_t>(file_size), '\0');
    file.read(raw.data(), static_cast<std::streamsize>(raw.size()));
    if (!file) { err = "could not read complete file"; return false; }
    return read_container_bytes(raw, magic, doc, err, tail);
}

bool write_container(const std::string& path, const char magic[4], const ATDocument& doc, std::string& err, bool tail) {
 if (!validate_instance_hierarchy(doc, err)) return false;
 if (!validate_binary_assets(doc, doc.binary_tail.size(), tail, err)) return false;
 std::string json = doc_to_json(doc);
 const uint64_t max_file_size = tail ? kMaxPlaceBytes : kMaxAssetBytes;
 const uint64_t file_size = 12ULL + static_cast<uint64_t>(json.size()) + (tail ? doc.binary_tail.size() : 0ULL);
 if (json.empty() || file_size > max_file_size || json.size() > UINT32_MAX) {
  err = tail ? "ATPF document exceeds 200 MiB" : "model document exceeds 50 MiB";
  return false;
 }
 std::ofstream file(path, std::ios::binary | std::ios::trunc);
 if (!file) { err = "cannot open " + path; return false; }
 // Write the magic + size fields in the established little-endian layout.
 file.write(magic, 4);
 put_u32le(file, kVersion);
 put_u32le(file, static_cast<uint32_t>(json.size()));
 file.write(json.data(), static_cast<std::streamsize>(json.size()));
 if (tail && !doc.binary_tail.empty()) file.write(reinterpret_cast<const char*>(doc.binary_tail.data()), static_cast<std::streamsize>(doc.binary_tail.size()));
 if (!file) { err = "failed writing file"; return false; }
 return true;
}

std::string b64encode(const std::string&in){static const char*t="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";std::string o;for(size_t i=0;i<in.size();i+=3){unsigned a=(unsigned char)in[i],b=i+1<in.size()?(unsigned char)in[i+1]:0,c=i+2<in.size()?(unsigned char)in[i+2]:0;o+=t[a>>2];o+=t[((a&3)<<4)|(b>>4)];o+=i+1<in.size()?t[((b&15)<<2)|(c>>6)]:'=';o+=i+2<in.size()?t[c&63]:'=';}return o;}
bool b64decode(const std::string& source, std::string& output) {
    static constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string clean;
    clean.reserve(source.size());
    for (unsigned char ch : source) {
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') continue;
        clean.push_back(static_cast<char>(ch));
    }
    if (clean.empty() || (clean.size() % 4) != 0) return false;
    output.clear();
    output.reserve((clean.size() / 4) * 3);
    for (std::size_t i = 0; i < clean.size(); i += 4) {
        const bool last = i + 4 == clean.size();
        const auto a = alphabet.find(clean[i]);
        const auto b = alphabet.find(clean[i + 1]);
        if (a == std::string_view::npos || b == std::string_view::npos) return false;
        const bool pad2 = clean[i + 2] == '=';
        const bool pad3 = clean[i + 3] == '=';
        if ((pad2 || pad3) && !last) return false;
        if (pad2 && !pad3) return false;
        const auto c = pad2 ? 0u : alphabet.find(clean[i + 2]);
        const auto d = pad3 ? 0u : alphabet.find(clean[i + 3]);
        if (c == std::string_view::npos || d == std::string_view::npos) return false;
        if (pad2 && (b & 0x0fu) != 0u) return false;
        if (!pad2 && pad3 && (c & 0x03u) != 0u) return false;
        const uint32_t value = (static_cast<uint32_t>(a) << 18u) |
            (static_cast<uint32_t>(b) << 12u) |
            (static_cast<uint32_t>(c) << 6u) | static_cast<uint32_t>(d);
        output.push_back(static_cast<char>((value >> 16u) & 0xffu));
        if (!pad2) output.push_back(static_cast<char>((value >> 8u) & 0xffu));
        if (!pad3) output.push_back(static_cast<char>(value & 0xffu));
    }
    return true;
}
}
bool write_atpf(const std::string& path, const ATDocument& doc, std::string& err) {
    return write_container(path, kMagicATPF, doc, err, true);
}
bool read_atpf(const std::string& path, ATDocument& doc, std::string& err) {
    return read_container(path, kMagicATPF, doc, err, true);
}
bool read_atpf_bytes(const std::string& bytes, ATDocument& doc, std::string& err) {
    return read_container_bytes(bytes, kMagicATPF, doc, err, true);
}
bool write_atpm(const std::string& path, const ATDocument& doc, std::string& err) {
    return write_container(path, kMagicATPM, doc, err, false);
}
bool read_atpm(const std::string& path, ATDocument& doc, std::string& err) {
    return read_container(path, kMagicATPM, doc, err, false);
}
bool read_atpm_bytes(const std::string& bytes, ATDocument& doc, std::string& err) {
    return read_container_bytes(bytes, kMagicATPM, doc, err, false);
}
bool write_atml(const std::string& path, const ATDocument& doc, std::string& err) {
    return write_container(path, kMagicATML, doc, err, false);
}
bool read_atml(const std::string& path, ATDocument& doc, std::string& err) {
    return read_container(path, kMagicATML, doc, err, false);
}
bool read_atml_bytes(const std::string& bytes, ATDocument& doc, std::string& err) {
    return read_container_bytes(bytes, kMagicATML, doc, err, false);
}

bool write_atxm(const std::string& path, const ATDocument& doc, std::string& err) {
    if (!validate_instance_hierarchy(doc, err)) return false;
    const std::string json = doc_to_json(doc);
    if (json.empty()) { err = "document is empty or invalid"; return false; }
    const std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<altoria format=\"atxm\" version=\"1\"><payload>" + b64encode(json) +
        "</payload></altoria>\n";
    if (xml.size() > kMaxAssetBytes) { err = "ATXM document exceeds 50 MiB"; return false; }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) { err = "cannot open " + path; return false; }
    file.write(xml.data(), static_cast<std::streamsize>(xml.size()));
    if (!file) { err = "failed writing ATXM document"; return false; }
    return true;
}

bool read_atxm_bytes(const std::string& xml, ATDocument& doc, std::string& err) {
    if (xml.empty() || xml.size() > kMaxAssetBytes) {
        err = "ATXM is empty or exceeds 50 MiB size limit";
        return false;
    }
    // Parse the small, deliberately constrained XML envelope without accepting
    // DTDs/entities. Attribute order and either quote style are both legal XML.
    const auto rootStart = xml.find("<altoria");
    if (rootStart == std::string::npos ||
        (rootStart + 8 < xml.size() && !std::isspace(static_cast<unsigned char>(xml[rootStart + 8])) && xml[rootStart + 8] != '>')) {
        err = "ATXM root element is missing";
        return false;
    }
    const auto rootEnd = xml.find('>', rootStart + 8);
    if (rootEnd == std::string::npos) { err = "ATXM root element is truncated"; return false; }
    const std::string attributes = xml.substr(rootStart + 8, rootEnd - (rootStart + 8));
    const auto readAttribute = [&](std::string_view name) -> std::string {
        std::size_t cursor = 0;
        while ((cursor = attributes.find(name, cursor)) != std::string::npos) {
            const bool leftBoundary = cursor == 0 || std::isspace(static_cast<unsigned char>(attributes[cursor - 1]));
            std::size_t p = cursor + name.size();
            if (!leftBoundary) { cursor = p; continue; }
            while (p < attributes.size() && std::isspace(static_cast<unsigned char>(attributes[p]))) ++p;
            if (p >= attributes.size() || attributes[p++] != '=') { cursor = p; continue; }
            while (p < attributes.size() && std::isspace(static_cast<unsigned char>(attributes[p]))) ++p;
            if (p >= attributes.size() || (attributes[p] != '\"' && attributes[p] != '\'')) return {};
            const char quote = attributes[p++];
            const auto finish = attributes.find(quote, p);
            if (finish == std::string::npos) return {};
            return attributes.substr(p, finish - p);
        }
        return {};
    };
    if (readAttribute("format") != "atxm" || readAttribute("version") != "1") {
        err = "unsupported or invalid ATXM root attributes";
        return false;
    }
    const auto payloadStartTag = xml.find("<payload>", rootEnd + 1);
    const auto payloadEndTag = xml.find("</payload>", payloadStartTag == std::string::npos ? rootEnd + 1 : payloadStartTag + 9);
    if (payloadStartTag == std::string::npos || payloadEndTag == std::string::npos || payloadEndTag < payloadStartTag + 9) {
        err = "ATXM payload element is missing or malformed";
        return false;
    }
    const auto rootClose = xml.find("</altoria>", payloadEndTag + 10);
    if (rootClose == std::string::npos) { err = "ATXM root closing element is missing"; return false; }
    const std::string trailing = xml.substr(rootClose + 10);
    if (trailing.find_first_not_of(" \t\r\n") != std::string::npos) {
        err = "unexpected content after ATXM root element";
        return false;
    }
    const std::string encoded = xml.substr(payloadStartTag + 9, payloadEndTag - (payloadStartTag + 9));
    std::string json;
    if (!b64decode(encoded, json) || json.size() > kMaxAssetBytes) {
        err = "ATXM base64 payload is invalid or exceeds its size limit";
        return false;
    }
    return parse_doc(json, doc, err);
}

bool read_atxm(const std::string& path, ATDocument& doc, std::string& err) {
    std::ifstream file(path, std::ios::binary);
    if (!file) { err = "cannot open " + path; return false; }
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size <= 0 || static_cast<uint64_t>(size) > kMaxAssetBytes) {
        err = "ATXM is empty or exceeds 50 MiB size limit";
        return false;
    }
    file.seekg(0, std::ios::beg);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!file) { err = "could not read complete ATXM document"; return false; }
    return read_atxm_bytes(bytes, doc, err);
}

std::string generate_instance_id() {
    static std::atomic<uint64_t> counter{0};
    const auto ticks = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    return std::string("ap-") + std::to_string(ticks) + "-" +
           std::to_string(counter.fetch_add(1, std::memory_order_relaxed));
}

} // namespace altoria

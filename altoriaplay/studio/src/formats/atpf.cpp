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
std::string doc_to_json(const ATDocument&d){
 std::ostringstream o;o<<"{\"name\":\""<<escape_json(d.name)<<"\",\"description\":\""<<escape_json(d.description)<<"\",\"platform_game_id\":"<<d.platform_game_id<<",\"engine_version\":\""<<escape_json(d.engine_version)<<"\"";
 if(!d.world_json.empty())o<<",\"world\":"<<d.world_json;
 o<<",\"instances\":[";
 for(size_t i=0;i<d.instances.size();++i){if(i)o<<",";const auto&it=d.instances[i];o<<"{\"id\":\""<<escape_json(it.id)<<"\",\"parent_id\":\""<<escape_json(it.parent_id)<<"\",\"class\":\""<<escape_json(it.class_name)<<"\",\"name\":\""<<escape_json(it.name)<<"\",\"transform\":[";
 for(int k=0;k<16;++k){if(k)o<<",";if(!std::isfinite(it.transform[k]))return {};o<<it.transform[k];}o<<"],\"properties\":";if(!it.properties_json.empty())o<<it.properties_json;else{o<<"{";bool first=true;for(const auto&p:it.properties){if(!first)o<<",";first=false;o<<"\""<<escape_json(p.first)<<"\":\""<<escape_json(p.second)<<"\"";}o<<"}";}o<<"}";
 }o<<"],\"assets\":[";
 for(size_t i=0;i<d.assets.size();++i){if(i)o<<",";const auto&a=d.assets[i];o<<"{\"kind\":\""<<escape_json(a.kind)<<"\",\"id\":\""<<escape_json(a.id)<<"\",\"data_b64\":\""<<escape_json(a.data_b64)<<"\"}";}
 o<<"]}";return o.str();
}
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
const J* member(const J&j,const char*k){auto*o=std::get_if<J::Obj>(&j.v);if(!o)return nullptr;auto i=o->find(k);return i==o->end()?nullptr:&i->second;}
bool getstr(const J&j,const char*k,std::string&o){auto*x=member(j,k);if(!x)return false;auto*s=std::get_if<std::string>(&x->v);if(!s)return false;o=*s;return true;}
bool validate_instance_hierarchy(const ATDocument& doc, std::string& err);
bool parse_doc(const std::string&json,ATDocument&doc,std::string&err){J root;Parser p(json);if(!p.parse(root)){err="invalid JSON document";return false;}std::string name,engine;if(!getstr(root,"name",name)||!getstr(root,"engine_version",engine)){err="document name or engine_version missing";return false;}doc=ATDocument{};doc.name=name;getstr(root,"description",doc.description);if(const J* game_id=member(root,"platform_game_id")){if(auto* number=std::get_if<double>(&game_id->v);number && *number>=0 && *number<=9007199254740991.0)doc.platform_game_id=static_cast<uint64_t>(*number);}doc.engine_version=engine;
 if(const J* world=member(root,"world"))doc.world_json=dump_json(*world);
 auto*inst=member(root,"instances");if(!inst){err="instances array missing";return false;}auto*a=std::get_if<J::Arr>(&inst->v);if(!a||a->size()>100000){err="instances must be an array of at most 100000 entries";return false;}
 size_t instance_index=0;for(const auto&v:*a){Instance it;getstr(v,"id",it.id);getstr(v,"parent_id",it.parent_id);if(it.id.empty())it.id="legacy-"+std::to_string(++instance_index);if(!getstr(v,"class",it.class_name)||!getstr(v,"name",it.name)){err="instance class/name missing";return false;}auto*t=member(v,"transform");auto*ta=t?std::get_if<J::Arr>(&t->v):nullptr;if(!ta||ta->size()!=16){err="instance transform must contain 16 numbers";return false;}for(int k=0;k<16;k++){auto*n=std::get_if<double>(&(*ta)[k].v);if(!n||!std::isfinite(*n)||std::fabs(*n)>std::numeric_limits<float>::max()){err="invalid transform number";return false;}it.transform[k]=static_cast<float>(*n);}auto*props=member(v,"properties");if(props){auto*po=std::get_if<J::Obj>(&props->v);if(!po){err="instance properties must be an object";return false;}it.properties_json=dump_json(*props);for(const auto&kv:*po){auto*x=std::get_if<std::string>(&kv.second.v);if(x)it.properties[kv.first]=*x;}}doc.instances.push_back(std::move(it));}
 auto*assets=member(root,"assets");if(assets){auto*aa=std::get_if<J::Arr>(&assets->v);if(!aa||aa->size()>10000){err="assets must be an array of at most 10000 entries";return false;}for(const auto&v:*aa){Asset a;getstr(v,"kind",a.kind);getstr(v,"id",a.id);getstr(v,"data_b64",a.data_b64);doc.assets.push_back(std::move(a));}}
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

bool read_container(const std::string& path, const char magic[4], ATDocument& doc, std::string& err, bool tail) {
 std::ifstream f(path, std::ios::binary);
 if (!f) { err = "cannot open " + path; return false; }
 char m[4]; uint32_t version = 0, payload_size = 0;
 f.read(m, 4);
 if (!f || !get_u32le(f, version) || !get_u32le(f, payload_size) || std::memcmp(m, magic, 4)) {
  err = "invalid file magic/header"; return false;
 }
 if (version != kVersion) { err = "unsupported format version"; return false; }
 const uint64_t max_file_size = tail ? kMaxPlaceBytes : kMaxAssetBytes;
 f.seekg(0, std::ios::end);
 const std::streamoff file_size = f.tellg();
 if (file_size < 12 || static_cast<uint64_t>(file_size) > max_file_size ||
     static_cast<uint64_t>(payload_size) > static_cast<uint64_t>(file_size - 12) ||
     (!tail && static_cast<uint64_t>(payload_size) != static_cast<uint64_t>(file_size - 12))) {
  err = "format payload length is invalid or exceeds its size limit"; return false;
 }
 f.seekg(12, std::ios::beg);
 std::string json(payload_size, '\0');
 f.read(json.data(), static_cast<std::streamsize>(payload_size));
 if (!f) { err = "truncated format payload"; return false; }
 if (!parse_doc(json, doc, err)) return false;
 if (tail) {
  std::vector<uint8_t> binary_tail((std::istreambuf_iterator<char>(f)), {});
  doc.binary_tail = std::move(binary_tail);
 }
 return true;
}

bool write_container(const std::string& path, const char magic[4], const ATDocument& doc, std::string& err, bool tail) {
 if (!validate_instance_hierarchy(doc, err)) return false;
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
bool b64decode(const std::string&s,std::string&o){static const std::string t="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";int val=0,bits=-8;for(char c:s){if(c=='=')break;auto p=t.find(c);if(p==std::string::npos)return false;val=(val<<6)+(int)p;bits+=6;if(bits>=0){o+=(char)((val>>bits)&255);bits-=8;}}return true;}
}
bool write_atpf(const std::string&p,const ATDocument&d,std::string&e){return write_container(p,kMagicATPF,d,e,true);}
bool read_atpf(const std::string&p,ATDocument&d,std::string&e){return read_container(p,kMagicATPF,d,e,true);}
bool write_atpm(const std::string&p,const ATDocument&d,std::string&e){return write_container(p,kMagicATPM,d,e,false);}
bool read_atpm(const std::string&p,ATDocument&d,std::string&e){return read_container(p,kMagicATPM,d,e,false);}

bool write_atml(const std::string& p, const ATDocument& d, std::string& e) { return write_container(p, kMagicATML, d, e, false); }
bool read_atml(const std::string& p, ATDocument& d, std::string& e) { return read_container(p, kMagicATML, d, e, false); }
bool write_atxm(const std::string&path,const ATDocument&doc,std::string&err){if(!validate_instance_hierarchy(doc,err))return false;std::string j=doc_to_json(doc);if(j.empty()){err="document is empty or invalid";return false;}std::string x="<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<altoria format=\"atxm\" version=\"1\"><payload>"+b64encode(j)+"</payload></altoria>\n";if(x.size()>kMaxAssetBytes){err="ATXM document exceeds 50 MiB";return false;}std::ofstream f(path,std::ios::binary|std::ios::trunc);if(!f){err="cannot open "+path;return false;}f.write(x.data(),x.size());return (bool)f;}
bool read_atxm(const std::string&path,ATDocument&doc,std::string&err){std::ifstream f(path,std::ios::binary);if(!f){err="cannot open "+path;return false;}std::string x((std::istreambuf_iterator<char>(f)),{});if(x.size()>kMaxAssetBytes){err="ATXM exceeds 50 MiB size limit";return false;}auto a=x.find("<altoria");auto p=x.find("<payload>");auto q=x.find("</payload>");if(a==std::string::npos||p==std::string::npos||q==std::string::npos||q<p+9||x.find("format=\"atxm\"",a)==std::string::npos||x.find("version=\"1\"",a)==std::string::npos){err="invalid ATXM document";return false;}std::string j;if(!b64decode(x.substr(p+9,q-(p+9)),j)){err="invalid ATXM base64 payload";return false;}return parse_doc(j,doc,err);}
std::string generate_instance_id() {
    static std::atomic<uint64_t> counter{0};
    const auto ticks = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    return std::string("ap-") + std::to_string(ticks) + "-" +
           std::to_string(counter.fetch_add(1, std::memory_order_relaxed));
}

} // namespace altoria

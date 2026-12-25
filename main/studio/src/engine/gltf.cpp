#include "engine/mesh.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <functional>
#include <limits>
#include <map>
#include <sstream>
#include <string_view>
#include <utility>

namespace altoria::engine {
namespace {
void include_mesh_bounds(MeshData& mesh, const MeshVertex& vertex) {
    for (int axis=0; axis<3; ++axis) {
        mesh.bounds_min[axis]=std::min(mesh.bounds_min[axis],vertex.position[axis]);
        mesh.bounds_max[axis]=std::max(mesh.bounds_max[axis],vertex.position[axis]);
    }
}
constexpr std::uint32_t kGlbMagic = 0x46546c67u;
constexpr std::uint32_t kJsonChunk = 0x4e4f534au;
constexpr std::uint32_t kBinChunk = 0x004e4942u;
constexpr std::size_t kMaxJsonDepth = 96;

struct Json {
    enum class Kind { Null, Boolean, Number, String, Array, Object } kind = Kind::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Json> array;
    std::map<std::string, Json> object;

    const Json* get(std::string_view key) const {
        if (kind != Kind::Object) return nullptr;
        const auto it = object.find(std::string(key));
        return it == object.end() ? nullptr : &it->second;
    }
    const Json* at(std::size_t index) const {
        return kind == Kind::Array && index < array.size() ? &array[index] : nullptr;
    }
    double number_or(double fallback) const { return kind == Kind::Number ? number : fallback; }
    std::string string_or(std::string fallback = {}) const { return kind == Kind::String ? string : std::move(fallback); }
};

void append_utf8(std::string& out, std::uint32_t codepoint) {
    if (codepoint <= 0x7fu) out.push_back(static_cast<char>(codepoint));
    else if (codepoint <= 0x7ffu) {
        out.push_back(static_cast<char>(0xc0u | (codepoint >> 6u)));
        out.push_back(static_cast<char>(0x80u | (codepoint & 0x3fu)));
    } else if (codepoint <= 0xffffu) {
        out.push_back(static_cast<char>(0xe0u | (codepoint >> 12u)));
        out.push_back(static_cast<char>(0x80u | ((codepoint >> 6u) & 0x3fu)));
        out.push_back(static_cast<char>(0x80u | (codepoint & 0x3fu)));
    } else {
        out.push_back(static_cast<char>(0xf0u | (codepoint >> 18u)));
        out.push_back(static_cast<char>(0x80u | ((codepoint >> 12u) & 0x3fu)));
        out.push_back(static_cast<char>(0x80u | ((codepoint >> 6u) & 0x3fu)));
        out.push_back(static_cast<char>(0x80u | (codepoint & 0x3fu)));
    }
}

class JsonParser {
public:
    explicit JsonParser(std::string_view text) : text_(text) {}
    bool parse(Json& value, std::string& error) {
        skip();
        if (!parse_value(value, 0)) { error = error_.empty() ? "invalid GLB JSON chunk" : error_; return false; }
        skip();
        if (position_ != text_.size()) { error = "unexpected trailing content in GLB JSON chunk"; return false; }
        return true;
    }
private:
    std::string_view text_;
    std::size_t position_ = 0;
    std::string error_;

    void skip() { while (position_ < text_.size() && (text_[position_] == ' ' || text_[position_] == '\t' || text_[position_] == '\r' || text_[position_] == '\n' || text_[position_] == '\0')) ++position_; }
    bool consume(char c) { skip(); if (position_ >= text_.size() || text_[position_] != c) return false; ++position_; return true; }
    bool hex4(std::uint32_t& value) {
        if (position_ + 4 > text_.size()) return false;
        value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[position_++]; value <<= 4u;
            if (c >= '0' && c <= '9') value |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') value |= static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= static_cast<std::uint32_t>(c - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool parse_string(std::string& out) {
        skip(); if (position_ >= text_.size() || text_[position_++] != '"') return false;
        out.clear();
        while (position_ < text_.size()) {
            const unsigned char c = static_cast<unsigned char>(text_[position_++]);
            if (c == '"') return true;
            if (c < 0x20u) return false;
            if (c != '\\') { out.push_back(static_cast<char>(c)); continue; }
            if (position_ >= text_.size()) return false;
            const char escape = text_[position_++];
            switch (escape) {
                case '"': out.push_back('"'); break; case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break; case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break; case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break; case 't': out.push_back('\t'); break;
                case 'u': {
                    std::uint32_t cp = 0; if (!hex4(cp)) return false;
                    if (cp >= 0xd800u && cp <= 0xdbffu) {
                        if (position_ + 2 > text_.size() || text_[position_] != '\\' || text_[position_ + 1] != 'u') return false;
                        position_ += 2; std::uint32_t low = 0; if (!hex4(low) || low < 0xdc00u || low > 0xdfffu) return false;
                        cp = 0x10000u + ((cp - 0xd800u) << 10u) + (low - 0xdc00u);
                    } else if (cp >= 0xdc00u && cp <= 0xdfffu) return false;
                    append_utf8(out, cp); break;
                }
                default: return false;
            }
        }
        return false;
    }
    bool parse_number(double& number) {
        const std::size_t start = position_;
        if (position_ < text_.size() && text_[position_] == '-') ++position_;
        if (position_ >= text_.size()) return false;
        if (text_[position_] == '0') ++position_;
        else {
            if (text_[position_] < '1' || text_[position_] > '9') return false;
            while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') ++position_;
        }
        if (position_ < text_.size() && text_[position_] == '.') {
            ++position_; const auto digits = position_;
            while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') ++position_;
            if (digits == position_) return false;
        }
        if (position_ < text_.size() && (text_[position_] == 'e' || text_[position_] == 'E')) {
            ++position_; if (position_ < text_.size() && (text_[position_] == '+' || text_[position_] == '-')) ++position_;
            const auto digits = position_;
            while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') ++position_;
            if (digits == position_) return false;
        }
        try { number = std::stod(std::string(text_.substr(start, position_ - start))); }
        catch (...) { return false; }
        return std::isfinite(number);
    }
    bool parse_value(Json& out, std::size_t depth) {
        if (depth > kMaxJsonDepth) { error_ = "GLB JSON nesting exceeds the safety limit"; return false; }
        skip(); if (position_ >= text_.size()) return false;
        const char c = text_[position_];
        if (c == '{') {
            ++position_; out.kind = Json::Kind::Object; skip(); if (consume('}')) return true;
            for (;;) {
                std::string key; if (!parse_string(key) || !consume(':')) return false;
                Json value; if (!parse_value(value, depth + 1)) return false;
                if (!out.object.emplace(std::move(key), std::move(value)).second) { error_ = "duplicate key in GLB JSON object"; return false; }
                if (consume('}')) return true;
                if (!consume(',')) return false;
            }
        }
        if (c == '[') {
            ++position_; out.kind = Json::Kind::Array; skip(); if (consume(']')) return true;
            for (;;) { Json value; if (!parse_value(value, depth + 1)) return false; out.array.push_back(std::move(value)); if (consume(']')) return true; if (!consume(',')) return false; }
        }
        if (c == '"') { out.kind = Json::Kind::String; return parse_string(out.string); }
        if (text_.substr(position_, 4) == "true") { position_ += 4; out.kind = Json::Kind::Boolean; out.boolean = true; return true; }
        if (text_.substr(position_, 5) == "false") { position_ += 5; out.kind = Json::Kind::Boolean; out.boolean = false; return true; }
        if (text_.substr(position_, 4) == "null") { position_ += 4; out.kind = Json::Kind::Null; return true; }
        out.kind = Json::Kind::Number; return parse_number(out.number);
    }
};

bool as_size(const Json* value, std::size_t& out, std::size_t fallback = 0) {
    if (!value) { out = fallback; return true; }
    if (value->kind != Json::Kind::Number || value->number < 0.0 || value->number > static_cast<double>((std::numeric_limits<std::size_t>::max)()) || std::floor(value->number) != value->number) return false;
    out = static_cast<std::size_t>(value->number); return true;
}

bool as_int(const Json* value, int& out, int fallback = 0) {
    if (!value) { out = fallback; return true; }
    if (value->kind != Json::Kind::Number || std::floor(value->number) != value->number || value->number < static_cast<double>((std::numeric_limits<int>::min)()) || value->number > static_cast<double>((std::numeric_limits<int>::max)())) return false;
    out = static_cast<int>(value->number); return true;
}

bool read_u32(const std::string& bytes, std::size_t offset, std::uint32_t& out) {
    if (offset > bytes.size() || bytes.size() - offset < 4) return false;
    const auto* p = reinterpret_cast<const unsigned char*>(bytes.data() + offset);
    out = std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8u) | (std::uint32_t(p[2]) << 16u) | (std::uint32_t(p[3]) << 24u);
    return true;
}
void append_u32(std::string& out, std::uint32_t value) {
    out.push_back(static_cast<char>(value & 0xffu)); out.push_back(static_cast<char>((value >> 8u) & 0xffu));
    out.push_back(static_cast<char>((value >> 16u) & 0xffu)); out.push_back(static_cast<char>((value >> 24u) & 0xffu));
}
void append_float(std::string& out, float value) {
    std::uint32_t bits = 0; std::memcpy(&bits, &value, sizeof(bits)); append_u32(out, bits);
}

struct BufferView { std::size_t offset=0, length=0, stride=0; };
struct Accessor { int view=-1, component=0; std::size_t offset=0, count=0; std::string type; bool normalized=false; };

bool read_accessor_component(const Accessor& accessor, const BufferView& view, const std::string& binary,
                             std::size_t element, std::size_t component, float& out) {
    std::size_t componentSize = 0;
    switch (accessor.component) { case 5120: case 5121: componentSize=1; break; case 5122: case 5123: componentSize=2; break; case 5125: case 5126: componentSize=4; break; default: return false; }
    const std::size_t components = accessor.type == "SCALAR" ? 1 : accessor.type == "VEC2" ? 2 : accessor.type == "VEC3" ? 3 : accessor.type == "VEC4" ? 4 : accessor.type == "MAT4" ? 16 : 0;
    if (components == 0 || component >= components) return false;
    const std::size_t stride = view.stride == 0 ? componentSize * components : view.stride;
    if (stride < componentSize * components || element > (std::numeric_limits<std::size_t>::max)() / stride) return false;
    const std::size_t elementOffset = element * stride;
    const std::size_t componentOffset = component * componentSize;
    const std::size_t maxSize = (std::numeric_limits<std::size_t>::max)();
    if (accessor.offset > maxSize - elementOffset || accessor.offset + elementOffset > maxSize - componentOffset) return false;
    const std::size_t relative = accessor.offset + elementOffset + componentOffset;
    if (relative > view.length || componentSize > view.length - relative) return false;
    const std::size_t base = view.offset + relative;
    if (base > binary.size() || componentSize > binary.size() - base) return false;
    const auto* p = reinterpret_cast<const unsigned char*>(binary.data() + base);
    if (accessor.component == 5126) { std::uint32_t bits=0; if (!read_u32(binary, base, bits)) return false; std::memcpy(&out, &bits, sizeof(out)); }
    else if (accessor.component == 5121) out = accessor.normalized ? float(p[0]) / 255.0f : float(p[0]);
    else if (accessor.component == 5120) { const auto v = static_cast<std::int8_t>(p[0]); out = accessor.normalized ? std::max(-1.0f, float(v) / 127.0f) : float(v); }
    else if (accessor.component == 5123) { const std::uint16_t v = std::uint16_t(p[0]) | (std::uint16_t(p[1]) << 8u); out = accessor.normalized ? float(v) / 65535.0f : float(v); }
    else if (accessor.component == 5122) { const std::uint16_t bits = std::uint16_t(p[0]) | (std::uint16_t(p[1]) << 8u); const auto v = static_cast<std::int16_t>(bits); out = accessor.normalized ? std::max(-1.0f, float(v) / 32767.0f) : float(v); }
    else { std::uint32_t v=0; if (!read_u32(binary, base, v)) return false; out = float(v); }
    return std::isfinite(out);
}

struct Mat4 { float v[16]{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; };
Mat4 multiply(const Mat4& a, const Mat4& b) {
    Mat4 result{};
    for (int col=0; col<4; ++col) for (int row=0; row<4; ++row) {
        result.v[col*4+row]=0.0f;
        for (int k=0;k<4;++k) result.v[col*4+row]+=a.v[k*4+row]*b.v[col*4+k];
    }
    return result;
}
Mat4 node_matrix(const Json& node) {
    Mat4 m;
    if (const Json* matrix = node.get("matrix"); matrix && matrix->kind == Json::Kind::Array && matrix->array.size() == 16) {
        for (std::size_t i=0;i<16;++i) m.v[i]=static_cast<float>(matrix->array[i].number_or(i%5==0?1.0:0.0));
        return m;
    }
    float t[3]{}, s[3]{1,1,1}, q[4]{0,0,0,1};
    auto read_vec = [&](const char* name, float* dst, std::size_t count) {
        const Json* value=node.get(name); if (!value || value->kind!=Json::Kind::Array || value->array.size()!=count) return;
        for (std::size_t i=0;i<count;++i) dst[i]=static_cast<float>(value->array[i].number_or(dst[i]));
    };
    read_vec("translation",t,3); read_vec("scale",s,3); read_vec("rotation",q,4);
    const float x=q[0], y=q[1], z=q[2], w=q[3];
    m.v[0]=(1-2*y*y-2*z*z)*s[0]; m.v[1]=(2*x*y+2*w*z)*s[0]; m.v[2]=(2*x*z-2*w*y)*s[0];
    m.v[4]=(2*x*y-2*w*z)*s[1]; m.v[5]=(1-2*x*x-2*z*z)*s[1]; m.v[6]=(2*y*z+2*w*x)*s[1];
    m.v[8]=(2*x*z+2*w*y)*s[2]; m.v[9]=(2*y*z-2*w*x)*s[2]; m.v[10]=(1-2*x*x-2*y*y)*s[2];
    m.v[12]=t[0]; m.v[13]=t[1]; m.v[14]=t[2]; return m;
}
void transform_position(const Mat4& m, const float in[3], float out[3]) {
    out[0]=m.v[0]*in[0]+m.v[4]*in[1]+m.v[8]*in[2]+m.v[12];
    out[1]=m.v[1]*in[0]+m.v[5]*in[1]+m.v[9]*in[2]+m.v[13];
    out[2]=m.v[2]*in[0]+m.v[6]*in[1]+m.v[10]*in[2]+m.v[14];
}
void transform_normal(const Mat4& m, const float in[3], float out[3]) {
    const float a=m.v[0], b=m.v[4], c=m.v[8], d=m.v[1], e=m.v[5], f=m.v[9], g=m.v[2], h=m.v[6], i=m.v[10];
    const float det=a*(e*i-f*h)-b*(d*i-f*g)+c*(d*h-e*g);
    if (std::abs(det)<1e-10f) { out[0]=in[0]; out[1]=in[1]; out[2]=in[2]; return; }
    const float inv=1.0f/det;
    out[0]=((e*i-f*h)*in[0]+(f*g-d*i)*in[1]+(d*h-e*g)*in[2])*inv;
    out[1]=((c*h-b*i)*in[0]+(a*i-c*g)*in[1]+(b*g-a*h)*in[2])*inv;
    out[2]=((b*f-c*e)*in[0]+(c*d-a*f)*in[1]+(a*e-b*d)*in[2])*inv;
    const float len=std::sqrt(out[0]*out[0]+out[1]*out[1]+out[2]*out[2]);
    if (len>1e-10f) { out[0]/=len; out[1]/=len; out[2]/=len; } else { out[0]=0; out[1]=1; out[2]=0; }
}

bool json_escape(std::string_view value, std::string& out) {
    out.push_back('"');
    static constexpr char hex[]="0123456789abcdef";
    for (unsigned char c : value) {
        switch (c) {
            case '"': out += "\\\""; break; case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break; case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break; case '\r': out += "\\r"; break; case '\t': out += "\\t"; break;
            default: if (c < 0x20u) { out += "\\u00"; out.push_back(hex[c >> 4u]); out.push_back(hex[c & 0xfu]); } else out.push_back(static_cast<char>(c));
        }
    }
    out.push_back('"'); return true;
}
std::string float_json(float value) { std::ostringstream stream; stream << std::setprecision(9) << (std::isfinite(value) ? value : 0.0f); return stream.str(); }
void align4(std::string& bytes) { while ((bytes.size() & 3u) != 0u) bytes.push_back('\0'); }

} // namespace

bool is_glb(const std::string& source) {
    std::uint32_t magic=0, version=0, length=0;
    return read_u32(source,0,magic) && read_u32(source,4,version) && read_u32(source,8,length) &&
        magic==kGlbMagic && version==2 && length==source.size() && source.size()>=20;
}

bool parse_glb(const std::string& source, MeshData& output, std::string& error, std::size_t max_vertices) {
    if (source.size() < 20 || source.size() > 128u*1024u*1024u) { error="GLB is empty, truncated, or exceeds 128 MiB"; return false; }
    std::uint32_t magic=0, version=0, totalLength=0;
    if (!read_u32(source,0,magic)||!read_u32(source,4,version)||!read_u32(source,8,totalLength)||magic!=kGlbMagic||version!=2||totalLength!=source.size()) {
        error="invalid GLB header (expected glTF 2.0 binary container)"; return false;
    }
    std::string jsonText, binary; std::size_t offset=12; bool gotJson=false, gotBin=false;
    while (offset < source.size()) {
        std::uint32_t chunkLength=0, chunkType=0;
        if (!read_u32(source,offset,chunkLength)||!read_u32(source,offset+4,chunkType)) { error="truncated GLB chunk header"; return false; }
        offset += 8;
        if (chunkLength%4u!=0u || chunkLength>source.size()-offset) { error="invalid GLB chunk length or alignment"; return false; }
        if (chunkType==kJsonChunk) {
            if (gotJson || offset!=20) { error="GLB must contain exactly one leading JSON chunk"; return false; }
            jsonText.assign(source.data()+offset,chunkLength); gotJson=true;
        } else if (chunkType==kBinChunk) {
            if (!gotJson || gotBin) { error="GLB BIN chunk is duplicated or precedes JSON"; return false; }
            binary.assign(source.data()+offset,chunkLength); gotBin=true;
        }
        offset += chunkLength;
    }
    if (!gotJson) { error="GLB JSON chunk is missing"; return false; }
    Json root; JsonParser parser(jsonText);
    if (!parser.parse(root,error)) return false;
    const Json* asset=root.get("asset"); const Json* assetVersion=asset?asset->get("version"):nullptr;
    if (!assetVersion || assetVersion->string_or()!="2.0") { error="GLB asset.version must be 2.0"; return false; }
    const Json* buffers=root.get("buffers");
    if (buffers && buffers->kind==Json::Kind::Array && !buffers->array.empty()) {
        if (buffers->array.size()!=1) { error="GLB importer currently supports one embedded buffer"; return false; }
        const Json& buffer=buffers->array.front();
        if (buffer.get("uri")) { error="GLB must embed its binary buffer; external buffer URIs are not supported"; return false; }
        std::size_t required=0; if (!as_size(buffer.get("byteLength"),required) || required>binary.size()) { error="GLB BIN data is shorter than buffers[0].byteLength"; return false; }
    }
    const Json* viewsJson=root.get("bufferViews"); const Json* accessorsJson=root.get("accessors");
    if (!viewsJson || viewsJson->kind!=Json::Kind::Array || !accessorsJson || accessorsJson->kind!=Json::Kind::Array) { error="GLB bufferViews/accessors are missing"; return false; }
    std::vector<BufferView> views; views.reserve(viewsJson->array.size());
    for (const Json& value:viewsJson->array) {
        BufferView view;
        std::size_t bufferIndex=0;
        if (!as_size(value.get("buffer"),bufferIndex) || bufferIndex!=0 || !as_size(value.get("byteOffset"),view.offset) || !as_size(value.get("byteLength"),view.length) || !as_size(value.get("byteStride"),view.stride) || view.offset>binary.size() || view.length>binary.size()-view.offset) {
            error="invalid GLB bufferView bounds or buffer index"; return false;
        }
        views.push_back(view);
    }
    std::vector<Accessor> accessors; accessors.reserve(accessorsJson->array.size());
    for (const Json& value:accessorsJson->array) {
        Accessor accessor; std::size_t viewIndex=0; int comp=0;
        if (!as_int(value.get("componentType"),comp) || !as_size(value.get("count"),accessor.count) || accessor.count>max_vertices*4u) { error="invalid GLB accessor componentType/count"; return false; }
        accessor.component=comp; accessor.type=value.get("type")?value.get("type")->string_or():std::string{};
        if (value.get("bufferView")) { if (!as_size(value.get("bufferView"),viewIndex)||viewIndex>=views.size()) { error="GLB accessor references an invalid bufferView"; return false; } accessor.view=static_cast<int>(viewIndex); }
        if (!as_size(value.get("byteOffset"),accessor.offset)) { error="invalid GLB accessor byteOffset"; return false; }
        accessor.normalized=value.get("normalized") && value.get("normalized")->kind==Json::Kind::Boolean && value.get("normalized")->boolean;
        if (accessor.view<0 && accessor.count>0) { error="GLB accessors without bufferViews (sparse/implicit) are not supported"; return false; }
        accessors.push_back(accessor);
    }
    auto accessor_at=[&](int index)->const Accessor* { return index>=0 && static_cast<std::size_t>(index)<accessors.size()?&accessors[static_cast<std::size_t>(index)]:nullptr; };
    auto view_at=[&](const Accessor& accessor)->const BufferView* { return accessor.view>=0&&static_cast<std::size_t>(accessor.view)<views.size()?&views[static_cast<std::size_t>(accessor.view)]:nullptr; };

    MeshData mesh;
    const Json* imageJson = root.get("images");
    if (imageJson && imageJson->kind == Json::Kind::Array) {
        mesh.textures.reserve(imageJson->array.size());
        for (const Json& image : imageJson->array) {
            int viewIndex = -1;
            if (!as_int(image.get("bufferView"), viewIndex, -1) || viewIndex < 0 ||
                static_cast<std::size_t>(viewIndex) >= views.size()) {
                error = "GLB images must be embedded in a valid bufferView (external image URIs are not supported)";
                return false;
            }
            const BufferView& view = views[static_cast<std::size_t>(viewIndex)];
            MeshTexture texture;
            texture.mime_type = image.get("mimeType") ? image.get("mimeType")->string_or() : std::string{};
            if (texture.mime_type != "image/png" && texture.mime_type != "image/jpeg" &&
                texture.mime_type != "image/webp" && texture.mime_type != "image/ktx2") {
                error = "GLB image has an unsupported or missing MIME type";
                return false;
            }
            if (view.length == 0 || view.length > 64u * 1024u * 1024u) {
                error = "GLB image is empty or exceeds the 64 MiB image limit";
                return false;
            }
            texture.bytes.assign(reinterpret_cast<const std::uint8_t*>(binary.data() + view.offset),
                                 reinterpret_cast<const std::uint8_t*>(binary.data() + view.offset + view.length));
            mesh.textures.push_back(std::move(texture));
        }
    }
    std::vector<int> gltfTextureImages;
    if (const Json* textures = root.get("textures"); textures && textures->kind == Json::Kind::Array) {
        gltfTextureImages.reserve(textures->array.size());
        for (const Json& texture : textures->array) {
            int sourceIndex = -1;
            if (!as_int(texture.get("source"), sourceIndex, -1) || sourceIndex < -1 ||
                (sourceIndex >= 0 && static_cast<std::size_t>(sourceIndex) >= mesh.textures.size())) {
                error = "GLB texture references an invalid image source";
                return false;
            }
            gltfTextureImages.push_back(sourceIndex);
        }
    }
    auto resolve_texture = [&](const Json* info) -> int {
        if (!info) return -1;
        int textureIndex = -1;
        if (!as_int(info->get("index"), textureIndex, -1) || textureIndex < 0 ||
            static_cast<std::size_t>(textureIndex) >= gltfTextureImages.size()) return -1;
        return gltfTextureImages[static_cast<std::size_t>(textureIndex)];
    };

    const Json* materialsJson=root.get("materials");
    if (materialsJson && materialsJson->kind==Json::Kind::Array) {
        for (const Json& materialJson:materialsJson->array) {
            MeshMaterial material;
            if (const Json* name=materialJson.get("name")) material.name=name->string_or();
            if (const Json* pbr=materialJson.get("pbrMetallicRoughness")) {
                if (const Json* base=pbr->get("baseColorFactor");base&&base->kind==Json::Kind::Array&&base->array.size()==4)
                    for (int i=0;i<4;++i) material.base_color[i]=static_cast<float>(base->array[static_cast<std::size_t>(i)].number_or(1.0));
                material.metallic=static_cast<float>(pbr->get("metallicFactor")?pbr->get("metallicFactor")->number_or(1.0):1.0);
                material.roughness=static_cast<float>(pbr->get("roughnessFactor")?pbr->get("roughnessFactor")->number_or(1.0):1.0);
                material.base_color_texture=resolve_texture(pbr->get("baseColorTexture"));
                material.metallic_roughness_texture=resolve_texture(pbr->get("metallicRoughnessTexture"));
            }
            material.normal_texture=resolve_texture(materialJson.get("normalTexture"));
            material.occlusion_texture=resolve_texture(materialJson.get("occlusionTexture"));
            material.emissive_texture=resolve_texture(materialJson.get("emissiveTexture"));
            if (const Json* emissive=materialJson.get("emissiveFactor");emissive&&emissive->kind==Json::Kind::Array&&emissive->array.size()==3)
                for (int i=0;i<3;++i) material.emissive[i]=static_cast<float>(emissive->array[static_cast<std::size_t>(i)].number_or(0.0));
            if (const Json* normal=materialJson.get("normalTexture")) material.normal_scale=static_cast<float>(normal->get("scale")?normal->get("scale")->number_or(1.0):1.0);
            if (const Json* occ=materialJson.get("occlusionTexture")) material.occlusion_strength=static_cast<float>(occ->get("strength")?occ->get("strength")->number_or(1.0):1.0);
            material.alpha_cutoff=static_cast<float>(materialJson.get("alphaCutoff")?materialJson.get("alphaCutoff")->number_or(0.5):0.5);
            const std::string alphaMode=materialJson.get("alphaMode")?materialJson.get("alphaMode")->string_or("OPAQUE"):"OPAQUE";
            material.alpha_blend=alphaMode=="BLEND";
            material.alpha_mask=alphaMode=="MASK";
            material.double_sided=materialJson.get("doubleSided")&&materialJson.get("doubleSided")->kind==Json::Kind::Boolean&&materialJson.get("doubleSided")->boolean;
            for (float& c:material.base_color) { if (!std::isfinite(c)) { error="GLB material contains non-finite colour factor"; return false; } c=std::clamp(c,0.0f,1.0f); }
            for (float& c:material.emissive) { if (!std::isfinite(c)) { error="GLB material contains non-finite emissive factor"; return false; } c=std::clamp(c,0.0f,1.0f); }
            material.metallic=std::clamp(material.metallic,0.0f,1.0f); material.roughness=std::clamp(material.roughness,0.04f,1.0f);
            material.normal_scale=std::clamp(material.normal_scale,0.0f,8.0f);
            material.occlusion_strength=std::clamp(material.occlusion_strength,0.0f,1.0f);
            material.alpha_cutoff=std::clamp(material.alpha_cutoff,0.0f,1.0f);
            mesh.materials.push_back(std::move(material));
        }
    }
    if (mesh.materials.empty()) mesh.materials.push_back(MeshMaterial{});
    mesh.bounds_min[0]=mesh.bounds_min[1]=mesh.bounds_min[2]=std::numeric_limits<float>::max();
    mesh.bounds_max[0]=mesh.bounds_max[1]=mesh.bounds_max[2]=std::numeric_limits<float>::lowest();

    const Json* meshesJson=root.get("meshes");
    if (!meshesJson || meshesJson->kind!=Json::Kind::Array || meshesJson->array.empty()) { error="GLB contains no meshes"; return false; }

    const Json* nodesJson = root.get("nodes");
    if (nodesJson && nodesJson->kind == Json::Kind::Array) {
        mesh.nodes.resize(nodesJson->array.size());
        for (std::size_t i = 0; i < nodesJson->array.size(); ++i) {
            const Json& node = nodesJson->array[i];
            MeshNode& out = mesh.nodes[i];
            out.name = node.get("name") ? node.get("name")->string_or() : std::string{};
            Mat4 local = node_matrix(node);
            std::copy(std::begin(local.v), std::end(local.v), out.local_matrix.begin());
            out.has_matrix = node.get("matrix") != nullptr;
            if (const Json* translation=node.get("translation");translation&&translation->kind==Json::Kind::Array&&translation->array.size()==3)
                for (int c=0;c<3;++c) out.translation[static_cast<std::size_t>(c)]=static_cast<float>(translation->array[static_cast<std::size_t>(c)].number_or(0.0));
            if (const Json* rotation=node.get("rotation");rotation&&rotation->kind==Json::Kind::Array&&rotation->array.size()==4)
                for (int c=0;c<4;++c) out.rotation[static_cast<std::size_t>(c)]=static_cast<float>(rotation->array[static_cast<std::size_t>(c)].number_or(c==3?1.0:0.0));
            if (const Json* scale=node.get("scale");scale&&scale->kind==Json::Kind::Array&&scale->array.size()==3)
                for (int c=0;c<3;++c) out.scale[static_cast<std::size_t>(c)]=static_cast<float>(scale->array[static_cast<std::size_t>(c)].number_or(1.0));
            if (node.get("mesh") && !as_int(node.get("mesh"), out.mesh_index)) { error="GLB node mesh index is invalid"; return false; }
            if (node.get("skin") && !as_int(node.get("skin"), out.skin_index)) { error="GLB node skin index is invalid"; return false; }
            if (const Json* extras=node.get("extras")) {
                if (mesh.asset_role.empty()) {
                    if (const Json* role=extras->get("altoriaRole")) mesh.asset_role=role->string_or();
                    if (mesh.asset_role.empty()) if (const Json* role=extras->get("role")) mesh.asset_role=role->string_or();
                }
                std::string attachment;
                if (const Json* value=extras->get("altoriaAttachment")) attachment=value->string_or();
                if (attachment.empty()) if (const Json* value=extras->get("attachment")) attachment=value->string_or();
                if (!attachment.empty() && !mesh.attachment.valid) {
                    mesh.attachment.name=attachment;
                    if (const Json* t=extras->get("attachmentTranslation");t&&t->kind==Json::Kind::Array&&t->array.size()==3)
                        for(int c=0;c<3;++c) mesh.attachment.translation[static_cast<std::size_t>(c)]=static_cast<float>(t->array[static_cast<std::size_t>(c)].number_or(0.0));
                    if (const Json* r=extras->get("attachmentRotation");r&&r->kind==Json::Kind::Array&&r->array.size()==4)
                        for(int c=0;c<4;++c) mesh.attachment.rotation[static_cast<std::size_t>(c)]=static_cast<float>(r->array[static_cast<std::size_t>(c)].number_or(c==3?1.0:0.0));
                    if (const Json* sc=extras->get("attachmentScale");sc&&sc->kind==Json::Kind::Array&&sc->array.size()==3)
                        for(int c=0;c<3;++c) mesh.attachment.scale[static_cast<std::size_t>(c)]=static_cast<float>(sc->array[static_cast<std::size_t>(c)].number_or(1.0));
                    mesh.attachment.valid=true;
                }
            }
            if (const Json* children=node.get("children")) {
                if (children->kind!=Json::Kind::Array) { error="GLB node children must be an array"; return false; }
                for (const Json& child:children->array) {
                    int childIndex=-1;
                    if (!as_int(&child,childIndex)||childIndex<0||static_cast<std::size_t>(childIndex)>=mesh.nodes.size()) { error="GLB node child index is invalid"; return false; }
                    MeshNode& childNode=mesh.nodes[static_cast<std::size_t>(childIndex)];
                    if (childNode.parent >= 0) { error="GLB node has more than one parent"; return false; }
                    childNode.parent=static_cast<int32_t>(i);
                }
            }
        }
    }

    const Json* skinsJson = root.get("skins");
    if (skinsJson && skinsJson->kind == Json::Kind::Array) {
        mesh.skins.reserve(skinsJson->array.size());
        for (const Json& skinJson : skinsJson->array) {
            MeshSkin skin;
            if (const Json* name=skinJson.get("name")) skin.name=name->string_or();
            int skeleton=-1;
            if (skinJson.get("skeleton") && !as_int(skinJson.get("skeleton"),skeleton)) { error="GLB skin skeleton node is invalid"; return false; }
            skin.skeleton_root=skeleton;
            const Json* joints=skinJson.get("joints");
            if (!joints || joints->kind!=Json::Kind::Array || joints->array.empty() || joints->array.size()>1024) { error="GLB skin must contain 1–1024 joint nodes"; return false; }
            for (const Json& joint : joints->array) {
                int index=-1;
                if (!as_int(&joint,index)||index<0||static_cast<std::size_t>(index)>=mesh.nodes.size()) { error="GLB skin references an invalid joint node"; return false; }
                skin.joints.push_back(static_cast<uint32_t>(index));
            }
            skin.inverse_bind_matrices.resize(skin.joints.size());
            for (auto& matrix : skin.inverse_bind_matrices) {
                for (int i=0;i<16;++i) matrix.values[static_cast<std::size_t>(i)]=(i%5==0)?1.0f:0.0f;
            }
            if (skinJson.get("inverseBindMatrices")) {
                int accessorIndex=-1;
                if (!as_int(skinJson.get("inverseBindMatrices"),accessorIndex)||accessorIndex<0) { error="GLB inverseBindMatrices accessor index is invalid"; return false; }
                const Accessor* accessor=accessor_at(accessorIndex);
                const BufferView* view=accessor?view_at(*accessor):nullptr;
                if (!accessor||!view||accessor->type!="MAT4"||accessor->component!=5126||accessor->count!=skin.joints.size()) { error="GLB inverseBindMatrices must be a FLOAT MAT4 accessor matching the skin joints"; return false; }
                for (std::size_t j=0;j<skin.joints.size();++j)
                    for (std::size_t c=0;c<16;++c)
                        if (!read_accessor_component(*accessor,*view,binary,j,c,skin.inverse_bind_matrices[j].values[c])) { error="invalid GLB inverseBindMatrices data"; return false; }
            }
            mesh.skins.push_back(std::move(skin));
        }
    }

    // Resolve bind-pose node world matrices before any mesh primitive is emitted.
    std::vector<unsigned char> nodeState(mesh.nodes.size(), 0);
    std::function<bool(std::size_t, std::size_t)> buildNodeWorld;
    buildNodeWorld = [&](std::size_t index, std::size_t depth) -> bool {
        if (index >= mesh.nodes.size() || depth > 256) { error="GLB node hierarchy is invalid or too deep"; return false; }
        if (nodeState[index] == 2) return true;
        if (nodeState[index] == 1) { error="GLB node hierarchy contains a cycle"; return false; }
        nodeState[index] = 1;
        Mat4 local;
        std::copy(mesh.nodes[index].local_matrix.begin(), mesh.nodes[index].local_matrix.end(), std::begin(local.v));
        Mat4 world = local;
        const int parent = mesh.nodes[index].parent;
        if (parent >= 0) {
            if (!buildNodeWorld(static_cast<std::size_t>(parent), depth + 1)) return false;
            Mat4 parentWorld;
            std::copy(mesh.nodes[static_cast<std::size_t>(parent)].world_matrix.begin(), mesh.nodes[static_cast<std::size_t>(parent)].world_matrix.end(), std::begin(parentWorld.v));
            world = multiply(parentWorld, local);
        }
        std::copy(std::begin(world.v), std::end(world.v), mesh.nodes[index].world_matrix.begin());
        nodeState[index] = 2;
        return true;
    };
    for (std::size_t i=0;i<mesh.nodes.size();++i) if (!buildNodeWorld(i,0)) return false;

    auto append_mesh=[&](std::size_t meshIndex,const Mat4& transform,int nodeIndex,int skinIndex)->bool {
        if (meshIndex>=meshesJson->array.size()) { error="GLB node references a missing mesh"; return false; }
        if (skinIndex >= 0 && static_cast<std::size_t>(skinIndex) >= mesh.skins.size()) { error="GLB node references a missing skin"; return false; }
        const Json* primitives=meshesJson->array[meshIndex].get("primitives");
        if (!primitives || primitives->kind!=Json::Kind::Array) { error="GLB mesh has no primitive array"; return false; }
        for (const Json& primitive:primitives->array) {
            int mode=4; if (!as_int(primitive.get("mode"),mode,4)||mode!=4) { error="GLB importer supports TRIANGLES primitives only"; return false; }
            const Json* attributes=primitive.get("attributes"); const Json* posJson=attributes?attributes->get("POSITION"):nullptr;
            int positionIndex=-1, normalIndex=-1, uvIndex=-1, jointsIndex=-1, weightsIndex=-1, joints1Index=-1, weights1Index=-1, indexIndex=-1, materialIndex=0;
            if (!as_int(posJson,positionIndex) || positionIndex<0) { error="GLB primitive is missing POSITION"; return false; }
            const Accessor* positions=accessor_at(positionIndex);
            if (!positions || positions->type!="VEC3" || positions->component!=5126) { error="GLB POSITION must be a FLOAT VEC3 accessor"; return false; }
            const BufferView* posView=view_at(*positions); if (!posView) { error="GLB POSITION accessor has no valid bufferView"; return false; }
            if (attributes) { as_int(attributes->get("NORMAL"),normalIndex,-1); as_int(attributes->get("TEXCOORD_0"),uvIndex,-1); as_int(attributes->get("JOINTS_0"),jointsIndex,-1); as_int(attributes->get("WEIGHTS_0"),weightsIndex,-1); as_int(attributes->get("JOINTS_1"),joints1Index,-1); as_int(attributes->get("WEIGHTS_1"),weights1Index,-1); }
            const Accessor* normals=accessor_at(normalIndex); const BufferView* normView=normals?view_at(*normals):nullptr;
            const Accessor* uvs=accessor_at(uvIndex); const BufferView* uvView=uvs?view_at(*uvs):nullptr;
            const Accessor* joints=accessor_at(jointsIndex); const BufferView* jointView=joints?view_at(*joints):nullptr;
            const Accessor* weights=accessor_at(weightsIndex); const BufferView* weightView=weights?view_at(*weights):nullptr;
            const Accessor* joints1=accessor_at(joints1Index); const BufferView* joint1View=joints1?view_at(*joints1):nullptr;
            const Accessor* weights1=accessor_at(weights1Index); const BufferView* weight1View=weights1?view_at(*weights1):nullptr;
            if (normals && (normals->type!="VEC3"||normals->count!=positions->count||!normView)) { error="GLB NORMAL accessor does not match POSITION"; return false; }
            if (uvs && (uvs->type!="VEC2"||uvs->count!=positions->count||!uvView)) { error="GLB TEXCOORD_0 accessor does not match POSITION"; return false; }
            if ((joints == nullptr) != (weights == nullptr)) { error="GLB skin requires both JOINTS_0 and WEIGHTS_0"; return false; }
            if ((joints1 == nullptr) != (weights1 == nullptr)) { error="GLB additional skin influences require both JOINTS_1 and WEIGHTS_1"; return false; }
            const auto validInfluenceSet = [&](const Accessor* jointAccessor, const BufferView* jointAccessorView,
                                               const Accessor* weightAccessor, const BufferView* weightAccessorView) {
                return jointAccessor && weightAccessor && jointAccessorView && weightAccessorView &&
                    jointAccessor->type == "VEC4" && weightAccessor->type == "VEC4" &&
                    jointAccessor->count == positions->count && weightAccessor->count == positions->count &&
                    (jointAccessor->component == 5121 || jointAccessor->component == 5123) && !jointAccessor->normalized &&
                    (weightAccessor->component == 5126 ||
                     ((weightAccessor->component == 5121 || weightAccessor->component == 5123) && weightAccessor->normalized));
            };
            if (joints && !validInfluenceSet(joints, jointView, weights, weightView)) { error="GLB JOINTS_0/WEIGHTS_0 accessors are invalid"; return false; }
            if (joints1 && !validInfluenceSet(joints1, joint1View, weights1, weight1View)) { error="GLB JOINTS_1/WEIGHTS_1 accessors are invalid"; return false; }
            if (joints1 && !joints) { error="GLB JOINTS_1 requires the JOINTS_0/WEIGHTS_0 influence set"; return false; }
            if (joints && skinIndex < 0) { error="GLB mesh has skin attributes but its node has no skin"; return false; }
            const std::size_t vertexCount=positions->count;
            if (vertexCount==0 || vertexCount>max_vertices || mesh.vertices.size()>max_vertices-vertexCount) { error="GLB exceeds configured vertex limit"; return false; }
            std::vector<MeshVertex> localVertices(vertexCount);
            std::vector<JointInfluence> localInfluences(vertexCount);
            for (std::size_t i=0;i<vertexCount;++i) {
                float p[3]{}; for (std::size_t c=0;c<3;++c) if (!read_accessor_component(*positions,*posView,binary,i,c,p[c])) { error="invalid GLB POSITION data"; return false; }
                // Keep source vertices in mesh-local coordinates. The pose evaluator
                // applies node transforms exactly once for rigid meshes, or the skin
                // palette for skinned meshes. Applying `transform` here as well would
                // double every node translation/rotation/scale during rendering.
                MeshVertex vertex;
                std::copy(std::begin(p), std::end(p), std::begin(vertex.position));
                if (!std::isfinite(vertex.position[0])||!std::isfinite(vertex.position[1])||!std::isfinite(vertex.position[2])) { error="GLB contains non-finite vertex positions"; return false; }
                if (normals) {
                    float n[3]{}; for (std::size_t c=0;c<3;++c) if (!read_accessor_component(*normals,*normView,binary,i,c,n[c])) { error="invalid GLB NORMAL data"; return false; }
                    std::copy(std::begin(n), std::end(n), std::begin(vertex.normal));
                }
                if (uvs) for (std::size_t c=0;c<2;++c) if (!read_accessor_component(*uvs,*uvView,binary,i,c,vertex.uv[c])) { error="invalid GLB TEXCOORD_0 data"; return false; }
                if (joints) {
                    float weightSum=0.0f;
                    localInfluences[i].weights.fill(0.0f);
                    const auto readInfluenceSet = [&](const Accessor& jointAccessor, const BufferView& jointAccessorView,
                                                      const Accessor& weightAccessor, const BufferView& weightAccessorView,
                                                      std::size_t base) -> bool {
                        for (std::size_t c=0;c<4;++c) {
                            float jointValue=0.0f, weightValue=0.0f;
                            if (!read_accessor_component(jointAccessor,jointAccessorView,binary,i,c,jointValue) ||
                                !read_accessor_component(weightAccessor,weightAccessorView,binary,i,c,weightValue) ||
                                jointValue<0.0f || jointValue>65535.0f || std::floor(jointValue)!=jointValue ||
                                weightValue<0.0f || !std::isfinite(weightValue)) return false;
                            localInfluences[i].joints[base+c]=static_cast<uint16_t>(jointValue);
                            localInfluences[i].weights[base+c]=weightValue;
                            weightSum+=weightValue;
                        }
                        return true;
                    };
                    if (!readInfluenceSet(*joints,*jointView,*weights,*weightView,0) ||
                        (joints1 && !readInfluenceSet(*joints1,*joint1View,*weights1,*weight1View,4))) {
                        error="invalid GLB joint index or skin weight"; return false;
                    }
                    if (weightSum>1e-7f) for (float& weight:localInfluences[i].weights) weight/=weightSum;
                    if (static_cast<std::size_t>(skinIndex)>=mesh.skins.size()) { error="GLB skin index is invalid"; return false; }
                    for (std::size_t influence=0;influence<localInfluences[i].joints.size();++influence) {
                        if (localInfluences[i].weights[influence] > 0.0f &&
                            localInfluences[i].joints[influence]>=mesh.skins[static_cast<std::size_t>(skinIndex)].joints.size()) {
                            error="GLB vertex joint index exceeds its skin palette"; return false;
                        }
                    }
                } else {
                    localInfluences[i].weights.fill(0.0f);
                }
                // Bounds are measured in the GLB scene coordinate system so
                // avatar fitting remains correct while the uploaded vertices stay local.
                MeshVertex boundsVertex = vertex;
                transform_position(transform, vertex.position, boundsVertex.position);
                include_mesh_bounds(mesh,boundsVertex);
                localVertices[i]=vertex;
            }
            std::vector<std::uint32_t> localIndices;
            if (primitive.get("indices")) {
                if (!as_int(primitive.get("indices"),indexIndex)||indexIndex<0) { error="invalid GLB indices accessor"; return false; }
                const Accessor* indices=accessor_at(indexIndex); const BufferView* indexView=indices?view_at(*indices):nullptr;
                if (!indices||!indexView||indices->type!="SCALAR"||(indices->component!=5121&&indices->component!=5123&&indices->component!=5125)) { error="GLB indices must use an unsigned scalar accessor"; return false; }
                localIndices.reserve(indices->count);
                for (std::size_t i=0;i<indices->count;++i) { float value=0; if (!read_accessor_component(*indices,*indexView,binary,i,0,value)||value<0||value>=static_cast<float>(vertexCount)||std::floor(value)!=value) { error="GLB index is outside the vertex range"; return false; } localIndices.push_back(static_cast<std::uint32_t>(value)); }
            } else { localIndices.resize(vertexCount); for (std::size_t i=0;i<vertexCount;++i) localIndices[i]=static_cast<std::uint32_t>(i); }
            if (localIndices.empty()||localIndices.size()%3u!=0u) { error="GLB triangle primitive index count must be a non-zero multiple of three"; return false; }
            if (localIndices.size()>max_vertices*3u || mesh.indices.size()>max_vertices*3u-localIndices.size()) { error="GLB exceeds configured triangle limit"; return false; }
            if (!normals) {
                for (std::size_t i=0;i<localIndices.size();i+=3) {
                    const auto& a=localVertices[localIndices[i]]; const auto& b=localVertices[localIndices[i+1]]; const auto& c=localVertices[localIndices[i+2]];
                    const float ux=b.position[0]-a.position[0], uy=b.position[1]-a.position[1], uz=b.position[2]-a.position[2];
                    const float vx=c.position[0]-a.position[0], vy=c.position[1]-a.position[1], vz=c.position[2]-a.position[2];
                    const float n[3]={uy*vz-uz*vy,uz*vx-ux*vz,ux*vy-uy*vx};
                    for (int corner=0;corner<3;++corner) { auto& v=localVertices[localIndices[i+static_cast<std::size_t>(corner)]]; for (int axis=0;axis<3;++axis) v.normal[axis]+=n[axis]; }
                }
                for (auto& vertex:localVertices) { const float length=std::sqrt(vertex.normal[0]*vertex.normal[0]+vertex.normal[1]*vertex.normal[1]+vertex.normal[2]*vertex.normal[2]); if (length>1e-10f) for (float& component:vertex.normal) component/=length; else { vertex.normal[0]=0; vertex.normal[1]=1; vertex.normal[2]=0; } }
            }
            const auto vertexBase=static_cast<std::uint32_t>(mesh.vertices.size());
            mesh.vertices.insert(mesh.vertices.end(),localVertices.begin(),localVertices.end());
            mesh.influences.insert(mesh.influences.end(),localInfluences.begin(),localInfluences.end());
            const std::uint32_t first=static_cast<std::uint32_t>(mesh.indices.size());
            for (std::uint32_t index:localIndices) mesh.indices.push_back(vertexBase+index);
            if (!as_int(primitive.get("material"),materialIndex,0)||materialIndex<0||static_cast<std::size_t>(materialIndex)>=mesh.materials.size()) materialIndex=0;
            MeshPrimitive meshPrimitive;
            meshPrimitive.first_index=first; meshPrimitive.index_count=static_cast<std::uint32_t>(localIndices.size());
            meshPrimitive.material_index=static_cast<uint32_t>(materialIndex); meshPrimitive.first_vertex=vertexBase;
            meshPrimitive.vertex_count=static_cast<uint32_t>(vertexCount); meshPrimitive.skin_index=skinIndex;
            meshPrimitive.node_index=nodeIndex;
            mesh.primitives.push_back(meshPrimitive);
        }
        return true;
    };

    const Json* scenes=root.get("scenes"); std::size_t sceneIndex=0;
    std::vector<std::size_t> sceneRoots;
    if (nodesJson && nodesJson->kind==Json::Kind::Array && !nodesJson->array.empty()) {
        if (scenes && scenes->kind==Json::Kind::Array && !scenes->array.empty()) {
            if (!as_size(root.get("scene"),sceneIndex,0)||sceneIndex>=scenes->array.size()) { error="GLB default scene index is invalid"; return false; }
            const Json* roots=scenes->array[sceneIndex].get("nodes");
            if (!roots||roots->kind!=Json::Kind::Array) { error="GLB scene has no root node list"; return false; }
            for (const Json& rootNode:roots->array) { int index=-1; if(!as_int(&rootNode,index)||index<0||static_cast<std::size_t>(index)>=mesh.nodes.size()){error="GLB scene root node is invalid";return false;} sceneRoots.push_back(static_cast<std::size_t>(index)); }
        } else {
            for (std::size_t i=0;i<mesh.nodes.size();++i) if (mesh.nodes[i].parent<0) sceneRoots.push_back(i);
        }
        std::vector<unsigned char> visited(mesh.nodes.size(),0);
        std::function<bool(std::size_t,std::size_t)> visit;
        visit=[&](std::size_t index,std::size_t depth)->bool {
            if(index>=mesh.nodes.size()||depth>256){error="GLB node graph contains an invalid index or is too deep";return false;}
            if(visited[index]) return true;
            visited[index]=1;
            const MeshNode& node=mesh.nodes[index];
            if(node.mesh_index>=0){
                Mat4 world; std::copy(node.world_matrix.begin(),node.world_matrix.end(),std::begin(world.v));
                if(!append_mesh(static_cast<std::size_t>(node.mesh_index),world,static_cast<int>(index),node.skin_index)) return false;
            }
            if(const Json* children=nodesJson->array[index].get("children")) for(const Json& child:children->array){int childIndex=-1;if(!as_int(&child,childIndex)||childIndex<0||!visit(static_cast<std::size_t>(childIndex),depth+1))return false;}
            return true;
        };
        for (const std::size_t rootNode:sceneRoots) if(!visit(rootNode,0)) return false;
        // If a valid GLB omits a scene array, keep unparented mesh nodes included.
        for (std::size_t i=0;i<mesh.nodes.size();++i) if(!visited[i]&&mesh.nodes[i].parent<0&&mesh.nodes[i].mesh_index>=0) if(!visit(i,0)) return false;
    } else {
        for (std::size_t meshIndex=0;meshIndex<meshesJson->array.size();++meshIndex)
            if (!append_mesh(meshIndex,Mat4{},-1,-1)) return false;
    }

    // Animation samplers are retained as compact TRS tracks. STEP, LINEAR,
    // and CUBICSPLINE interpolation are evaluated by sample_track().
    if (const Json* animations=root.get("animations");animations&&animations->kind==Json::Kind::Array) {
        for (const Json& animationJson:animations->array) {
            MeshAnimation animation;
            animation.name=animationJson.get("name")?animationJson.get("name")->string_or():"Animation";
            const Json* samplers=animationJson.get("samplers"); const Json* channels=animationJson.get("channels");
            if(!samplers||samplers->kind!=Json::Kind::Array||!channels||channels->kind!=Json::Kind::Array){error="GLB animation is missing samplers or channels";return false;}
            for(const Json& channel:channels->array){
                int samplerIndex=-1; if(!as_int(channel.get("sampler"),samplerIndex)||samplerIndex<0||static_cast<std::size_t>(samplerIndex)>=samplers->array.size()){error="GLB animation channel references an invalid sampler";return false;}
                const Json* target=channel.get("target"); int nodeIndex=-1; if(!target||!as_int(target->get("node"),nodeIndex)||nodeIndex<0||static_cast<std::size_t>(nodeIndex)>=mesh.nodes.size()){error="GLB animation channel target node is invalid";return false;}
                const std::string path=target->get("path")?target->get("path")->string_or():"";
                // Morph-target weights need per-primitive delta buffers and are
                // intentionally skipped until that deformation path is implemented.
                if(path=="weights") continue;
                if(path!="translation"&&path!="rotation"&&path!="scale") continue;
                const Json& sampler=samplers->array[static_cast<std::size_t>(samplerIndex)]; int inputIndex=-1,outputIndex=-1;
                if(!as_int(sampler.get("input"),inputIndex)||!as_int(sampler.get("output"),outputIndex)||inputIndex<0||outputIndex<0){error="GLB animation sampler accessors are invalid";return false;}
                const Accessor* input=accessor_at(inputIndex); const Accessor* outputAccessor=accessor_at(outputIndex);
                const BufferView* inputView=input?view_at(*input):nullptr; const BufferView* outputView=outputAccessor?view_at(*outputAccessor):nullptr;
                if(!input||!inputView||!outputAccessor||!outputView||input->type!="SCALAR"||input->component!=5126){error="GLB animation input must be a FLOAT SCALAR accessor";return false;}
                MeshAnimationTrack track; track.node_index=static_cast<uint32_t>(nodeIndex);
                track.path=path=="translation"?AnimationPath::Translation:path=="rotation"?AnimationPath::Rotation:path=="scale"?AnimationPath::Scale:AnimationPath::Weights;
                const std::string interpolation=sampler.get("interpolation")?sampler.get("interpolation")->string_or("LINEAR"):"LINEAR";
                track.step_interpolation=interpolation=="STEP";
                track.cubic_spline=interpolation=="CUBICSPLINE";
                if(interpolation!="LINEAR"&&interpolation!="STEP"&&interpolation!="CUBICSPLINE"){error="unsupported GLB animation interpolation mode";return false;}
                const std::size_t width=track.path==AnimationPath::Rotation?4u:track.path==AnimationPath::Weights?1u:3u;
                track.value_width=static_cast<uint8_t>(width);
                const std::size_t expectedOutputCount=input->count*(interpolation=="CUBICSPLINE"?3u:1u);
                if(outputAccessor->count<expectedOutputCount){error="GLB animation output count is shorter than its input keyframe count";return false;}
                const std::string expectedType=track.path==AnimationPath::Rotation?"VEC4":track.path==AnimationPath::Weights?"SCALAR":"VEC3";
                if(track.path!=AnimationPath::Weights&&outputAccessor->type!=expectedType){error="GLB animation output accessor type does not match target path";return false;}
                track.times.reserve(input->count); track.values.reserve(input->count);
                if(track.cubic_spline) { track.in_tangents.reserve(input->count); track.out_tangents.reserve(input->count); }
                for(std::size_t key=0;key<input->count;++key){
                    float time=0.0f;
                    if(!read_accessor_component(*input,*inputView,binary,key,0,time)||!std::isfinite(time)||time<0.0f||(key&&time<=track.times.back())){error="GLB animation keyframe times must be finite and strictly increasing";return false;}
                    track.times.push_back(time); animation.duration=std::max(animation.duration,time);
                    const std::size_t valueIndex=track.cubic_spline?key*3u+1u:key;
                    std::array<float,4> value{}, inTangent{}, outTangent{};
                    for(std::size_t c=0;c<width;++c) {
                        if(!read_accessor_component(*outputAccessor,*outputView,binary,valueIndex,c,value[c])){error="invalid GLB animation output data";return false;}
                        if(track.cubic_spline &&
                           (!read_accessor_component(*outputAccessor,*outputView,binary,key*3u,c,inTangent[c]) ||
                            !read_accessor_component(*outputAccessor,*outputView,binary,key*3u+2u,c,outTangent[c]))) {
                            error="invalid GLB CUBICSPLINE tangent data";return false;
                        }
                    }
                    track.values.push_back(value);
                    if(track.cubic_spline) { track.in_tangents.push_back(inTangent); track.out_tangents.push_back(outTangent); }
                }
                if(!track.times.empty()) animation.tracks.push_back(std::move(track));
            }
            if(!animation.tracks.empty()) mesh.animations.push_back(std::move(animation));
        }
    }
    if (const Json* extras=root.get("extras")) {
        if (const Json* altoria=extras->get("altoria")) {
            if (const Json* role=altoria->get("role")) mesh.asset_role=role->string_or();
            const std::string attachment=altoria->get("attachment")?altoria->get("attachment")->string_or():std::string{};
            if(!attachment.empty()&&!mesh.attachment.valid){mesh.attachment.name=attachment;mesh.attachment.valid=true;
                if(const Json* t=altoria->get("translation");t&&t->kind==Json::Kind::Array&&t->array.size()==3)for(int c=0;c<3;++c)mesh.attachment.translation[static_cast<std::size_t>(c)]=static_cast<float>(t->array[static_cast<std::size_t>(c)].number_or(0.0));
                if(const Json* r=altoria->get("rotation");r&&r->kind==Json::Kind::Array&&r->array.size()==4)for(int c=0;c<4;++c)mesh.attachment.rotation[static_cast<std::size_t>(c)]=static_cast<float>(r->array[static_cast<std::size_t>(c)].number_or(c==3?1.0:0.0));
                if(const Json* sc=altoria->get("scale");sc&&sc->kind==Json::Kind::Array&&sc->array.size()==3)for(int c=0;c<3;++c)mesh.attachment.scale[static_cast<std::size_t>(c)]=static_cast<float>(sc->array[static_cast<std::size_t>(c)].number_or(1.0));
            }
        }
    }
    if (mesh.vertices.empty()||mesh.indices.empty()) { error="GLB contains no supported triangle geometry"; return false; }
    output=std::move(mesh); error.clear(); return true;
}

namespace {
Mat4 matrix_from_array(const std::array<float,16>& values) {
    Mat4 matrix; std::copy(values.begin(), values.end(), std::begin(matrix.v)); return matrix;
}
Mat4 compose_trs(const MeshNode& node, const std::array<float,3>& translation,
                 const std::array<float,4>& rotation, const std::array<float,3>& scale) {
    const float x=rotation[0], y=rotation[1], z=rotation[2], w=rotation[3];
    Mat4 matrix;
    matrix.v[0]=(1-2*y*y-2*z*z)*scale[0]; matrix.v[1]=(2*x*y+2*w*z)*scale[0]; matrix.v[2]=(2*x*z-2*w*y)*scale[0];
    matrix.v[4]=(2*x*y-2*w*z)*scale[1]; matrix.v[5]=(1-2*x*x-2*z*z)*scale[1]; matrix.v[6]=(2*y*z+2*w*x)*scale[1];
    matrix.v[8]=(2*x*z+2*w*y)*scale[2]; matrix.v[9]=(2*y*z-2*w*x)*scale[2]; matrix.v[10]=(1-2*x*x-2*y*y)*scale[2];
    matrix.v[12]=translation[0]; matrix.v[13]=translation[1]; matrix.v[14]=translation[2];
    (void)node;
    return matrix;
}
bool inverse_matrix(const Mat4& input, Mat4& output) {
    double a[4][8]{};
    for(int row=0;row<4;++row){
        for(int col=0;col<4;++col) a[row][col]=input.v[col*4+row];
        a[row][row+4]=1.0;
    }
    for(int col=0;col<4;++col){
        int pivot=col;
        for(int row=col+1;row<4;++row) if(std::fabs(a[row][col])>std::fabs(a[pivot][col])) pivot=row;
        if(std::fabs(a[pivot][col])<1e-12) return false;
        if(pivot!=col) for(int j=0;j<8;++j) std::swap(a[pivot][j],a[col][j]);
        const double divisor=a[col][col];
        for(int j=0;j<8;++j) a[col][j]/=divisor;
        for(int row=0;row<4;++row) if(row!=col){const double factor=a[row][col];for(int j=0;j<8;++j)a[row][j]-=factor*a[col][j];}
    }
    for(int row=0;row<4;++row) for(int col=0;col<4;++col){
        const double v=a[row][col+4]; if(!std::isfinite(v)) return false;
        output.v[col*4+row]=static_cast<float>(v);
    }
    return true;
}
void transform_vertex_by_matrix(MeshVertex& vertex, const Mat4& matrix) {
    float p[3]={vertex.position[0],vertex.position[1],vertex.position[2]}, n[3]={vertex.normal[0],vertex.normal[1],vertex.normal[2]};
    transform_position(matrix,p,vertex.position); transform_normal(matrix,n,vertex.normal);
}
std::array<float,4> sample_track(const MeshAnimationTrack& track, float time) {
    if(track.values.empty()) return {};
    if(track.values.size()==1 || time<=track.times.front()) return track.values.front();
    if(time>=track.times.back()) return track.values.back();
    const auto upper=std::upper_bound(track.times.begin(),track.times.end(),time);
    const std::size_t right=static_cast<std::size_t>(upper-track.times.begin());
    const std::size_t left=right-1;
    if(track.step_interpolation) return track.values[left];
    const float span=track.times[right]-track.times[left];
    const float alpha=span>1e-7f?(time-track.times[left])/span:0.0f;
    std::array<float,4> result{};
    if(track.cubic_spline && left<track.out_tangents.size() && right<track.in_tangents.size()) {
        const float t2=alpha*alpha, t3=t2*alpha;
        const float h00=2.0f*t3-3.0f*t2+1.0f;
        const float h10=t3-2.0f*t2+alpha;
        const float h01=-2.0f*t3+3.0f*t2;
        const float h11=t3-t2;
        for(int c=0;c<track.value_width;++c) {
            const std::size_t component=static_cast<std::size_t>(c);
            result[component]=h00*track.values[left][component] + h10*span*track.out_tangents[left][component] +
                h01*track.values[right][component] + h11*span*track.in_tangents[right][component];
        }
    } else if(track.path==AnimationPath::Rotation) {
        auto a=track.values[left], b=track.values[right];
        float dot=a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3];
        if(dot<0.0f){dot=-dot;for(float& v:b)v=-v;}
        if(dot>0.9995f){for(int i=0;i<4;++i)result[static_cast<std::size_t>(i)]=a[static_cast<std::size_t>(i)]+alpha*(b[static_cast<std::size_t>(i)]-a[static_cast<std::size_t>(i)]);}
        else{
            const float theta=std::acos(std::clamp(dot,-1.0f,1.0f));
            const float sine=std::sin(theta);
            const float wa=std::sin((1.0f-alpha)*theta)/sine, wb=std::sin(alpha*theta)/sine;
            for(int i=0;i<4;++i)result[static_cast<std::size_t>(i)]=a[static_cast<std::size_t>(i)]*wa+b[static_cast<std::size_t>(i)]*wb;
        }
    } else {
        for(int i=0;i<track.value_width;++i) {
            const std::size_t component=static_cast<std::size_t>(i);
            result[component]=track.values[left][component]+alpha*(track.values[right][component]-track.values[left][component]);
        }
    }
    if(track.path==AnimationPath::Rotation) {
        const float length=std::sqrt(result[0]*result[0]+result[1]*result[1]+result[2]*result[2]+result[3]*result[3]);
        if(length>1e-7f)for(float& v:result)v/=length;else result={0,0,0,1};
    }
    return result;
}
}

bool evaluate_mesh_animation(const MeshData& mesh, std::size_t animation_index, float time_seconds,
                             std::vector<MeshVertex>& output, std::string& error) {
    output = mesh.vertices;
    error.clear();
    if (mesh.vertices.empty() || mesh.primitives.empty() || mesh.nodes.empty() || !std::isfinite(time_seconds)) return true;

    const bool hasAnimation = animation_index < mesh.animations.size();
    const MeshAnimation* animation = hasAnimation ? &mesh.animations[animation_index] : nullptr;
    float sampleTime=std::max(0.0f,time_seconds);
    if(animation && animation->duration>1e-6f){sampleTime=std::fmod(sampleTime,animation->duration);if(sampleTime<0.0f)sampleTime+=animation->duration;}
    std::vector<std::array<float,3>> translations(mesh.nodes.size());
    std::vector<std::array<float,4>> rotations(mesh.nodes.size());
    std::vector<std::array<float,3>> scales(mesh.nodes.size());
    std::vector<unsigned char> trsTouched(mesh.nodes.size(),0);
    for(std::size_t i=0;i<mesh.nodes.size();++i){translations[i]=mesh.nodes[i].translation;rotations[i]=mesh.nodes[i].rotation;scales[i]=mesh.nodes[i].scale;}
    if(animation) for(const MeshAnimationTrack& track:animation->tracks){
        if(track.node_index>=mesh.nodes.size() || track.times.empty()) continue;
        const auto value=sample_track(track,sampleTime);
        const std::size_t node=track.node_index;
        if(track.path==AnimationPath::Translation){for(int c=0;c<3;++c)translations[node][static_cast<std::size_t>(c)]=value[static_cast<std::size_t>(c)];trsTouched[node]=1;}
        else if(track.path==AnimationPath::Scale){for(int c=0;c<3;++c)scales[node][static_cast<std::size_t>(c)]=value[static_cast<std::size_t>(c)];trsTouched[node]=1;}
        else if(track.path==AnimationPath::Rotation){for(int c=0;c<4;++c)rotations[node][static_cast<std::size_t>(c)]=value[static_cast<std::size_t>(c)];trsTouched[node]=1;}
    }
    std::vector<Mat4> world(mesh.nodes.size());
    std::vector<unsigned char> state(mesh.nodes.size(),0);
    std::function<bool(std::size_t,std::size_t)> buildWorld;
    buildWorld=[&](std::size_t index,std::size_t depth)->bool{
        if(index>=mesh.nodes.size()||depth>256){error="animated mesh node hierarchy is invalid or too deep";return false;}
        if(state[index]==2)return true;
        if(state[index]==1){error="animated mesh node hierarchy contains a cycle";return false;}
        state[index]=1;
        const MeshNode& node=mesh.nodes[index];
        Mat4 local;
        if(node.has_matrix&&!trsTouched[index]) local=matrix_from_array(node.local_matrix);
        else local=compose_trs(node,translations[index],rotations[index],scales[index]);
        world[index]=local;
        if(node.parent>=0){
            if(!buildWorld(static_cast<std::size_t>(node.parent),depth+1))return false;
            world[index]=multiply(world[static_cast<std::size_t>(node.parent)],local);
        }
        state[index]=2;return true;
    };
    for(std::size_t i=0;i<mesh.nodes.size();++i) if(!buildWorld(i,0)) return false;

    for(const MeshPrimitive& primitive:mesh.primitives){
        if(primitive.vertex_count==0 || primitive.first_vertex>output.size() || primitive.vertex_count>output.size()-primitive.first_vertex) continue;
        const std::size_t first=primitive.first_vertex, count=primitive.vertex_count;
        if(primitive.skin_index>=0 && static_cast<std::size_t>(primitive.skin_index)<mesh.skins.size() &&
           primitive.node_index>=0 && static_cast<std::size_t>(primitive.node_index)<mesh.nodes.size() &&
           mesh.influences.size()==mesh.vertices.size()){
            const MeshSkin& skin=mesh.skins[static_cast<std::size_t>(primitive.skin_index)];
            std::vector<SkinMatrix> palette(skin.joints.size());
            for(std::size_t joint=0;joint<skin.joints.size();++joint){
                const uint32_t nodeIndex=skin.joints[joint];
                if(nodeIndex>=world.size()){error="skin joint references a missing animated node";return false;}
                Mat4 inverseBind; if(joint<skin.inverse_bind_matrices.size()) inverseBind=matrix_from_array(skin.inverse_bind_matrices[joint].values);
                // glTF inverse-bind matrices already map mesh-local coordinates
                // into each joint's bind-local space. The resulting palette is in
                // scene space, which is the coordinate system used by this renderer.
                Mat4 matrix=multiply(world[nodeIndex],inverseBind);
                std::copy(std::begin(matrix.v),std::end(matrix.v),palette[joint].values.begin());
            }
            std::vector<MeshVertex> source(output.begin()+static_cast<std::ptrdiff_t>(first),output.begin()+static_cast<std::ptrdiff_t>(first+count));
            std::vector<JointInfluence> influences(mesh.influences.begin()+static_cast<std::ptrdiff_t>(first),mesh.influences.begin()+static_cast<std::ptrdiff_t>(first+count));
            std::vector<MeshVertex> deformed;
            if(!skin_vertices(source,influences,palette,deformed,error))return false;
            std::copy(deformed.begin(),deformed.end(),output.begin()+static_cast<std::ptrdiff_t>(first));
        } else if(primitive.node_index>=0 && static_cast<std::size_t>(primitive.node_index)<mesh.nodes.size()){
            // Unskinned primitive vertices are stored in node-local coordinates.
            // Apply the full current world transform (bind pose or animated), not
            // only the delta, so static GLB node transforms are never discarded.
            const Mat4& nodeWorld=world[static_cast<std::size_t>(primitive.node_index)];
            for(std::size_t vertex=first;vertex<first+count;++vertex) transform_vertex_by_matrix(output[vertex],nodeWorld);
        }
    }
    return true;
}

bool encode_glb(const MeshData& mesh, std::string& output, std::string& error, const std::string& name, std::size_t max_bytes) {
    if (mesh.vertices.empty() || mesh.vertices.size()>2'000'000) { error="GLB export requires 1–2,000,000 vertices"; return false; }
    if (mesh.vertices.size()>std::numeric_limits<std::uint32_t>::max()) { error="GLB vertex count exceeds 32-bit index range"; return false; }
    std::vector<std::uint32_t> sequential;
    const std::vector<std::uint32_t>* allIndices=&mesh.indices;
    if (mesh.indices.empty()) { sequential.resize(mesh.vertices.size()); for(std::size_t i=0;i<sequential.size();++i) sequential[i]=static_cast<std::uint32_t>(i); allIndices=&sequential; }
    if (allIndices->empty()||allIndices->size()%3u!=0u) { error="GLB export requires triangle indices"; return false; }
    std::vector<MeshPrimitive> primitives=mesh.primitives;
    if (primitives.empty()) primitives.push_back({0,static_cast<std::uint32_t>(allIndices->size()),0});
    for (const auto& primitive:primitives) {
        if (primitive.index_count==0 || primitive.index_count%3u!=0u || primitive.first_index>allIndices->size() || primitive.index_count>allIndices->size()-primitive.first_index || (!mesh.materials.empty()&&primitive.material_index>=mesh.materials.size())) {
            error="GLB export found an invalid primitive range or material index"; return false;
        }
        for (std::size_t i=primitive.first_index;i<static_cast<std::size_t>(primitive.first_index)+primitive.index_count;++i)
            if ((*allIndices)[i]>=mesh.vertices.size()) { error="GLB export index exceeds vertex count"; return false; }
    }
    std::vector<MeshMaterial> materials=mesh.materials; if (materials.empty()) materials.push_back(MeshMaterial{});
    std::string binary; binary.reserve(mesh.vertices.size()*32u+allIndices->size()*4u);
    const std::size_t positionOffset=binary.size();
    float minimum[3]={std::numeric_limits<float>::max(),std::numeric_limits<float>::max(),std::numeric_limits<float>::max()};
    float maximum[3]={std::numeric_limits<float>::lowest(),std::numeric_limits<float>::lowest(),std::numeric_limits<float>::lowest()};
    for (const auto& vertex:mesh.vertices) for (int axis=0;axis<3;++axis) {
        const float value=vertex.position[axis]; if (!std::isfinite(value)) { error="GLB export position contains a non-finite value"; return false; }
        minimum[axis]=std::min(minimum[axis],value); maximum[axis]=std::max(maximum[axis],value); append_float(binary,value);
    }
    const std::size_t positionLength=binary.size()-positionOffset; align4(binary);
    const std::size_t normalOffset=binary.size();
    for (const auto& vertex:mesh.vertices) for (int axis=0;axis<3;++axis) { const float value=std::isfinite(vertex.normal[axis])?vertex.normal[axis]:0.0f; append_float(binary,value); }
    const std::size_t normalLength=binary.size()-normalOffset; align4(binary);
    const std::size_t uvOffset=binary.size();
    for (const auto& vertex:mesh.vertices) for (int axis=0;axis<2;++axis) { const float value=std::isfinite(vertex.uv[axis])?vertex.uv[axis]:0.0f; append_float(binary,value); }
    const std::size_t uvLength=binary.size()-uvOffset; align4(binary);
    struct IndexChunk { std::size_t offset=0,length=0; };
    std::vector<IndexChunk> indexChunks; indexChunks.reserve(primitives.size());
    for (const auto& primitive:primitives) {
        align4(binary); IndexChunk chunk; chunk.offset=binary.size();
        for (std::size_t i=primitive.first_index;i<static_cast<std::size_t>(primitive.first_index)+primitive.index_count;++i) append_u32(binary,(*allIndices)[i]);
        chunk.length=binary.size()-chunk.offset; indexChunks.push_back(chunk);
    }
    if (binary.size()>max_bytes) { error="GLB binary payload exceeds configured size limit"; return false; }

    std::ostringstream json; json << "{\"asset\":{\"version\":\"2.0\",\"generator\":\"AltoriaPlay Studio\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":"; std::string escapedName; json_escape(name,escapedName); json << escapedName << ",\"mesh\":0}],\"meshes\":[{\"name\":" << escapedName << ",\"primitives\":[";
    for (std::size_t i=0;i<primitives.size();++i) {
        if (i) json << ',';
        const auto materialIndex=std::min<std::size_t>(primitives[i].material_index,materials.size()-1);
        json << "{\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},\"indices\":" << (3+i) << ",\"material\":" << materialIndex << ",\"mode\":4}";
    }
    json << "]}],\"materials\":[";
    for (std::size_t i=0;i<materials.size();++i) {
        if (i) json << ',';
        std::string materialName; json_escape(materials[i].name.empty()?std::string("Material ")+std::to_string(i):materials[i].name,materialName);
        json << "{\"name\":" << materialName << ",\"pbrMetallicRoughness\":{\"baseColorFactor\":[";
        for (int c=0;c<4;++c) { if(c) json << ','; json << float_json(std::clamp(std::isfinite(materials[i].base_color[c])?materials[i].base_color[c]:1.0f,0.0f,1.0f)); }
        json << "],\"metallicFactor\":" << float_json(std::clamp(std::isfinite(materials[i].metallic)?materials[i].metallic:0.0f,0.0f,1.0f))
             << ",\"roughnessFactor\":" << float_json(std::clamp(std::isfinite(materials[i].roughness)?materials[i].roughness:1.0f,0.04f,1.0f)) << "}}";
    }
    json << "],\"buffers\":[{\"byteLength\":" << binary.size() << "}],\"bufferViews\":["
         << "{\"buffer\":0,\"byteOffset\":" << positionOffset << ",\"byteLength\":" << positionLength << ",\"target\":34962},"
         << "{\"buffer\":0,\"byteOffset\":" << normalOffset << ",\"byteLength\":" << normalLength << ",\"target\":34962},"
         << "{\"buffer\":0,\"byteOffset\":" << uvOffset << ",\"byteLength\":" << uvLength << ",\"target\":34962}";
    for (const auto& chunk:indexChunks) json << ",{\"buffer\":0,\"byteOffset\":" << chunk.offset << ",\"byteLength\":" << chunk.length << ",\"target\":34963}";
    json << "],\"accessors\":["
         << "{\"bufferView\":0,\"componentType\":5126,\"count\":" << mesh.vertices.size() << ",\"type\":\"VEC3\",\"min\":[" << float_json(minimum[0]) << ',' << float_json(minimum[1]) << ',' << float_json(minimum[2]) << "],\"max\":[" << float_json(maximum[0]) << ',' << float_json(maximum[1]) << ',' << float_json(maximum[2]) << "]},"
         << "{\"bufferView\":1,\"componentType\":5126,\"count\":" << mesh.vertices.size() << ",\"type\":\"VEC3\"},"
         << "{\"bufferView\":2,\"componentType\":5126,\"count\":" << mesh.vertices.size() << ",\"type\":\"VEC2\"}";
    for (std::size_t i=0;i<primitives.size();++i) json << ",{\"bufferView\":" << (3+i) << ",\"componentType\":5125,\"count\":" << primitives[i].index_count << ",\"type\":\"SCALAR\"}";
    json << "]}";
    std::string jsonBytes=json.str(); while ((jsonBytes.size()&3u)!=0u) jsonBytes.push_back(' ');
    const std::size_t total=12u+8u+jsonBytes.size()+8u+binary.size();
    if (total>max_bytes || total>(std::numeric_limits<std::uint32_t>::max)()) { error="GLB file exceeds configured size limit"; return false; }
    std::string result; result.reserve(total); append_u32(result,kGlbMagic); append_u32(result,2); append_u32(result,static_cast<std::uint32_t>(total));
    append_u32(result,static_cast<std::uint32_t>(jsonBytes.size())); append_u32(result,kJsonChunk); result+=jsonBytes;
    align4(binary); append_u32(result,static_cast<std::uint32_t>(binary.size())); append_u32(result,kBinChunk); result+=binary;
    output=std::move(result); error.clear(); return true;
}

} // namespace altoria::engine

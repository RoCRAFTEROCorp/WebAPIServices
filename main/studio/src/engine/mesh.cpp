#include "engine/mesh.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <sstream>
#include <string_view>
#include <cstdint>

namespace altoria::engine {
namespace {
struct ObjIndex { int position=-1, uv=-1, normal=-1; };
struct Vec3 { float x=0,y=0,z=0; };
Vec3 sub(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec3 cross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
Vec3 normalize(Vec3 v){const float length=std::sqrt(v.x*v.x+v.y*v.y+v.z*v.z);if(length<1e-10f)return {0,1,0};return {v.x/length,v.y/length,v.z/length};}
bool resolve_index(int value,std::size_t count,int& result){if(value==0)return false;const long long index=value>0?static_cast<long long>(value-1):static_cast<long long>(count)+value;if(index<0||index>=static_cast<long long>(count))return false;result=int(index);return true;}
bool parse_face_token(const std::string& token,std::size_t pc,std::size_t tc,std::size_t nc,ObjIndex& out){
    std::string parts[3];std::size_t part=0;for(char c:token){if(c=='/'){if(part>=2)return false;++part;}else parts[part]+=c;}
    try{if(parts[0].empty()||!resolve_index(std::stoi(parts[0]),pc,out.position))return false;
        if(!parts[1].empty()&&!resolve_index(std::stoi(parts[1]),tc,out.uv))return false;
        if(!parts[2].empty()&&!resolve_index(std::stoi(parts[2]),nc,out.normal))return false;
    }catch(...){return false;}return true;
}
void initialize_bounds(MeshData& mesh) {
    mesh.bounds_min[0]=mesh.bounds_min[1]=mesh.bounds_min[2]=std::numeric_limits<float>::max();
    mesh.bounds_max[0]=mesh.bounds_max[1]=mesh.bounds_max[2]=std::numeric_limits<float>::lowest();
}
void include_vertex(MeshData& mesh, const MeshVertex& vertex) {
    for (int axis=0; axis<3; ++axis) {
        mesh.bounds_min[axis]=std::min(mesh.bounds_min[axis],vertex.position[axis]);
        mesh.bounds_max[axis]=std::max(mesh.bounds_max[axis],vertex.position[axis]);
    }
}
void append_triangle(MeshData& mesh, const Vec3 positions[3], Vec3 normal) {
    normal=normalize(normal);
    for (int i=0;i<3;++i) {
        MeshVertex vertex;
        vertex.position[0]=positions[i].x; vertex.position[1]=positions[i].y; vertex.position[2]=positions[i].z;
        vertex.normal[0]=normal.x; vertex.normal[1]=normal.y; vertex.normal[2]=normal.z;
        include_vertex(mesh,vertex);
        mesh.indices.push_back(static_cast<uint32_t>(mesh.vertices.size()));
        mesh.vertices.push_back(vertex);
    }
}
bool finite_vec(const Vec3& value) {
    return std::isfinite(value.x)&&std::isfinite(value.y)&&std::isfinite(value.z);
}
}

bool parse_obj(const std::string& source,MeshData& output,std::string& error,std::size_t max_vertices){
    if(source.empty()||source.size()>128u*1024u*1024u){error="OBJ source is empty or exceeds 128 MiB";return false;}
    std::vector<Vec3> positions,normals;std::vector<std::array<float,2>> uvs;MeshData mesh;
    std::istringstream input(source);std::string line;std::size_t lineNumber=0;
    mesh.bounds_min[0]=mesh.bounds_min[1]=mesh.bounds_min[2]=std::numeric_limits<float>::max();
    mesh.bounds_max[0]=mesh.bounds_max[1]=mesh.bounds_max[2]=std::numeric_limits<float>::lowest();
    while(std::getline(input,line)){
        ++lineNumber;std::istringstream row(line);std::string kind;if(!(row>>kind)||kind[0]=='#')continue;
        if(kind=="v") {Vec3 v;if(!(row>>v.x>>v.y>>v.z)||!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z)){error="invalid OBJ position at line "+std::to_string(lineNumber);return false;}positions.push_back(v);}
        else if(kind=="vn") {Vec3 v;if(!(row>>v.x>>v.y>>v.z)||!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z)){error="invalid OBJ normal at line "+std::to_string(lineNumber);return false;}normals.push_back(normalize(v));}
        else if(kind=="vt") {std::array<float,2> uv{};if(!(row>>uv[0]>>uv[1])||!std::isfinite(uv[0])||!std::isfinite(uv[1])){error="invalid OBJ UV at line "+std::to_string(lineNumber);return false;}uvs.push_back(uv);}
        else if(kind=="f") {
            std::vector<ObjIndex> face;std::string token;
            while(row>>token){if(token[0]=='#')break;ObjIndex index;if(!parse_face_token(token,positions.size(),uvs.size(),normals.size(),index)){error="invalid OBJ face index at line "+std::to_string(lineNumber);return false;}face.push_back(index);}
            if(face.size()<3){error="OBJ face has fewer than three vertices at line "+std::to_string(lineNumber);return false;}
            for(std::size_t triangle=1;triangle+1<face.size();++triangle){const ObjIndex tri[3]={face[0],face[triangle],face[triangle+1]};
                if(mesh.vertices.size()+3>max_vertices){error="OBJ exceeds configured vertex limit";return false;}
                const Vec3 a=positions[std::size_t(tri[0].position)],b=positions[std::size_t(tri[1].position)],c=positions[std::size_t(tri[2].position)];
                const Vec3 faceNormal=normalize(cross(sub(b,a),sub(c,a)));
                for(int corner=0;corner<3;++corner){const Vec3 p=positions[std::size_t(tri[corner].position)];MeshVertex vertex;
                    vertex.position[0]=p.x;vertex.position[1]=p.y;vertex.position[2]=p.z;
                    const Vec3 n=tri[corner].normal>=0?normals[std::size_t(tri[corner].normal)]:faceNormal;
                    vertex.normal[0]=n.x;vertex.normal[1]=n.y;vertex.normal[2]=n.z;
                    if(tri[corner].uv>=0){const auto& uv=uvs[std::size_t(tri[corner].uv)];vertex.uv[0]=uv[0];vertex.uv[1]=uv[1];}
                    mesh.bounds_min[0]=std::min(mesh.bounds_min[0],p.x);mesh.bounds_min[1]=std::min(mesh.bounds_min[1],p.y);mesh.bounds_min[2]=std::min(mesh.bounds_min[2],p.z);
                    mesh.bounds_max[0]=std::max(mesh.bounds_max[0],p.x);mesh.bounds_max[1]=std::max(mesh.bounds_max[1],p.y);mesh.bounds_max[2]=std::max(mesh.bounds_max[2],p.z);
                    mesh.indices.push_back(static_cast<uint32_t>(mesh.vertices.size()));mesh.vertices.push_back(vertex);
                }
            }
        }
    }
    if(mesh.vertices.empty()){error="OBJ contains no triangle geometry";return false;}
    output=std::move(mesh);return true;
}


bool parse_stl(const std::string& source, MeshData& output, std::string& error, std::size_t max_vertices) {
    if (source.empty() || source.size() > 128u*1024u*1024u) {
        error="STL source is empty or exceeds 128 MiB"; return false;
    }
    MeshData mesh; initialize_bounds(mesh);
    auto read_u32 = [&](std::size_t offset, std::uint32_t& value) {
        if (offset+4>source.size()) return false;
        value=static_cast<std::uint32_t>(static_cast<unsigned char>(source[offset])) |
            (static_cast<std::uint32_t>(static_cast<unsigned char>(source[offset+1]))<<8) |
            (static_cast<std::uint32_t>(static_cast<unsigned char>(source[offset+2]))<<16) |
            (static_cast<std::uint32_t>(static_cast<unsigned char>(source[offset+3]))<<24);
        return true;
    };
    std::uint32_t triangleCount=0;
    const bool binaryHeader=source.size()>=84 && read_u32(80,triangleCount) &&
        triangleCount<=max_vertices/3 && 84ull+static_cast<std::uint64_t>(triangleCount)*50ull==source.size();
    if (binaryHeader) {
        for (std::uint32_t triangle=0; triangle<triangleCount; ++triangle) {
            const std::size_t offset=84u+static_cast<std::size_t>(triangle)*50u;
            float values[12]{};
            for (int value=0; value<12; ++value) {
                std::uint32_t bits=0; if(!read_u32(offset+static_cast<std::size_t>(value)*4u,bits)) { error="truncated binary STL triangle"; return false; }
                std::memcpy(&values[value],&bits,sizeof(float));
                if(!std::isfinite(values[value])) { error="binary STL contains non-finite geometry"; return false; }
            }
            const Vec3 normal{values[0],values[1],values[2]};
            const Vec3 vertices[3]={{values[3],values[4],values[5]}, {values[6],values[7],values[8]}, {values[9],values[10],values[11]}};
            append_triangle(mesh,vertices,normal);
        }
    } else {
        std::istringstream input(source); std::string token;
        while(input>>token) {
            if(token!="facet") continue;
            std::string normalKeyword; Vec3 normal;
            if(!(input>>normalKeyword>>normal.x>>normal.y>>normal.z) || normalKeyword!="normal" || !finite_vec(normal)) {
                error="invalid ASCII STL facet normal"; return false;
            }
            std::string outer, loop;
            if(!(input>>outer>>loop) || outer!="outer" || loop!="loop") { error="invalid ASCII STL outer loop"; return false; }
            Vec3 vertices[3];
            for(auto& vertex:vertices) {
                std::string vertexKeyword;
                if(!(input>>vertexKeyword>>vertex.x>>vertex.y>>vertex.z) || vertexKeyword!="vertex" || !finite_vec(vertex)) {
                    error="invalid ASCII STL vertex"; return false;
                }
            }
            std::string endLoop,endFacet;
            if(!(input>>endLoop>>endFacet) || endLoop!="endloop" || endFacet!="endfacet") { error="invalid ASCII STL facet terminator"; return false; }
            if(mesh.vertices.size()+3>max_vertices) { error="STL exceeds configured vertex limit"; return false; }
            append_triangle(mesh,vertices,normal);
        }
    }
    if(mesh.vertices.empty()) { error="STL contains no triangle geometry"; return false; }
    output=std::move(mesh); error.clear(); return true;
}

bool parse_ply_ascii(const std::string& source, MeshData& output, std::string& error, std::size_t max_vertices) {
    if(source.empty() || source.size()>128u*1024u*1024u) { error="PLY source is empty or exceeds 128 MiB"; return false; }
    std::istringstream input(source); std::string line;
    if(!std::getline(input,line) || line!="ply") { error="PLY magic header is missing"; return false; }
    bool ascii=false, ended=false, inVertex=false;
    std::size_t vertexCount=0, faceCount=0;
    std::vector<std::string> properties;
    while(std::getline(input,line)) {
        std::istringstream row(line); std::string keyword;
        if(!(row>>keyword)) continue;
        if(keyword=="format") { std::string format,version; row>>format>>version; ascii=(format=="ascii"&&version=="1.0"); }
        else if(keyword=="element") { std::string element; std::size_t count=0; if(!(row>>element>>count)) { error="invalid PLY element declaration"; return false; } inVertex=(element=="vertex"); if(inVertex) vertexCount=count; if(element=="face") faceCount=count; }
        else if(keyword=="property" && inVertex) { std::string type,name; if(!(row>>type>>name) || type=="list") { error="unsupported PLY vertex property"; return false; } properties.push_back(name); }
        else if(keyword=="end_header") { ended=true; break; }
    }
    if(!ascii || !ended || vertexCount<3 || vertexCount>max_vertices || faceCount==0 || faceCount>max_vertices/3) {
        error="PLY must be ASCII 1.0 with bounded vertex and face counts"; return false;
    }
    auto propertyIndex=[&](const std::string& name)->int { auto it=std::find(properties.begin(),properties.end(),name); return it==properties.end()?-1:static_cast<int>(it-properties.begin()); };
    const int ix=propertyIndex("x"), iy=propertyIndex("y"), iz=propertyIndex("z");
    if(ix<0||iy<0||iz<0) { error="PLY vertices must declare x, y and z properties"; return false; }
    const int inx=propertyIndex("nx"), iny=propertyIndex("ny"), inz=propertyIndex("nz");
    const int iu=propertyIndex("u")>=0?propertyIndex("u"):propertyIndex("s");
    const int iv=propertyIndex("v")>=0?propertyIndex("v"):propertyIndex("t");
    std::vector<MeshVertex> sourceVertices; sourceVertices.reserve(vertexCount);
    for(std::size_t i=0;i<vertexCount;++i) {
        if(!std::getline(input,line)) { error="truncated PLY vertex table"; return false; }
        std::istringstream row(line); std::vector<float> values; float value=0;
        while(row>>value) { if(!std::isfinite(value)) { error="PLY contains non-finite vertex data"; return false; } values.push_back(value); }
        if(values.size()<properties.size()) { error="PLY vertex has fewer values than its property declaration"; return false; }
        MeshVertex vertex; vertex.position[0]=values[static_cast<std::size_t>(ix)]; vertex.position[1]=values[static_cast<std::size_t>(iy)]; vertex.position[2]=values[static_cast<std::size_t>(iz)];
        if(inx>=0&&iny>=0&&inz>=0) { vertex.normal[0]=values[static_cast<std::size_t>(inx)]; vertex.normal[1]=values[static_cast<std::size_t>(iny)]; vertex.normal[2]=values[static_cast<std::size_t>(inz)]; }
        if(iu>=0&&iv>=0) { vertex.uv[0]=values[static_cast<std::size_t>(iu)]; vertex.uv[1]=values[static_cast<std::size_t>(iv)]; }
        sourceVertices.push_back(vertex);
    }
    MeshData mesh; initialize_bounds(mesh);
    for(std::size_t face=0; face<faceCount; ++face) {
        if(!std::getline(input,line)) { error="truncated PLY face table"; return false; }
        std::istringstream row(line); std::size_t count=0;
        if(!(row>>count)||count<3||count>vertexCount||mesh.vertices.size()+(count-2)*3>max_vertices) { error="invalid or oversized PLY face"; return false; }
        std::vector<std::size_t> indices(count);
        for(auto& index:indices) if(!(row>>index)||index>=sourceVertices.size()) { error="PLY face index is outside vertex table"; return false; }
        for(std::size_t tri=1;tri+1<count;++tri) {
            const std::size_t triIndices[3]={indices[0],indices[tri],indices[tri+1]};
            const auto& a=sourceVertices[triIndices[0]]; const auto& b=sourceVertices[triIndices[1]]; const auto& c=sourceVertices[triIndices[2]];
            const Vec3 pa{a.position[0],a.position[1],a.position[2]}, pb{b.position[0],b.position[1],b.position[2]}, pc{c.position[0],c.position[1],c.position[2]};
            const Vec3 faceNormal=normalize(cross(sub(pb,pa),sub(pc,pa)));
            for(const auto index:triIndices) { MeshVertex vertex=sourceVertices[index]; if(inx<0||iny<0||inz<0) { vertex.normal[0]=faceNormal.x; vertex.normal[1]=faceNormal.y; vertex.normal[2]=faceNormal.z; } include_vertex(mesh,vertex); mesh.indices.push_back(static_cast<uint32_t>(mesh.vertices.size())); mesh.vertices.push_back(vertex); }
        }
    }
    if(mesh.vertices.empty()) { error="PLY contains no triangle geometry"; return false; }
    output=std::move(mesh); error.clear(); return true;
}

bool skin_vertices(const std::vector<MeshVertex>& source,const std::vector<JointInfluence>& influences,
                   const std::vector<SkinMatrix>& palette,std::vector<MeshVertex>& output,std::string& error){
    if(source.size()!=influences.size()){error="skin influence count must match vertex count";return false;}
    if(palette.empty()){error="joint palette is empty";return false;}
    output=source;
    for(std::size_t i=0;i<source.size();++i){float sum=0;for(float w:influences[i].weights){if(!std::isfinite(w)||w<0){error="skin weights must be finite and non-negative";return false;}sum+=w;}
        if(sum<=1e-7f) continue;
        float p[4]={0,0,0,1},n[3]={0,0,0};
        for(int influence=0;influence<8;++influence){const float weight=influences[i].weights[influence]/sum;if(weight<=0)continue;const auto joint=influences[i].joints[influence];if(joint>=palette.size()){error="skin influence references a joint outside the palette";return false;}const auto& m=palette[joint].values;
            const float vx=source[i].position[0],vy=source[i].position[1],vz=source[i].position[2];
            p[0]+=(m[0]*vx+m[4]*vy+m[8]*vz+m[12])*weight;
            p[1]+=(m[1]*vx+m[5]*vy+m[9]*vz+m[13])*weight;
            p[2]+=(m[2]*vx+m[6]*vy+m[10]*vz+m[14])*weight;
            // Normals use the inverse-transpose of each joint's linear transform;
            // applying the position matrix directly breaks non-uniform bone scales.
            const float a=m[0], b=m[4], c=m[8], d=m[1], e=m[5], f=m[9], g=m[2], h=m[6], k=m[10];
            const float determinant=a*(e*k-f*h)-b*(d*k-f*g)+c*(d*h-e*g);
            if (std::fabs(determinant) > 1e-10f) {
                const float invDet = 1.0f / determinant;
                const float nx = ((e*k-f*h)*source[i].normal[0] + (f*g-d*k)*source[i].normal[1] + (d*h-e*g)*source[i].normal[2]) * invDet;
                const float ny = ((c*h-b*k)*source[i].normal[0] + (a*k-c*g)*source[i].normal[1] + (b*g-a*h)*source[i].normal[2]) * invDet;
                const float nz = ((b*f-c*e)*source[i].normal[0] + (c*d-a*f)*source[i].normal[1] + (a*e-b*d)*source[i].normal[2]) * invDet;
                n[0] += nx * weight;
                n[1] += ny * weight;
                n[2] += nz * weight;
            } else {
                n[0] += source[i].normal[0] * weight;
                n[1] += source[i].normal[1] * weight;
                n[2] += source[i].normal[2] * weight;
            }
        }
        output[i].position[0]=p[0];output[i].position[1]=p[1];output[i].position[2]=p[2];
        const float length=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);if(length>1e-7f){output[i].normal[0]=n[0]/length;output[i].normal[1]=n[1]/length;output[i].normal[2]=n[2]/length;}
    }
    return true;
}

} // namespace altoria::engine

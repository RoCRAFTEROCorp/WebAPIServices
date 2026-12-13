#include "engine/mesh.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>
#include <string_view>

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

bool skin_vertices(const std::vector<MeshVertex>& source,const std::vector<JointInfluence>& influences,
                   const std::vector<SkinMatrix>& palette,std::vector<MeshVertex>& output,std::string& error){
    if(source.size()!=influences.size()){error="skin influence count must match vertex count";return false;}
    if(palette.empty()){error="joint palette is empty";return false;}
    output=source;
    for(std::size_t i=0;i<source.size();++i){float sum=0;for(float w:influences[i].weights){if(!std::isfinite(w)||w<0){error="skin weights must be finite and non-negative";return false;}sum+=w;}
        if(sum<=1e-7f) continue;
        float p[4]={0,0,0,1},n[3]={0,0,0};
        for(int influence=0;influence<4;++influence){const float weight=influences[i].weights[influence]/sum;if(weight<=0)continue;const auto joint=influences[i].joints[influence];if(joint>=palette.size()){error="skin influence references a joint outside the palette";return false;}const auto& m=palette[joint].values;
            const float vx=source[i].position[0],vy=source[i].position[1],vz=source[i].position[2];
            p[0]+=(m[0]*vx+m[4]*vy+m[8]*vz+m[12])*weight;
            p[1]+=(m[1]*vx+m[5]*vy+m[9]*vz+m[13])*weight;
            p[2]+=(m[2]*vx+m[6]*vy+m[10]*vz+m[14])*weight;
            n[0]+=(m[0]*source[i].normal[0]+m[4]*source[i].normal[1]+m[8]*source[i].normal[2])*weight;
            n[1]+=(m[1]*source[i].normal[0]+m[5]*source[i].normal[1]+m[9]*source[i].normal[2])*weight;
            n[2]+=(m[2]*source[i].normal[0]+m[6]*source[i].normal[1]+m[10]*source[i].normal[2])*weight;
        }
        output[i].position[0]=p[0];output[i].position[1]=p[1];output[i].position[2]=p[2];
        const float length=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);if(length>1e-7f){output[i].normal[0]=n[0]/length;output[i].normal[1]=n[1]/length;output[i].normal[2]=n[2]/length;}
    }
    return true;
}

} // namespace altoria::engine

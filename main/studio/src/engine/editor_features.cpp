#include "engine/editor_features.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <iterator>
#include <sstream>
#include <unordered_set>
#include <unordered_map>

namespace altoria::engine {
namespace {

float dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
Vec3 sub(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
Vec3 mul(Vec3 a, float s) { return {a.x*s, a.y*s, a.z*s}; }
float clamp_finite(float v, float low, float high, float fallback) {
    return std::isfinite(v) ? std::clamp(v, low, high) : fallback;
}

bool inverse_basis(const Instance& instance, const Vec3& value, Vec3& output) {
    const float a00=instance.transform[0], a01=instance.transform[4], a02=instance.transform[8];
    const float a10=instance.transform[1], a11=instance.transform[5], a12=instance.transform[9];
    const float a20=instance.transform[2], a21=instance.transform[6], a22=instance.transform[10];
    const float c00=a11*a22-a12*a21, c01=a02*a21-a01*a22, c02=a01*a12-a02*a11;
    const float c10=a12*a20-a10*a22, c11=a00*a22-a02*a20, c12=a02*a10-a00*a12;
    const float c20=a10*a21-a11*a20, c21=a01*a20-a00*a21, c22=a00*a11-a01*a10;
    const float determinant=a00*c00+a01*c10+a02*c20;
    if (!std::isfinite(determinant) || std::fabs(determinant)<1e-8f) return false;
    const float inv=1.0f/determinant;
    output={ (c00*value.x+c01*value.y+c02*value.z)*inv,
             (c10*value.x+c11*value.y+c12*value.z)*inv,
             (c20*value.x+c21*value.y+c22*value.z)*inv };
    return std::isfinite(output.x)&&std::isfinite(output.y)&&std::isfinite(output.z);
}

Vec3 parse_size(const Instance& instance) {
    const auto it=instance.properties.find("size");
    if(it==instance.properties.end()) return {4,1,2};
    std::istringstream input(it->second);
    Vec3 result{4,1,2}; char comma=0;
    input>>result.x>>comma>>result.y>>comma>>result.z;
    result.x=clamp_finite(std::fabs(result.x),0.05f,100000.0f,4.0f);
    result.y=clamp_finite(std::fabs(result.y),0.05f,100000.0f,1.0f);
    result.z=clamp_finite(std::fabs(result.z),0.05f,100000.0f,2.0f);
    return result;
}

bool parse_float_list(const std::string& input, std::size_t expected,
                      std::vector<float>& values) {
    values.clear();
    std::istringstream stream(input);
    std::string token;
    while(std::getline(stream,token,',')) {
        char* end=nullptr;
        const float value=std::strtof(token.c_str(),&end);
        if(end==token.c_str() || *end!='\0' || !std::isfinite(value)) return false;
        values.push_back(value);
        if(values.size()>expected) return false;
    }
    return values.size()==expected;
}

} // namespace

bool ray_intersect_instance(const Ray& ray, const Instance& instance, float& distance) {
    if(instance.class_name!="Part" && instance.class_name!="MeshPart" &&
       instance.class_name!="SpawnLocation" && instance.class_name!="Terrain") return false;
    Vec3 localOrigin{}, localDirection{};
    const Vec3 translation{instance.transform[12],instance.transform[13],instance.transform[14]};
    if(!inverse_basis(instance,sub(ray.origin,translation),localOrigin) ||
       !inverse_basis(instance,ray.direction,localDirection)) return false;
    const Vec3 size=parse_size(instance);
    const Vec3 half{size.x*0.5f,size.y*0.5f,size.z*0.5f};
    float tMin=0.0f, tMax=std::numeric_limits<float>::max();
    const float origins[3]={localOrigin.x,localOrigin.y,localOrigin.z};
    const float directions[3]={localDirection.x,localDirection.y,localDirection.z};
    const float extents[3]={half.x,half.y,half.z};
    for(int axis=0;axis<3;++axis) {
        if(std::fabs(directions[axis])<1e-8f) {
            if(origins[axis]<-extents[axis]||origins[axis]>extents[axis]) return false;
            continue;
        }
        float a=(-extents[axis]-origins[axis])/directions[axis];
        float b=( extents[axis]-origins[axis])/directions[axis];
        if(a>b) std::swap(a,b);
        tMin=std::max(tMin,a); tMax=std::min(tMax,b);
        if(tMin>tMax) return false;
    }
    if(tMax<0.0f) return false;
    distance=tMin>0.0f?tMin:tMax;
    return std::isfinite(distance)&&distance>=0.0f;
}

std::vector<RayHit> ray_pick(const Ray& ray,const ATDocument& document,float max_distance) {
    std::vector<RayHit> hits;
    const float len=std::sqrt(dot(ray.direction,ray.direction));
    if(!std::isfinite(len)||len<1e-8f) return hits;
    const Ray normalized{ray.origin,mul(ray.direction,1.0f/len)};
    for(const auto& instance:document.instances) {
        const auto hidden=instance.properties.find("render");
        if(hidden!=instance.properties.end()&&hidden->second=="false") continue;
        float distance=0.0f;
        if(ray_intersect_instance(normalized,instance,distance)&&distance<=max_distance)
            hits.push_back({instance.id,distance});
    }
    std::sort(hits.begin(),hits.end(),[](const RayHit& a,const RayHit& b){return a.distance<b.distance;});
    return hits;
}

void SelectionSet::clear(){ids_.clear();}
void SelectionSet::set(const std::string& id){ids_.clear();if(!id.empty())ids_.push_back(id);}
void SelectionSet::toggle(const std::string& id){if(id.empty())return;if(contains(id))remove(id);else add(id);}
void SelectionSet::add(const std::string& id){if(!id.empty()&&!contains(id))ids_.push_back(id);}
void SelectionSet::remove(const std::string& id){ids_.erase(std::remove(ids_.begin(),ids_.end(),id),ids_.end());}
bool SelectionSet::contains(const std::string& id)const{return std::find(ids_.begin(),ids_.end(),id)!=ids_.end();}
void SelectionSet::prune(const ATDocument& document){std::unordered_set<std::string> valid;for(const auto& i:document.instances)valid.insert(i.id);ids_.erase(std::remove_if(ids_.begin(),ids_.end(),[&](const std::string& id){return !valid.count(id);}),ids_.end());}

float snap_value(float value,float increment){if(!std::isfinite(value)||!std::isfinite(increment)||increment<=0)return value;return std::round(value/increment)*increment;}
Vec3 snap_vector(Vec3 value,float increment){return {snap_value(value.x,increment),snap_value(value.y,increment),snap_value(value.z,increment)};}

bool transform_selection(ATDocument& document,const SelectionSet& selection,Vec3 translation,
                         float yaw_radians,float scale_factor,const SnapSettings& snap) {
    if(selection.ids().empty())return false;
    if(snap.enabled) translation=snap_vector(translation,snap.move);
    if(!std::isfinite(yaw_radians)||!std::isfinite(scale_factor)||scale_factor<=0)return false;
    const float angle=snap.enabled?snap_value(yaw_radians,snap.rotate_degrees*0.017453292519943295f):yaw_radians;
    const float c=std::cos(angle),s=std::sin(angle);
    Vec3 pivot{};std::size_t pivotCount=0;bool explicitPivot=false;
    for(const auto& instance:document.instances){
        if(!selection.contains(instance.id))continue;
        const auto custom=instance.properties.find("custom_pivot");
        if(custom!=instance.properties.end()){
            std::istringstream input(custom->second);char comma1=0,comma2=0;
            if(input>>pivot.x>>comma1>>pivot.y>>comma2>>pivot.z && comma1==',' && comma2==',' &&
               std::isfinite(pivot.x)&&std::isfinite(pivot.y)&&std::isfinite(pivot.z)){explicitPivot=true;break;}
        }
        pivot.x+=instance.transform[12];pivot.y+=instance.transform[13];pivot.z+=instance.transform[14];++pivotCount;
    }
    if(!explicitPivot&&pivotCount>0){pivot.x/=float(pivotCount);pivot.y/=float(pivotCount);pivot.z/=float(pivotCount);}
    bool changed=false;
    for(auto& instance:document.instances){
        if(!selection.contains(instance.id))continue;
        float px=instance.transform[12]+translation.x-pivot.x;
        float py=instance.transform[13]+translation.y-pivot.y;
        float pz=instance.transform[14]+translation.z-pivot.z;
        if(scale_factor!=1.0f){px*=scale_factor;py*=scale_factor;pz*=scale_factor;}
        const float rotatedX=px*c+pz*s;
        const float rotatedZ=-px*s+pz*c;
        instance.transform[12]=pivot.x+rotatedX;instance.transform[13]=pivot.y+py;instance.transform[14]=pivot.z+rotatedZ;
        const float m0=instance.transform[0],m2=instance.transform[2],m8=instance.transform[8],m10=instance.transform[10];
        instance.transform[0]=m0*c+m2*s;
        instance.transform[2]=-m0*s+m2*c;
        instance.transform[8]=m8*c+m10*s;
        instance.transform[10]=-m8*s+m10*c;
        auto it=instance.properties.find("size");
        if(it!=instance.properties.end()&&scale_factor!=1.0f){
            Vec3 size=parse_size(instance);
            size.x=std::clamp(size.x*scale_factor,0.05f,100000.0f);
            size.y=std::clamp(size.y*scale_factor,0.05f,100000.0f);
            size.z=std::clamp(size.z*scale_factor,0.05f,100000.0f);
            std::ostringstream out;out.precision(6);out<<size.x<<','<<size.y<<','<<size.z;it->second=out.str();
        }
        instance.properties_json.clear();changed=true;
    }
    return changed;
}

namespace {
bool has_selected_ancestor(const ATDocument& document, const SelectionSet& selection, const Instance& instance) {
    std::string parent = instance.parent_id;
    std::size_t guard = 0;
    while (!parent.empty() && guard++ <= document.instances.size()) {
        if (selection.contains(parent)) return true;
        const Instance* ancestor = nullptr;
        for (const auto& candidate : document.instances) if (candidate.id == parent) { ancestor = &candidate; break; }
        if (!ancestor) break;
        parent = ancestor->parent_id;
    }
    return false;
}

std::vector<const Instance*> selected_roots(const ATDocument& document, const SelectionSet& selection) {
    std::vector<const Instance*> roots;
    for (const auto& instance : document.instances)
        if (selection.contains(instance.id) && !has_selected_ancestor(document, selection, instance)) roots.push_back(&instance);
    return roots;
}

} // namespace

bool duplicate_selection(ATDocument& document,const SelectionSet& selection,Vec3 offset,
                         SelectionSet& duplicated,std::string& error) {
    duplicated.clear();
    if(!std::isfinite(offset.x)||!std::isfinite(offset.y)||!std::isfinite(offset.z)) {error="duplicate offset must be finite";return false;}
    const auto roots=selected_roots(document,selection);
    if(roots.empty()){error="select at least one instance to duplicate";return false;}
    std::unordered_set<std::string> included;
    std::vector<std::string> pending;
    for(const auto* root:roots){included.insert(root->id);pending.push_back(root->id);}
    for(std::size_t i=0;i<pending.size();++i)
        for(const auto& child:document.instances) if(child.parent_id==pending[i]&&included.insert(child.id).second) pending.push_back(child.id);
    std::unordered_map<std::string,std::string> remapped;
    for(const auto& instance:document.instances) if(included.count(instance.id)) remapped.emplace(instance.id,generate_instance_id());
    std::vector<Instance> copies;copies.reserve(included.size());
    for(const auto& source:document.instances){
        if(!included.count(source.id))continue;
        Instance copy=source;copy.id=remapped.at(source.id);
        const auto parent=remapped.find(source.parent_id);
        if(parent!=remapped.end())copy.parent_id=parent->second;
        copy.transform[12]+=offset.x;copy.transform[13]+=offset.y;copy.transform[14]+=offset.z;
        if(std::any_of(roots.begin(),roots.end(),[&](const Instance* root){return root->id==source.id;})) copy.name += " Copy";
        copy.properties_json.clear();copies.push_back(std::move(copy));
    }
    for(const auto* root:roots)duplicated.add(remapped.at(root->id));
    document.instances.insert(document.instances.end(),std::make_move_iterator(copies.begin()),std::make_move_iterator(copies.end()));
    error.clear();return true;
}

bool group_selection(ATDocument& document,const SelectionSet& selection,const std::string& groupName,
                     std::string& groupId,std::string& error) {
    const auto roots=selected_roots(document,selection);
    if(roots.size()<2){error="select at least two hierarchy roots to create a Model";return false;}
    std::string parent=roots.front()->parent_id;
    for(const auto* item:roots) if(item->parent_id!=parent){
        const Instance* workspace=nullptr;
        for(const auto& candidate:document.instances) if(candidate.class_name=="Workspace"&&candidate.parent_id.empty()){workspace=&candidate;break;}
        parent=workspace?workspace->id:std::string{};break;
    }
    Instance group;group.id=generate_instance_id();group.class_name="Model";
    group.name=groupName.empty()?"Model":groupName;group.parent_id=parent;
    for(auto& item:document.instances) if(std::any_of(roots.begin(),roots.end(),[&](const Instance* root){return root->id==item.id;})) item.parent_id=group.id;
    groupId=group.id;document.instances.push_back(std::move(group));error.clear();return true;
}

bool ungroup_selection(ATDocument& document,const SelectionSet& selection,SelectionSet& ungrouped,std::string& error) {
    ungrouped.clear();std::unordered_set<std::string> removeIds;
    const auto roots=selected_roots(document,selection);
    for(const auto* selected:roots){
        if(selected->class_name!="Model"){continue;}
        const std::string modelId=selected->id,parentId=selected->parent_id;
        for(auto& child:document.instances) if(child.parent_id==modelId){child.parent_id=parentId;ungrouped.add(child.id);}
        removeIds.insert(modelId);
    }
    if(removeIds.empty()){error="select one or more Model instances to ungroup";return false;}
    document.instances.erase(std::remove_if(document.instances.begin(),document.instances.end(),[&](const Instance& i){return removeIds.count(i.id)!=0;}),document.instances.end());
    error.clear();return true;
}

bool align_selection(ATDocument& document,const SelectionSet& selection,char axis,AlignmentMode mode,std::string& error) {
    const int component=axis=='x'||axis=='X'?0:axis=='y'||axis=='Y'?1:axis=='z'||axis=='Z'?2:-1;
    if(component<0){error="alignment axis must be x, y or z";return false;}
    std::vector<Instance*> items;float boundsMin=std::numeric_limits<float>::max(),boundsMax=std::numeric_limits<float>::lowest();
    for(auto& instance:document.instances) if(selection.contains(instance.id)){
        const Vec3 size=parse_size(instance);const float half=component==0?size.x*0.5f:component==1?size.y*0.5f:size.z*0.5f;
        const float center=instance.transform[12+component];boundsMin=std::min(boundsMin,center-half);boundsMax=std::max(boundsMax,center+half);items.push_back(&instance);
    }
    if(items.size()<2){error="select at least two instances to align";return false;}
    const float target=mode==AlignmentMode::Minimum?boundsMin:mode==AlignmentMode::Maximum?boundsMax:(boundsMin+boundsMax)*0.5f;
    for(auto* item:items){const Vec3 size=parse_size(*item);const float half=component==0?size.x*0.5f:component==1?size.y*0.5f:size.z*0.5f;
        item->transform[12+component]=mode==AlignmentMode::Minimum?target+half:mode==AlignmentMode::Maximum?target-half:target;item->properties_json.clear();}
    error.clear();return true;
}

bool set_selection_pivot(ATDocument& document,const SelectionSet& selection,Vec3 pivot,std::string& error){
    if(selection.ids().empty()||!std::isfinite(pivot.x)||!std::isfinite(pivot.y)||!std::isfinite(pivot.z)){error="select instances and provide a finite pivot";return false;}
    std::ostringstream value;value.precision(9);value<<pivot.x<<','<<pivot.y<<','<<pivot.z;
    bool changed=false;for(auto& instance:document.instances)if(selection.contains(instance.id)){instance.properties["custom_pivot"]=value.str();instance.properties_json.clear();changed=true;}
    if(!changed){error="selection no longer exists";return false;}error.clear();return true;
}

bool reset_selection_pivot(ATDocument& document,const SelectionSet& selection){
    bool changed=false;for(auto& instance:document.instances)if(selection.contains(instance.id)){changed|=instance.properties.erase("custom_pivot")>0;instance.properties_json.clear();}return changed;
}

bool TerrainGrid::create(std::size_t width,std::size_t depth,float cell_size,float initial_height){
    if(width<2||depth<2||width>kMaxDimension||depth>kMaxDimension||
       !std::isfinite(cell_size)||cell_size<=0||!std::isfinite(initial_height))return false;
    width_=width;depth_=depth;cell_size_=cell_size;
    heights_.assign(width_*depth_,initial_height);materials_.assign(width_*depth_,"Grass");return true;
}
bool TerrainGrid::valid()const{return width_>=2&&depth_>=2&&width_<=kMaxDimension&&depth_<=kMaxDimension&&
    std::isfinite(cell_size_)&&cell_size_>0&&heights_.size()==width_*depth_&&materials_.size()==width_*depth_;}
std::size_t TerrainGrid::index(std::size_t x,std::size_t z)const{return z*width_+x;}
float TerrainGrid::height(std::size_t x,std::size_t z)const{return valid()&&x<width_&&z<depth_?heights_[index(x,z)]:0.0f;}
const std::string& TerrainGrid::material(std::size_t x,std::size_t z)const{static const std::string fallback="Grass";return valid()&&x<width_&&z<depth_?materials_[index(x,z)]:fallback;}
bool TerrainGrid::sculpt(float cx,float cz,float radius,float strength,const std::string& mode,float flatten_height){
    if(!valid()||!std::isfinite(cx)||!std::isfinite(cz)||!std::isfinite(radius)||radius<=0||!std::isfinite(strength))return false;
    if(mode!="raise"&&mode!="lower"&&mode!="flatten"&&mode!="smooth")return false;
    const auto previous=heights_;const float halfX=(float(width_)-1)*cell_size_*0.5f,halfZ=(float(depth_)-1)*cell_size_*0.5f;
    bool changed=false;
    for(std::size_t z=0;z<depth_;++z)for(std::size_t x=0;x<width_;++x){
        const float wx=float(x)*cell_size_-halfX,wz=float(z)*cell_size_-halfZ;
        const float dx=wx-cx,dz=wz-cz,dist=std::sqrt(dx*dx+dz*dz);if(dist>radius)continue;
        const float falloff=1.0f-dist/radius;const std::size_t i=index(x,z);float next=previous[i];
        if(mode=="raise")next+=std::fabs(strength)*falloff;
        else if(mode=="lower")next-=std::fabs(strength)*falloff;
        else if(mode=="flatten")next+=(flatten_height-next)*std::clamp(std::fabs(strength)*falloff,0.0f,1.0f);
        else {float sum=0;int count=0;for(int oz=-1;oz<=1;++oz)for(int ox=-1;ox<=1;++ox){const int nx=int(x)+ox,nz=int(z)+oz;if(nx>=0&&nz>=0&&nx<int(width_)&&nz<int(depth_)){sum+=previous[index(std::size_t(nx),std::size_t(nz))];++count;}}if(count>0)next+=(sum/float(count)-next)*std::clamp(std::fabs(strength)*falloff,0.0f,1.0f);}
        next=std::clamp(next,-10000.0f,10000.0f);if(next!=previous[i]){heights_[i]=next;changed=true;}
    }
    return changed;
}
bool TerrainGrid::paint(float cx,float cz,float radius,const std::string& material_name){
    if(!valid()||!std::isfinite(cx)||!std::isfinite(cz)||!std::isfinite(radius)||radius<=0||material_name.empty()||material_name.size()>48)return false;
    const float halfX=(float(width_)-1)*cell_size_*0.5f,halfZ=(float(depth_)-1)*cell_size_*0.5f;bool changed=false;
    for(std::size_t z=0;z<depth_;++z)for(std::size_t x=0;x<width_;++x){const float dx=float(x)*cell_size_-halfX-cx,dz=float(z)*cell_size_-halfZ-cz;if(dx*dx+dz*dz>radius*radius)continue;auto& m=materials_[index(x,z)];if(m!=material_name){m=material_name;changed=true;}}
    return changed;
}
std::string TerrainGrid::encode_heights()const{if(!valid())return {};std::ostringstream o;o.precision(7);for(std::size_t i=0;i<heights_.size();++i){if(i)o<<',';o<<heights_[i];}return o.str();}
std::string TerrainGrid::encode_materials()const{if(!valid())return {};std::ostringstream o;for(std::size_t i=0;i<materials_.size();++i){if(i)o<<',';for(char c:materials_[i]){if(c==','||c=='\\')o<<'\\';o<<c;}}return o.str();}
bool TerrainGrid::decode(const std::string& heights,const std::string& materials,std::string& error){
    if(width_<2||depth_<2){error="terrain dimensions must be created before decoding";return false;}
    std::vector<float> parsed;if(!parse_float_list(heights,width_*depth_,parsed)){error="terrain height data does not match the grid dimensions";return false;}
    std::vector<std::string> mats;std::string token;bool escaped=false;
    for(char c:materials){if(escaped){token+=c;escaped=false;}else if(c=='\\')escaped=true;else if(c==','){mats.push_back(token);token.clear();}else token+=c;}
    if(escaped){error="invalid escaped terrain material data";return false;}mats.push_back(token);
    if(mats.size()!=width_*depth_){error="terrain material data does not match the grid dimensions";return false;}
    for(auto& m:mats)if(m.empty()||m.size()>48){error="terrain contains an invalid material name";return false;}
    heights_=std::move(parsed);materials_=std::move(mats);return true;
}
void TerrainGrid::apply_to(Instance& terrain)const{if(!valid())return;terrain.class_name="Terrain";terrain.properties["terrain_width"]=std::to_string(width_);terrain.properties["terrain_depth"]=std::to_string(depth_);terrain.properties["terrain_cell_size"]=std::to_string(cell_size_);terrain.properties["terrain_heights"]=encode_heights();terrain.properties["terrain_materials"]=encode_materials();terrain.properties["size"]=std::to_string((width_-1)*cell_size_)+",1,"+std::to_string((depth_-1)*cell_size_);terrain.properties_json.clear();}
bool TerrainGrid::from_instance(const Instance& terrain,TerrainGrid& out,std::string& error){
    auto get=[&](const char* key)->std::string{const auto it=terrain.properties.find(key);return it==terrain.properties.end()?std::string{}:it->second;};
    char* end=nullptr;
    const std::string widthText=get("terrain_width");
    const auto w=std::strtoul(widthText.c_str(),&end,10);if(widthText.empty()||!end||*end!='\0'||w<2||w>kMaxDimension){error="terrain width is missing or invalid";return false;}
    const std::string depthText=get("terrain_depth");
    const auto d=std::strtoul(depthText.c_str(),&end,10);if(depthText.empty()||!end||*end!='\0'||d<2||d>kMaxDimension){error="terrain depth is missing or invalid";return false;}
    const std::string cellText=get("terrain_cell_size");
    const float cell=std::strtof(cellText.c_str(),&end);if(cellText.empty()||!end||*end!='\0'||!std::isfinite(cell)||cell<=0){error="terrain cell size is missing or invalid";return false;}
    if(!out.create(w,d,cell)){error="could not create terrain grid";return false;}
    return out.decode(get("terrain_heights"),get("terrain_materials"),error);
}

} // namespace altoria::engine

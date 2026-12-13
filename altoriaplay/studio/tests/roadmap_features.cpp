#include "engine/editor_features.hpp"
#include "engine/mesh.hpp"
#include "engine/character.hpp"
#include "platform/project_branches.hpp"
#include "platform/asset_versions.hpp"
#include "core/datamodel/datamodel.hpp"
#include "server/dedicated_server.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace fs=std::filesystem;
namespace {
int failures=0;
void check(bool value,const char* message){if(!value){std::cerr<<"FAIL: "<<message<<'\n';++failures;}}
}
int main(){
    using namespace altoria;
    using namespace altoria::engine;

    ATDocument doc=make_default_document();
    Instance part;part.id=generate_instance_id();part.class_name="Part";part.name="PickBox";part.properties["size"]="2,2,2";part.transform[12]=0;part.transform[13]=0;part.transform[14]=0;
    std::string error;check(add_instance(doc,part,find_service(doc,"Workspace")->id,error),"add test part");
    Ray ray{{0,0,-10},{0,0,1}};float distance=0;
    check(ray_intersect_instance(ray,doc.instances.back(),distance)&&std::fabs(distance-9.0f)<1e-4f,"ray intersects oriented part bounds");
    auto hits=ray_pick(ray,doc);check(!hits.empty()&&hits.front().instance_id==part.id,"ray picker returns nearest hit");

    SelectionSet selection;selection.set(part.id);Instance second=part;second.id=generate_instance_id();second.name="Second";second.transform[12]=3.0f;doc.instances.push_back(second);selection.add(second.id);
    SnapSettings snap;snap.enabled=true;snap.move=0.5f;
    check(transform_selection(doc,selection,{0.26f,0,0},0.0f,1.0f,snap),"multi selection transform applied");
    check(std::fabs(find_instance(doc,part.id)->transform[12]-0.5f)<1e-4f,"snapped transform uses 0.5 grid");
    selection.prune(doc);check(selection.ids().size()==2,"selection pruning keeps valid ids");

    TerrainGrid terrain;check(terrain.create(9,9,4.0f),"terrain grid created");
    check(terrain.sculpt(0,0,8,2,"raise"),"terrain raise brush edits samples");
    check(terrain.height(4,4)>terrain.height(0,0),"terrain brush falloff applied");
    check(terrain.paint(0,0,8,"Rock"),"terrain paint brush applies material");
    Instance terrainInstance;terrain.apply_to(terrainInstance);TerrainGrid roundtrip;
    check(TerrainGrid::from_instance(terrainInstance,roundtrip,error),"terrain serializes to DataModel properties");
    check(roundtrip.material(4,4)=="Rock","terrain material roundtrip");

    MeshData mesh;
    const std::string obj="v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nf 1 2 3 4\n";
    check(parse_obj(obj,mesh,error),"OBJ quad triangulates");
    check(mesh.vertices.size()==6&&mesh.indices.size()==6,"OBJ triangulation emits two triangles");
    std::vector<JointInfluence> influences(mesh.vertices.size());std::vector<SkinMatrix> palette(1);palette[0].values={1,0,0,0,0,1,0,0,0,0,1,0,2,3,4,1};std::vector<MeshVertex> skinned;
    check(skin_vertices(mesh.vertices,influences,palette,skinned,error),"CPU skinning accepts normalized 1-joint influence");
    check(std::fabs(skinned[0].position[0]-mesh.vertices[0].position[0]-2.0f)<1e-5f,"skin matrix transforms vertices");

    CharacterController character;character.configure(16,50,100);character.respawn(0,0,0);character.step(1.0f/60.0f,{1,0,false},0);
    check(character.motion().state==HumanoidState::Running&&character.motion().x>0,"character controller moves and updates state");
    character.take_damage(200);check(!character.alive()&&character.motion().state==HumanoidState::Dead,"humanoid death state");
    character.respawn(4,2,1);check(character.alive()&&std::fabs(character.motion().x-4)<1e-5f,"humanoid respawns with full health");
    check(default_r15_joints().size()==15,"R15 rig defines fifteen Motor6D joints");

    AnimationTrack track;std::vector<AnimationKeyframe> frames(2);frames[0].time=0;frames[1].time=1;frames[1].translation[0]=10;
    check(track.set_keyframes(frames,error),"animation accepts ordered finite keyframes");check(std::fabs(track.sample(0.5f,false).translation[0]-5.0f)<1e-5f,"animation samples linearly");

    const fs::path temp=fs::temp_directory_path()/"altoria-roadmap-test";std::error_code ec;fs::remove_all(temp,ec);fs::create_directories(temp,ec);
    const fs::path serverPlace = temp / "server-place.atpf";
    check(write_atpf(serverPlace.string(), doc, error), "server test place writes as ATPF");
    server::DedicatedServer dedicated;
    check(dedicated.load_place(serverPlace.string(), error), "dedicated server loads a valid ATPF place");
    server::DedicatedServerConfig invalidServerConfig;
    invalidServerConfig.tick_rate = 0.0f;
    check(!dedicated.start(invalidServerConfig, error), "dedicated server rejects invalid tick rates before binding a port");

    const fs::path project=temp/"branching.atpf";altoria::platform::ProjectBranchStore branches(project.string());
    check(branches.create("main",doc,error),"branch store creates main branch");
    doc.name="Committed branch";check(branches.commit("main",doc,error),"branch store commits immutable snapshot");
    ATDocument checked;check(branches.checkout("main",checked,error)&&checked.name=="Committed branch","branch checkout restores current version");
    auto branchList=branches.list(error);check(branchList.size()==1&&branchList[0].snapshots>=2,"branch list reports snapshots");
    check(!branches.create("../escape",doc,error),"branch names reject traversal");

    const fs::path assetFile = temp / "model.atml";
    { std::ofstream out(assetFile, std::ios::binary); out << "previous-asset-version"; }
    platform::AssetVersionStore assetVersions((temp / "asset-versions").string());
    std::string storedVersion;
    check(assetVersions.snapshot(42, assetFile.string(), storedVersion, error), "asset version snapshot is created");
    { std::ofstream out(assetFile, std::ios::binary | std::ios::trunc); out << "replacement"; }
    const auto savedVersions = assetVersions.list(42, error);
    check(savedVersions.size() == 1, "asset version list reports saved snapshot");
    const fs::path restoredAsset = temp / "restored.atml";
    check(assetVersions.restore(42, storedVersion, restoredAsset.string(), error), "asset version restores to a destination");
    std::ifstream restoredInput(restoredAsset, std::ios::binary);
    const std::string restoredBytes((std::istreambuf_iterator<char>(restoredInput)), {});
    check(restoredBytes == "previous-asset-version", "asset version restore preserves original bytes");
    check(!assetVersions.restore(42, (temp / "outside.bin").string(), restoredAsset.string(), error),
          "asset version restore rejects paths outside its version directory");
    fs::remove_all(temp,ec);

    if(failures){std::cerr<<failures<<" roadmap test(s) failed\n";return 1;}
    std::cout<<"Roadmap feature tests passed\n";return 0;
}

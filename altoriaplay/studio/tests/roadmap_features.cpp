#include "engine/editor_features.hpp"
#include "engine/mesh.hpp"
#include "engine/character.hpp"
#include "platform/project_branches.hpp"
#include "platform/asset_versions.hpp"
#include "platform/project_recovery.hpp"
#include "core/datamodel/datamodel.hpp"
#include "server/dedicated_server.hpp"

#include <cmath>
#include <algorithm>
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
    ATDocument hierarchy = make_default_document();
    const std::string workspaceId = find_service(hierarchy, "Workspace")->id;
    Instance parent; parent.id=generate_instance_id(); parent.class_name="Model"; parent.name="Parent";
    check(add_instance(hierarchy,parent,workspaceId,error),"add hierarchy parent");
    Instance childA; childA.id=generate_instance_id(); childA.class_name="Part"; childA.name="A"; childA.parent_id=parent.id; childA.properties["size"]="2,2,2"; childA.transform[12]=-2;
    Instance childB=childA; childB.id=generate_instance_id(); childB.name="B"; childB.parent_id=workspaceId; childB.transform[12]=2;
    hierarchy.instances.push_back(childA); hierarchy.instances.push_back(childB);
    SelectionSet hierarchySelection; hierarchySelection.add(parent.id); hierarchySelection.add(childB.id);
    SelectionSet duplicates;
    check(duplicate_selection(hierarchy,hierarchySelection,{3,0,0},duplicates,error),"hierarchy-aware duplicate copies selected roots and descendants");
    check(duplicates.ids().size()==2,"duplicate selects cloned root models");
    const Instance* clonedParent=find_instance(hierarchy,duplicates.ids()[0]);
    check(clonedParent&&clonedParent->class_name=="Model","duplicate preserves hierarchy root type");
    check(clonedParent&&std::any_of(hierarchy.instances.begin(),hierarchy.instances.end(),[&](const Instance& i){return i.parent_id==clonedParent->id;}),"duplicate remaps descendant parent ids");
    SelectionSet groupSelection; groupSelection.add(childA.id); groupSelection.add(childB.id);
    std::string groupId;
    check(group_selection(hierarchy,groupSelection,"Grouped",groupId,error),"group selection creates a Model");
    check(find_instance(hierarchy,childA.id)->parent_id==groupId&&find_instance(hierarchy,childB.id)->parent_id==groupId,"group preserves world-space instances under Model");
    SelectionSet grouped; grouped.add(groupId); SelectionSet ungrouped;
    check(ungroup_selection(hierarchy,grouped,ungrouped,error),"ungroup selected Model");
    check(!find_instance(hierarchy,groupId)&&ungrouped.ids().size()==2,"ungroup restores original children");
    SelectionSet alignSelection; alignSelection.add(childA.id); alignSelection.add(childB.id);
    check(align_selection(hierarchy,alignSelection,'y',AlignmentMode::Center,error),"align selection centers on Y axis");
    check(std::fabs(find_instance(hierarchy,childA.id)->transform[13]-find_instance(hierarchy,childB.id)->transform[13])<1e-5f,"aligned instances share center coordinate");
    check(set_selection_pivot(hierarchy,alignSelection,{0,5,0},error),"set custom selection pivot");
    check(find_instance(hierarchy,childA.id)->properties.count("custom_pivot")!=0,"custom pivot is serialized as a property");
    check(reset_selection_pivot(hierarchy,alignSelection),"reset custom selection pivot");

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
    MeshData stlMesh;
    const std::string stl = "solid test\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 1 0 0\nvertex 0 1 0\nendloop\nendfacet\nendsolid test\n";
    check(parse_stl(stl, stlMesh, error), "ASCII STL parses");
    check(stlMesh.vertices.size()==3 && stlMesh.indices.size()==3, "ASCII STL emits one triangle");
    MeshData plyMesh;
    const std::string ply = "ply\nformat ascii 1.0\nelement vertex 4\nproperty float x\nproperty float y\nproperty float z\nelement face 1\nproperty list uchar int vertex_indices\nend_header\n0 0 0\n1 0 0\n1 1 0\n0 1 0\n4 0 1 2 3\n";
    check(parse_ply_ascii(ply, plyMesh, error), "ASCII PLY parses");
    check(plyMesh.vertices.size()==6 && plyMesh.indices.size()==6, "ASCII PLY quad triangulates");
    check(!parse_ply_ascii("ply\nformat binary_little_endian 1.0\nend_header\n", plyMesh, error), "binary PLY is explicitly rejected");
    MeshData glbSource;
    glbSource.vertices.resize(3);
    glbSource.vertices[0].position[0]=0.0f; glbSource.vertices[0].position[1]=0.0f; glbSource.vertices[0].position[2]=0.0f;
    glbSource.vertices[1].position[0]=1.0f; glbSource.vertices[1].position[1]=0.0f; glbSource.vertices[1].position[2]=0.0f;
    glbSource.vertices[2].position[0]=0.0f; glbSource.vertices[2].position[1]=1.0f; glbSource.vertices[2].position[2]=0.0f;
    for (auto& vertex : glbSource.vertices) { vertex.normal[2]=1.0f; }
    glbSource.vertices[1].uv[0]=1.0f; glbSource.vertices[2].uv[1]=1.0f;
    glbSource.indices={0,1,2};
    MeshMaterial glbMaterial; glbMaterial.name="Blue"; glbMaterial.base_color[0]=0.2f; glbMaterial.base_color[1]=0.4f; glbMaterial.base_color[2]=0.8f; glbMaterial.metallic=0.25f; glbMaterial.roughness=0.6f;
    glbSource.materials.push_back(glbMaterial); glbSource.primitives.push_back({0,3,0});
    std::string glbBytes;
    check(encode_glb(glbSource,glbBytes,error,"Roadmap GLB"),"GLB 2.0 export encodes a mesh and PBR material");
    check(is_glb(glbBytes),"GLB writer emits a version 2 binary container");
    MeshData glbRoundtrip;
    check(parse_glb(glbBytes,glbRoundtrip,error),"GLB parser reads its exported binary mesh");
    check(glbRoundtrip.vertices.size()==3 && glbRoundtrip.indices.size()==3,"GLB roundtrip preserves triangle geometry");
    check(glbRoundtrip.primitives.size()==1 && glbRoundtrip.materials.size()==1,"GLB roundtrip preserves primitive/material grouping");
    check(std::fabs(glbRoundtrip.materials[0].base_color[2]-0.8f)<1e-5f && std::fabs(glbRoundtrip.materials[0].metallic-0.25f)<1e-5f,"GLB roundtrip preserves PBR material factors");
    std::string invalidGlb=glbBytes; invalidGlb[0]='X';
    check(!parse_glb(invalidGlb,glbRoundtrip,error),"GLB parser rejects invalid container magic");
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
    server::DedicatedServerConfig unsafePublicBind;
    unsafePublicBind.bind_address = "0.0.0.0";
    check(!dedicated.start(unsafePublicBind, error) && error.find("authentication token") != std::string::npos,
          "dedicated server refuses a public bind without a strong authentication token");
    server::DedicatedServerConfig weakTokenBind;
    weakTokenBind.bind_address = "0.0.0.0";
    weakTokenBind.authentication_token = "short-token";
    check(!dedicated.start(weakTokenBind, error) && error.find("authentication token") != std::string::npos,
          "dedicated server refuses public binds with a weak authentication token");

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

    platform::ProjectRecoveryStore recovery((temp / "recovery").string());
    ATDocument recoveryDoc = make_default_document("Crash recovery place");
    std::string recoveryPath;
    check(recovery.save("studio-session", recoveryDoc, recoveryPath, error), "project recovery snapshot saves atomically");
    check(recovery.exists("studio-session"), "project recovery snapshot is discoverable");
    ATDocument recoveredDoc;
    std::string loadedRecoveryPath;
    check(recovery.load("studio-session", recoveredDoc, loadedRecoveryPath, error), "project recovery snapshot loads");
    check(recoveredDoc.name == "Crash recovery place", "project recovery preserves document contents");
    recoveryDoc.name = "Updated recovery place";
    check(recovery.save("studio-session", recoveryDoc, recoveryPath, error), "project recovery replaces prior snapshot atomically");
    check(recovery.load("studio-session", recoveredDoc, loadedRecoveryPath, error) && recoveredDoc.name == "Updated recovery place",
          "project recovery returns latest snapshot");
    check(recovery.clear("studio-session", error) && !recovery.exists("studio-session"), "project recovery clears after successful save");
    fs::remove_all(temp,ec);

    if(failures){std::cerr<<failures<<" roadmap test(s) failed\n";return 1;}
    std::cout<<"Roadmap feature tests passed\n";return 0;
}

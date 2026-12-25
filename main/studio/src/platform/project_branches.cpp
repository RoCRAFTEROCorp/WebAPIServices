#include "platform/project_branches.hpp"

#include <chrono>
#include <filesystem>
#include <iomanip>
#include <utility>
#include <sstream>

namespace altoria::platform {
namespace fs=std::filesystem;
namespace {
std::string stamp(){const auto now=std::chrono::system_clock::now().time_since_epoch();return std::to_string(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());}
std::string timestamp_file(){return stamp()+".atpf";}
}
ProjectBranchStore::ProjectBranchStore(std::string project_path):project_path_(std::move(project_path)){}
std::string ProjectBranchStore::root_dir()const{const fs::path path(project_path_);return (path.parent_path()/".altoria_branches"/path.stem()).string();}
std::string ProjectBranchStore::branch_dir(const std::string& name)const{return (fs::path(root_dir())/name).string();}
bool ProjectBranchStore::valid_name(const std::string& name){if(name.empty()||name.size()>48||name=="."||name=="..")return false;for(unsigned char c:name)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'))return false;return true;}
bool ProjectBranchStore::create(const std::string& name,const ATDocument& initial,std::string& error){
    if(!valid_name(name)){error="branch name must use 1-48 letters, digits, dot, dash or underscore";return false;}
    std::error_code ec;const fs::path dir=branch_dir(name);if(fs::exists(dir,ec)){error="branch already exists";return false;}if(!fs::create_directories(dir/"snapshots",ec)||ec){error="could not create branch directory: "+ec.message();return false;}
    if(!write_atpf((dir/"working.atpf").string(),initial,error)){fs::remove_all(dir,ec);return false;}
    if(!write_atpf((dir/"snapshots"/timestamp_file()).string(),initial,error)){fs::remove_all(dir,ec);return false;}return true;
}
bool ProjectBranchStore::commit(const std::string& name,const ATDocument& document,std::string& error){
    if(!valid_name(name)){error="invalid branch name";return false;}const fs::path dir=branch_dir(name);std::error_code ec;if(!fs::is_directory(dir,ec)){error="branch does not exist";return false;}
    const fs::path working=dir/"working.atpf";const fs::path pending=dir/"working.pending.atpf";
    const fs::path backup=dir/"working.backup.atpf";
    const fs::path snapshot=dir/"snapshots"/timestamp_file();
    if(!write_atpf(snapshot.string(),document,error))return false;
    if(!write_atpf(pending.string(),document,error))return false;
    fs::remove(backup,ec);ec.clear();
    if(fs::exists(working,ec)){ec.clear();fs::rename(working,backup,ec);if(ec){fs::remove(pending);error="could not stage current branch file: "+ec.message();return false;}}
    ec.clear();fs::rename(pending,working,ec);
    if(ec){std::error_code rollback;if(fs::exists(backup,rollback))fs::rename(backup,working,rollback);fs::remove(pending);error="could not update branch working file: "+ec.message();return false;}
    fs::remove(backup,ec);return true;
}
bool ProjectBranchStore::checkout(const std::string& name,ATDocument& document,std::string& error)const{if(!valid_name(name)){error="invalid branch name";return false;}return read_atpf((fs::path(branch_dir(name))/"working.atpf").string(),document,error);}
std::vector<BranchInfo> ProjectBranchStore::list(std::string& error)const{
    std::vector<BranchInfo> branches;std::error_code ec;const fs::path root(root_dir());if(!fs::exists(root,ec))return branches;
    for(fs::directory_iterator it(root,ec),end;!ec&&it!=end;it.increment(ec)){if(!it->is_directory())continue;BranchInfo item;item.name=it->path().filename().string();const auto working=it->path()/"working.atpf";if(fs::exists(working,ec)){const auto time=fs::last_write_time(working,ec).time_since_epoch();item.updated_at=std::to_string(std::chrono::duration_cast<std::chrono::seconds>(time).count());}const auto snapshots=it->path()/"snapshots";for(fs::directory_iterator si(snapshots,ec),se;!ec&&si!=se;si.increment(ec))if(si->is_regular_file())++item.snapshots;if(ec)break;branches.push_back(std::move(item));}
    if(ec) error="could not enumerate branches: "+ec.message();
    return branches;
}
bool ProjectBranchStore::remove(const std::string& name,std::string& error){if(!valid_name(name)){error="invalid branch name";return false;}std::error_code ec;const auto removed=fs::remove_all(branch_dir(name),ec);if(ec){error="could not remove branch: "+ec.message();return false;}if(!removed){error="branch does not exist";return false;}return true;}

} // namespace altoria::platform

#pragma once

#include "formats/atpf.hpp"

#include <string>
#include <vector>

namespace altoria::platform {

struct BranchInfo {
    std::string name;
    std::string updated_at;
    std::size_t snapshots = 0;
};

// Local, content-preserving project branches. Each branch has a working ATPF
// file and timestamped immutable snapshots; source projects are never modified
// by branch operations.
class ProjectBranchStore {
public:
    explicit ProjectBranchStore(std::string project_path);
    bool create(const std::string& name,const ATDocument& initial,std::string& error);
    bool commit(const std::string& name,const ATDocument& document,std::string& error);
    bool checkout(const std::string& name,ATDocument& document,std::string& error) const;
    std::vector<BranchInfo> list(std::string& error) const;
    bool remove(const std::string& name,std::string& error);
    static bool valid_name(const std::string& name);
private:
    std::string branch_dir(const std::string& name) const;
    std::string root_dir() const;
    std::string project_path_;
};

} // namespace altoria::platform

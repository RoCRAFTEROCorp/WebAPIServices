#pragma once

#include "formats/atpf.hpp"

#include <string>

namespace altoria::platform {

// Atomic local recovery snapshot for the active Studio document. Recovery files
// are intentionally separate from project versions and never overwrite source files.
class ProjectRecoveryStore {
public:
    explicit ProjectRecoveryStore(std::string directory);
    bool save(const std::string& session_key, const ATDocument& document,
              std::string& stored_path, std::string& error) const;
    bool load(const std::string& session_key, ATDocument& document,
              std::string& stored_path, std::string& error) const;
    bool exists(const std::string& session_key) const;
    bool clear(const std::string& session_key, std::string& error) const;
private:
    std::string path_for(const std::string& session_key) const;
    std::string directory_;
};

} // namespace altoria::platform

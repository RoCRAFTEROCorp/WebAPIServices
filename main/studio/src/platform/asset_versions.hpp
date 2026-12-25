#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace altoria::platform {

struct AssetVersionInfo {
    std::string file_name;
    std::string stored_path;
    std::uintmax_t size_bytes = 0;
    std::string modified_utc;
};

// Local safety net for downloaded development assets. The platform API in this
// repository does not expose immutable asset-version endpoints, so snapshots
// are stored per user on disk and are never represented as cloud versions.
class AssetVersionStore {
public:
    explicit AssetVersionStore(std::string root_directory);

    bool snapshot(std::int64_t asset_id, const std::string& source_file,
                  std::string& stored_path, std::string& error) const;
    std::vector<AssetVersionInfo> list(std::int64_t asset_id, std::string& error) const;
    bool restore(std::int64_t asset_id, const std::string& stored_file,
                 const std::string& destination_file, std::string& error) const;

private:
    std::string asset_directory(std::int64_t asset_id) const;
    std::string root_directory_;
};

} // namespace altoria::platform

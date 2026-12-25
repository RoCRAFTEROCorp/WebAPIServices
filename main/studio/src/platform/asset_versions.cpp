#include "platform/asset_versions.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <utility>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <system_error>

namespace altoria::platform {
namespace fs = std::filesystem;

namespace {
std::string timestamp_utc() {
    const auto now = std::chrono::system_clock::now();
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch());
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &time);
#else
    gmtime_r(&time, &utc);
#endif
    const auto fraction = static_cast<int>((millis.count() % 1000 + 1000) % 1000);
    std::ostringstream out;
    out << std::put_time(&utc, "%Y%m%dT%H%M%S") << std::setw(3) << std::setfill('0') << fraction << 'Z';
    return out.str();
}

bool copy_via_temporary(const fs::path& source, const fs::path& destination, std::string& error) {
    std::error_code ec;
    if (!destination.parent_path().empty())
        fs::create_directories(destination.parent_path(), ec);
    if (ec) { error = "could not create destination directory: " + ec.message(); return false; }
    fs::path temporary = destination;
    temporary += ".altoria-tmp";
    fs::path backup = destination;
    backup += ".altoria-backup";
    fs::copy_file(source, temporary, fs::copy_options::overwrite_existing, ec);
    if (ec) { error = "could not stage file copy: " + ec.message(); return false; }

    const bool hadDestination = fs::exists(destination, ec);
    if (ec) {
        std::error_code cleanup; fs::remove(temporary, cleanup);
        error = "could not inspect destination file: " + ec.message(); return false;
    }
    if (hadDestination) {
        if (fs::exists(backup, ec) && !ec) fs::remove(backup, ec);
        if (ec) {
            std::error_code cleanup; fs::remove(temporary, cleanup);
            error = "could not clear stale destination backup: " + ec.message(); return false;
        }
        fs::rename(destination, backup, ec);
        if (ec) {
            std::error_code cleanup; fs::remove(temporary, cleanup);
            error = "could not stage previous destination: " + ec.message(); return false;
        }
    }
    fs::rename(temporary, destination, ec);
    if (ec) {
        const std::string commitError = ec.message();
        if (hadDestination) {
            std::error_code rollback; fs::rename(backup, destination, rollback);
            if (rollback) error = "commit failed (" + commitError + ") and destination rollback failed (" + rollback.message() + ")";
            else error = "could not commit file copy: " + commitError;
        } else error = "could not commit file copy: " + commitError;
        std::error_code cleanup; fs::remove(temporary, cleanup);
        return false;
    }
    if (hadDestination) {
        std::error_code cleanup; fs::remove(backup, cleanup);
    }
    return true;
}
} // namespace

AssetVersionStore::AssetVersionStore(std::string root_directory)
    : root_directory_(std::move(root_directory)) {}

std::string AssetVersionStore::asset_directory(std::int64_t asset_id) const {
    return (fs::path(root_directory_) / std::to_string(asset_id)).string();
}

bool AssetVersionStore::snapshot(std::int64_t asset_id, const std::string& source_file,
                                 std::string& stored_path, std::string& error) const {
    if (asset_id <= 0) { error = "asset ID must be positive"; return false; }
    const fs::path source(source_file);
    std::error_code ec;
    if (!fs::is_regular_file(source, ec) || ec) {
        error = "source asset file does not exist or is not a regular file";
        return false;
    }
    const fs::path directory(asset_directory(asset_id));
    fs::create_directories(directory, ec);
    if (ec) { error = "could not create asset version directory: " + ec.message(); return false; }

    const std::string baseName = source.filename().string();
    const std::string stamp = timestamp_utc();
    fs::path destination = directory / (stamp + "_" + baseName);
    for (unsigned int suffix = 1; fs::exists(destination, ec) && !ec; ++suffix)
        destination = directory / (stamp + "_" + std::to_string(suffix) + "_" + baseName);
    if (ec) { error = "could not inspect asset version directory: " + ec.message(); return false; }
    if (!copy_via_temporary(source, destination, error)) return false;
    stored_path = destination.string();
    error.clear();
    return true;
}

std::vector<AssetVersionInfo> AssetVersionStore::list(std::int64_t asset_id, std::string& error) const {
    std::vector<AssetVersionInfo> versions;
    if (asset_id <= 0) { error = "asset ID must be positive"; return versions; }
    const fs::path directory(asset_directory(asset_id));
    std::error_code ec;
    if (!fs::exists(directory, ec)) { error.clear(); return versions; }
    if (ec) { error = "could not inspect asset version directory: " + ec.message(); return versions; }
    for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || ec) break;
        if (it->path().extension() == ".altoria-tmp") continue;
        AssetVersionInfo info;
        info.file_name = it->path().filename().string();
        info.stored_path = it->path().string();
        info.size_bytes = it->file_size(ec);
        if (ec) break;
        info.modified_utc = info.file_name.substr(0, std::min<std::size_t>(19, info.file_name.size()));
        versions.push_back(std::move(info));
    }
    if (ec) { error = "could not enumerate asset versions: " + ec.message(); return {}; }
    std::sort(versions.begin(), versions.end(), [](const auto& a, const auto& b) {
        return a.file_name > b.file_name;
    });
    error.clear();
    return versions;
}

bool AssetVersionStore::restore(std::int64_t asset_id, const std::string& stored_file,
                                const std::string& destination_file, std::string& error) const {
    if (asset_id <= 0 || stored_file.empty() || destination_file.empty()) {
        error = "asset ID, version file and destination are required";
        return false;
    }
    const fs::path expectedDirectory = fs::path(asset_directory(asset_id)).lexically_normal();
    const fs::path source(stored_file);
    if (source.filename().empty() || source.parent_path().lexically_normal() != expectedDirectory) {
        error = "selected version is outside the asset's local version directory";
        return false;
    }
    std::error_code ec;
    if (!fs::is_regular_file(source, ec) || ec) {
        error = "selected asset version does not exist";
        return false;
    }
    const fs::path destination(destination_file);
    ec.clear();
    if (fs::exists(destination, ec) && !ec && fs::equivalent(source, destination, ec) && !ec) {
        error = "source version and restore destination are the same file";
        return false;
    }
    if (!copy_via_temporary(source, destination, error)) return false;
    error.clear();
    return true;
}

} // namespace altoria::platform

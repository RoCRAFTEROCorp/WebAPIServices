#include "platform/project_recovery.hpp"

#include <cstdint>
#include <filesystem>
#include <system_error>
#include <utility>

namespace altoria::platform {
namespace fs = std::filesystem;

namespace {
std::uint64_t stable_hash(const std::string& value) {
    std::uint64_t hash = 1469598103934665603ull;
    for (unsigned char c : value) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    return hash;
}
}

ProjectRecoveryStore::ProjectRecoveryStore(std::string directory)
    : directory_(std::move(directory)) {}

std::string ProjectRecoveryStore::path_for(const std::string& session_key) const {
    return (fs::path(directory_) / ("recovery-" + std::to_string(stable_hash(session_key)) + ".atpf")).string();
}

bool ProjectRecoveryStore::save(const std::string& session_key, const ATDocument& document,
                                std::string& stored_path, std::string& error) const {
    if (session_key.empty()) { error = "recovery session key is empty"; return false; }
    const fs::path destination(path_for(session_key));
    const fs::path temporary = destination.string() + ".tmp";
    const fs::path backup = destination.string() + ".bak";
    std::error_code ec;
    fs::create_directories(destination.parent_path(), ec);
    if (ec) { error = "could not create recovery directory: " + ec.message(); return false; }
    if (!write_atpf(temporary.string(), document, error)) return false;

    const bool hadDestination = fs::exists(destination, ec);
    if (ec) { fs::remove(temporary, ec); error = "could not inspect recovery snapshot: " + ec.message(); return false; }
    if (hadDestination) {
        fs::remove(backup, ec);
        ec.clear();
        fs::rename(destination, backup, ec);
        if (ec) { fs::remove(temporary); error = "could not stage previous recovery snapshot: " + ec.message(); return false; }
    }
    fs::rename(temporary, destination, ec);
    if (ec) {
        const std::string commitError = ec.message();
        if (hadDestination) {
            std::error_code rollback;
            fs::rename(backup, destination, rollback);
            if (rollback) error = "recovery commit failed (" + commitError + ") and rollback failed (" + rollback.message() + ")";
            else error = "could not commit recovery snapshot: " + commitError;
        } else error = "could not commit recovery snapshot: " + commitError;
        fs::remove(temporary);
        return false;
    }
    if (hadDestination) fs::remove(backup, ec);
    stored_path = destination.string();
    error.clear();
    return true;
}

bool ProjectRecoveryStore::load(const std::string& session_key, ATDocument& document,
                                std::string& stored_path, std::string& error) const {
    if (session_key.empty()) { error = "recovery session key is empty"; return false; }
    const fs::path source(path_for(session_key));
    std::error_code ec;
    if (!fs::is_regular_file(source, ec) || ec) {
        error = ec ? "could not inspect recovery snapshot: " + ec.message() : "no recovery snapshot exists";
        return false;
    }
    ATDocument recovered;
    if (!read_atpf(source.string(), recovered, error)) return false;
    document = std::move(recovered);
    stored_path = source.string();
    error.clear();
    return true;
}

bool ProjectRecoveryStore::exists(const std::string& session_key) const {
    if (session_key.empty()) return false;
    std::error_code ec;
    return fs::is_regular_file(path_for(session_key), ec) && !ec;
}

bool ProjectRecoveryStore::clear(const std::string& session_key, std::string& error) const {
    if (session_key.empty()) { error = "recovery session key is empty"; return false; }
    std::error_code ec;
    fs::remove(path_for(session_key), ec);
    if (ec) { error = "could not remove recovery snapshot: " + ec.message(); return false; }
    error.clear();
    return true;
}

} // namespace altoria::platform

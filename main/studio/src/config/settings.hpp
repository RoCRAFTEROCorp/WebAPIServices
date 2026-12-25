#pragma once
#include <string>

namespace altoria {
// Reads BaseSettings.xml from the working directory or beside the executable.
// Returns the built-in production URL if no valid setting is found.
std::string load_api_base_url(const char* executable_path);
}

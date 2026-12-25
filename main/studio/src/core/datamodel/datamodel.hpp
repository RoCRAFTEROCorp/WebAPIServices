#pragma once

#include "formats/atpf.hpp"
#include <string>
#include <vector>

namespace altoria {

// Constructs the initial Roblox-inspired service tree used by new places.
ATDocument make_default_document(const std::string& name = "Untitled Place");

Instance* find_instance(ATDocument& document, const std::string& id);
const Instance* find_instance(const ATDocument& document, const std::string& id);
Instance* find_service(ATDocument& document, const std::string& service_name);
std::vector<const Instance*> child_instances(const ATDocument& document, const std::string& parent_id);
bool add_instance(ATDocument& document, Instance instance, const std::string& parent_id, std::string& error);
bool remove_instance_tree(ATDocument& document, const std::string& id);

} // namespace altoria

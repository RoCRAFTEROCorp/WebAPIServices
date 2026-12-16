#include "core/datamodel/datamodel.hpp"

#include <algorithm>
#include <unordered_set>

namespace altoria {
namespace {
Instance make_service(const std::string& class_name, const std::string& name) {
    Instance instance;
    instance.id = generate_instance_id();
    instance.class_name = class_name;
    instance.name = name;
    instance.properties["service"] = "true";
    return instance;
}
}

ATDocument make_default_document(const std::string& name) {
    ATDocument document;
    document.name = name;
    document.description = "Created with AltoriaPlay Studio";
    document.instances.push_back(make_service("Workspace", "Workspace"));
    document.instances.push_back(make_service("Players", "Players"));
    document.instances.push_back(make_service("Lighting", "Lighting"));
    document.instances.push_back(make_service("ReplicatedStorage", "ReplicatedStorage"));
    document.instances.push_back(make_service("ServerScriptService", "ServerScriptService"));
    document.instances.push_back(make_service("StarterGui", "StarterGui"));
    document.instances.push_back(make_service("SoundService", "SoundService"));
    document.instances.push_back(make_service("ServerStorage", "ServerStorage"));
    document.instances.push_back(make_service("StarterPlayer", "StarterPlayer"));
    Instance runService = make_service("RunService", "RunService");
    const std::string runServiceId = runService.id;
    document.instances.push_back(std::move(runService));
    for (const char* signalName : {"Heartbeat", "Stepped", "RenderStepped"}) {
        Instance signal;
        signal.id = generate_instance_id();
        signal.parent_id = runServiceId;
        signal.class_name = "BindableEvent";
        signal.name = signalName;
        signal.properties["engine_signal"] = "true";
        document.instances.push_back(std::move(signal));
    }
    return document;
}

Instance* find_instance(ATDocument& document, const std::string& id) {
    const auto it = std::find_if(document.instances.begin(), document.instances.end(),
                                 [&](const Instance& instance) { return instance.id == id; });
    return it == document.instances.end() ? nullptr : &*it;
}

const Instance* find_instance(const ATDocument& document, const std::string& id) {
    const auto it = std::find_if(document.instances.begin(), document.instances.end(),
                                 [&](const Instance& instance) { return instance.id == id; });
    return it == document.instances.end() ? nullptr : &*it;
}

Instance* find_service(ATDocument& document, const std::string& service_name) {
    const auto it = std::find_if(document.instances.begin(), document.instances.end(),
        [&](const Instance& instance) {
            return instance.parent_id.empty() && instance.class_name == service_name;
        });
    return it == document.instances.end() ? nullptr : &*it;
}

std::vector<const Instance*> child_instances(const ATDocument& document, const std::string& parent_id) {
    std::vector<const Instance*> result;
    for (const auto& instance : document.instances) {
        if (instance.parent_id == parent_id) result.push_back(&instance);
    }
    return result;
}

bool add_instance(ATDocument& document, Instance instance, const std::string& parent_id, std::string& error) {
    if (instance.class_name.empty() || instance.name.empty()) {
        error = "Instance class and name are required.";
        return false;
    }
    if (document.instances.size() >= 100000) {
        error = "The DataModel instance limit (100000) has been reached.";
        return false;
    }
    if (!parent_id.empty() && !find_instance(document, parent_id)) {
        error = "The selected parent no longer exists.";
        return false;
    }
    if (instance.id.empty()) instance.id = generate_instance_id();
    if (find_instance(document, instance.id)) {
        error = "Instance identifier is not unique.";
        return false;
    }
    instance.parent_id = parent_id;
    instance.properties_json.clear();
    document.instances.push_back(std::move(instance));
    return true;
}

bool remove_instance_tree(ATDocument& document, const std::string& id) {
    if (!find_instance(document, id)) return false;
    std::unordered_set<std::string> remove_ids{id};
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& instance : document.instances) {
            if (!instance.parent_id.empty() && remove_ids.count(instance.parent_id) &&
                !remove_ids.count(instance.id)) {
                remove_ids.insert(instance.id);
                changed = true;
            }
        }
    }
    document.instances.erase(std::remove_if(document.instances.begin(), document.instances.end(),
        [&](const Instance& instance) { return remove_ids.count(instance.id) != 0; }), document.instances.end());
    return true;
}

} // namespace altoria

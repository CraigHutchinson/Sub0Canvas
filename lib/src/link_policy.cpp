#include "sub0canvas/link_policy.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace sub0canvas {

namespace {

constexpr std::array kFieldNames{
    std::pair{"title", LinkField::title}, std::pair{"detail", LinkField::detail}, std::pair{"anchors", LinkField::anchors},
    std::pair{"kind", LinkField::kind}, std::pair{"layer", LinkField::layer}, std::pair{"data", LinkField::data},
    std::pair{"state", LinkField::state},
};

LinkRule readRule(simdjson::ondemand::object object)
{
    LinkRule rule;
    const auto layerNames = [](auto value, auto& names) {
        for (auto member : value.get_array()) {
            const auto name = json::toString(member.value());
            if (name.empty() || !names.insert(name).second) throw std::invalid_argument("empty or repeated layer name");
        }
    };
    std::set<std::string> seen;
    for (auto field : object) {
        const auto key = json::keyOf(field);
        if (!seen.emplace(key).second) throw std::invalid_argument("repeated link rule member: " + std::string(key));
        auto value = field.value();
        if (key == "fields") {
            rule.fields.clear();
            for (auto member : value.get_array()) {
                const auto name = json::toString(member.value());
                const auto at = std::ranges::find_if(kFieldNames, [&](const auto& entry) { return entry.first == name; });
                if (at == kFieldNames.end() || std::ranges::find(rule.fields, at->second) != rule.fields.end())
                    throw std::invalid_argument("unknown or repeated field: " + name);
                rule.fields.push_back(at->second);
            }
            std::ranges::sort(rule.fields);
        } else if (key == "sources") layerNames(value.value(), rule.sources);
        else if (key == "targets") layerNames(value.value(), rule.targets);
        else if (key == "requiredIncoming") layerNames(value.value(), rule.requiredIncoming);
        else if (key == "requiredOutgoing") layerNames(value.value(), rule.requiredOutgoing);
        else if (key == "trackStaleness") rule.trackStaleness = value.get_bool().value();
        else if (key == "targetRequired") rule.targetRequired = value.get_bool().value();
        else if (key == "acyclic") rule.acyclic = value.get_bool().value();
        else throw std::invalid_argument("unknown link rule member: " + std::string(key));
    }
    return rule;
}

}  // namespace

const LinkRule& LinkPolicy::rule(std::string_view kind) const
{
    static const LinkRule fallback;
    const auto found = kinds.find(kind);
    return found == kinds.end() ? fallback : found->second;
}

std::string_view linkHealthName(LinkHealth health)
{
    switch (health) {
    case LinkHealth::ok: return "ok";
    case LinkHealth::stale: return "stale";
    case LinkHealth::retired: return "retired";
    case LinkHealth::missing: return "missing";
    case LinkHealth::elsewhere: return "elsewhere";
    case LinkHealth::unversioned: return "unversioned";
    }
    return "unversioned";
}

std::string_view linkIssueName(LinkIssue issue)
{
    switch (issue) {
    case LinkIssue::stale: return "stale";
    case LinkIssue::missing: return "missing";
    case LinkIssue::retired: return "retired";
    case LinkIssue::sourceLayer: return "source-layer";
    case LinkIssue::targetLayer: return "target-layer";
    case LinkIssue::cycle: return "cycle";
    case LinkIssue::requiredIncoming: return "required-incoming";
    case LinkIssue::requiredOutgoing: return "required-outgoing";
    }
    return {};
}

std::expected<LinkPolicy, std::string> parseLinkPolicy(std::string_view text)
{
    LinkPolicy result;
    bool schema = false;
    bool hasKinds = false;
    try {
        json::withObject(text, [&](simdjson::ondemand::object& object) {
            for (auto field : object) {
                const auto key = json::keyOf(field);
                auto value = field.value();
                if (key == "schema" && !schema && json::toString(value) == "link-policy-1") schema = true;
                else if (key == "kinds" && !hasKinds) {
                    hasKinds = true;
                    for (auto entry : value.get_object()) {
                        const std::string kind{json::keyOf(entry)};
                        if (kind.empty() || result.kinds.contains(kind)) throw std::invalid_argument("empty or repeated link kind");
                        result.kinds.emplace(kind, readRule(entry.value().get_object()));
                    }
                } else throw std::invalid_argument("unsupported or repeated link policy member: " + std::string(key));
            }
        });
    } catch (const simdjson::simdjson_error& error) {
        return std::unexpected("invalid link policy JSON: " + std::string(error.what()));
    } catch (const std::invalid_argument& error) {
        return std::unexpected(error.what());
    }
    if (!schema || !hasKinds) return std::unexpected("link-policy-1 requires schema and kinds");
    return result;
}

}  // namespace sub0canvas

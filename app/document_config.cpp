#include "document_config.hpp"

#include "git_source.hpp"

#include <simdjson.h>

namespace sub0canvas::app {

DocumentConfig parseDocumentConfig(std::string_view text)
{
    DocumentConfig config;
    simdjson::dom::parser parser;
    simdjson::dom::object object;
    if (text.find_first_not_of(" \t\r\n") == std::string_view::npos) return config;
    if (parser.parse(text.data(), text.size()).get(object) != simdjson::SUCCESS) {
        config.error = "not a JSON object";
        return config;
    }
    if (std::string_view name; object["document"].get(name) == simdjson::SUCCESS) config.document = name;
    if (simdjson::dom::object snapshot; object["snapshot"].get(snapshot) == simdjson::SUCCESS) {
        if (std::string_view mode; snapshot["contentLanguages"].get(mode) == simdjson::SUCCESS) {
            if (mode != "off" && mode != "extensionless") {
                config.error = "snapshot.contentLanguages is off or extensionless";
                return config;
            }
            config.contentLanguages = mode;
        } else if (snapshot["contentLanguages"].error() != simdjson::NO_SUCH_FIELD) {
            config.error = "snapshot.contentLanguages is off or extensionless";
            return config;
        }
    }
    simdjson::dom::element identity;
    if (object["identity"].get(identity) != simdjson::SUCCESS) return config;
    auto policy = parseIdentityPolicy(simdjson::minify(identity));
    if (!policy) config.error = policy.error();
    else if (auto valid = defaultLanguages().validate(*policy); !valid) config.error = valid.error();
    else config.identity = std::move(*policy);
    return config;
}

std::vector<DocumentConfig> documentConfigs(const std::string& repo, const std::vector<std::string>& revisions)
{
    std::vector<std::string> names;
    names.reserve(revisions.size());
    for (const auto& revision : revisions) names.push_back(revision + ':' + std::string(kDocumentConfigPath));
    std::vector<DocumentConfig> configs(revisions.size());
    const auto read = catFileBatch(repo, names);
    if (!read) return configs;
    for (std::size_t i = 0; i < configs.size() && i < read->size(); ++i)
        if ((*read)[i].presence == Presence::present) configs[i] = parseDocumentConfig((*read)[i].text);
    return configs;
}

DocumentConfig documentConfigAt(const std::string& repo, const std::string& revision)
{
    return documentConfigs(repo, {revision}).front();
}

void followCommittedPolicy(RevisionIndex::Options& options)
{
    options.policyPath = kDocumentConfigPath;
    options.readPolicy = [](std::string_view text) -> std::optional<IdentityPolicy> {
        auto config = parseDocumentConfig(text);
        if (!config.error.empty()) return std::nullopt;
        return std::move(config.identity);
    };
}

}  // namespace sub0canvas::app

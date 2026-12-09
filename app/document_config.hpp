// A repository's committed `.sub0canvas/config.json`: the review document it names and which kinds of block carry identity (R-BLK-12). Read at the
// revision being shown, so a history follows the policy each commit held.
#pragma once

#include "sub0canvas/revision_index.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas::app {

inline constexpr std::string_view kDocumentConfigPath = ".sub0canvas/config.json";

struct DocumentConfig
{
    std::string document;      ///< "" when the file names none
    IdentityPolicy identity;   ///< empty when the file sets none, or when it cannot be used
    std::string error;         ///< why `identity` cannot be used, "" when it can
    /// How a snapshot finds files whose language only the content shows (spec S54, plan P12): "off" (the default) chooses by path alone; "extensionless" also reads
    /// the files whose name has no extension, to see whether a script is among them. Further modes may come; a value not named here is an error.
    std::string contentLanguages = "off";
};

/// The configuration a file's text holds. A blank text holds none; other text that is not a JSON object is an error.
[[nodiscard]] DocumentConfig parseDocumentConfig(std::string_view text);

/// The configuration at each of `revisions` of the repository at `repo`; one with no file has none.
[[nodiscard]] std::vector<DocumentConfig> documentConfigs(const std::string& repo, const std::vector<std::string>& revisions);
[[nodiscard]] DocumentConfig documentConfigAt(const std::string& repo, const std::string& revision);

/// Makes a replay follow the identity policy each revision committed.
void followCommittedPolicy(RevisionIndex::Options& options);

}  // namespace sub0canvas::app

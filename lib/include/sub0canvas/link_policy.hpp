#pragma once
// Store link policy (FD9). The same data selects the fields at write time and at the read cut.
#include "sub0canvas/layer.hpp"

#include <expected>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace sub0canvas {

enum class LinkField { title, detail, anchors, kind, layer, data, state };
enum class LinkHealth { ok, stale, retired, missing, elsewhere, unversioned };
enum class LinkIssue { stale, missing, retired, sourceLayer, targetLayer, cycle, requiredIncoming, requiredOutgoing };

struct LinkFinding
{
    std::string fromKey, kind, targetKey;
    LinkIssue issue;
};

[[nodiscard]] std::string_view linkHealthName(LinkHealth health);
[[nodiscard]] std::string_view linkIssueName(LinkIssue issue);

struct LinkRule
{
    std::vector<LinkField> fields{LinkField::title, LinkField::detail, LinkField::anchors};
    std::set<std::string, std::less<>> sources, targets, requiredIncoming, requiredOutgoing;
    bool trackStaleness = true, targetRequired = true, acyclic = false;
};

struct LinkPolicy
{
    std::map<std::string, LinkRule, std::less<>> kinds;
    [[nodiscard]] const LinkRule& rule(std::string_view kind) const;
};

[[nodiscard]] std::expected<LinkPolicy, std::string> parseLinkPolicy(std::string_view text);

struct LinkHealthContext
{
    /// False if the target is outside this reader's scope. Perform this check before classifying it.
    std::function<bool(std::string_view)> inScope;
    /// The source index for this cut. With no index, only an explicitly dropped target is retired.
    std::function<bool(const Anchor&)> resolves;
};

}  // namespace sub0canvas

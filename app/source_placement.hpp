#pragma once

#include "sub0canvas/resolver.hpp"

#include <memory>
#include <optional>
#include <string_view>

namespace sub0canvas::app {

/// Places display anchors against the tip of a verified, single-document publication.
/// Shares prepared texts across anchors and bounds the work of one layer cut.
class PublishedAnchorResolver
{
public:
    PublishedAnchorResolver(std::string_view snapshot, std::string_view scope);
    ~PublishedAnchorResolver();

    /// Empty when the publication cannot be placed or the cut's work allowance is exhausted.
    [[nodiscard]] std::optional<Resolution> place(const DocumentAnchor& anchor);

private:
    struct Document;
    std::unique_ptr<Document> document_;
};

}  // namespace sub0canvas::app

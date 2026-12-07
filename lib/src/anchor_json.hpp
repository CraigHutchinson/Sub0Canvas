#pragma once
// The one writer and reader of a SourceAnchor's JSON (source_anchor.cpp), for the library's files that write an anchor inside a larger object. Internal.
#include "sub0canvas/source_anchor.hpp"

#include <span>
#include <vector>

#include "json_util.hpp"

namespace sub0canvas {

void writeAnchor(json::Writer& w, const SourceAnchor& a);
void readAnchor(simdjson::ondemand::value v, SourceAnchor& a);

/// Writes the optional sourceAnchors member of a layer item.
void writeDocumentAnchors(json::Writer& w, std::span<const DocumentAnchor> anchors);
void readDocumentAnchors(simdjson::ondemand::value v, std::vector<DocumentAnchor>& anchors);
[[nodiscard]] bool validDocumentAnchor(const DocumentAnchor& anchor);

}  // namespace sub0canvas

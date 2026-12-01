#pragma once
// The one writer and reader of a SourceAnchor's JSON (anchor.cpp), for the library's files that write an anchor inside a larger object. Internal.
#include "sub0canvas/anchor.hpp"

#include "json_util.hpp"

namespace sub0canvas {

void writeAnchor(json::Writer& w, const SourceAnchor& a);
void readAnchor(simdjson::ondemand::value v, SourceAnchor& a);

}  // namespace sub0canvas

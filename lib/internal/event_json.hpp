#pragma once
// Shared JSON writer and reader for WriterId (event.cpp, store.cpp, view.cpp, claims.cpp, app/git_ref_log.cpp). Internal.
#include "json_util.hpp"
#include "sub0canvas/event.hpp"

namespace sub0canvas {

/// Writes `id` as `{"namespace":...,"writer":...}`.
inline void writeWriter(json::Writer& w, const WriterId& id)
{
    w.beginObject().kv("namespace", id.ns).kv("writer", id.writer).endObject();
}

/// Reads `{"namespace":...,"writer":...}` into `out`; returns true iff the `"writer"` member was present.
inline bool readWriter(simdjson::ondemand::value v, WriterId& out)
{
    bool haveWriter = false;
    for (auto f : v.get_object()) {
        const std::string_view k = json::keyOf(f);
        auto fv = f.value();
        if (k == "namespace") out.ns = json::toString(fv);
        else if (k == "writer") { out.writer = json::toString(fv); haveWriter = true; }
    }
    return haveWriter;
}

}  // namespace sub0canvas

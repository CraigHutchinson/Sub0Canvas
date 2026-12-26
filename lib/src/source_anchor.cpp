#include "anchor_json.hpp"

#include <format>
#include <utility>

namespace sub0canvas {

void writeAnchor(json::Writer& w, const SourceAnchor& a)
{
    w.beginObject()
        .kv("path", a.path).kv("revision", a.revision).kv("quote", a.quote).kv("prefix", a.prefix).kv("suffix", a.suffix)
        .kv("line", a.line).kv("column", a.column).kv("endLine", a.endLine).kv("endColumn", a.endColumn)
        .kv("blockId", a.blockId).kv("textId", a.textId)
        .endObject();
}

namespace {

void readAnchorObject(simdjson::ondemand::object obj, SourceAnchor& a)
{
    for (auto f : obj) {
        const std::string_view k = json::keyOf(f);
        auto fv = f.value();
        if (k == "path") a.path = json::toString(fv);
        else if (k == "revision") a.revision = json::toString(fv);
        else if (k == "quote") a.quote = json::toString(fv);
        else if (k == "prefix") a.prefix = json::toString(fv);
        else if (k == "suffix") a.suffix = json::toString(fv);
        else if (k == "line") a.line = static_cast<int>(fv.get_int64());
        else if (k == "column") a.column = static_cast<int>(fv.get_int64());
        else if (k == "endLine") a.endLine = static_cast<int>(fv.get_int64());
        else if (k == "endColumn") a.endColumn = static_cast<int>(fv.get_int64());
        else if (k == "blockId") a.blockId = json::toString(fv);
        else if (k == "textId") a.textId = json::toString(fv);
    }
}

}  // namespace

void readAnchor(simdjson::ondemand::value v, SourceAnchor& a)
{
    readAnchorObject(v.get_object(), a);
}

std::string sourceAnchorJson(const SourceAnchor& anchor)
{
    json::Writer w;
    writeAnchor(w, anchor);
    return w.take();
}

std::expected<SourceAnchor, std::string> parseSourceAnchor(std::string_view text)
{
    SourceAnchor a;
    try {
        json::withObject(text, [&](simdjson::ondemand::object& obj) { readAnchorObject(obj, a); });
    } catch (const simdjson::simdjson_error& e) {
        return std::unexpected(std::format("not a source anchor: {}", e.what()));
    }
    if (a.path.empty()) return std::unexpected("a source anchor names a path");
    return a;
}

bool validDocumentAnchor(const DocumentAnchor& anchor)
{
    return !anchor.document.empty() && !anchor.source.path.empty() && !anchor.source.revision.empty();
}

void writeDocumentAnchors(json::Writer& w, std::span<const DocumentAnchor> anchors)
{
    if (anchors.empty()) return;
    w.key("sourceAnchors").beginArray();
    for (const auto& anchor : anchors) {
        w.beginObject().kv("document", anchor.document).key("source");
        writeAnchor(w, anchor.source);
        w.endObject();
    }
    w.endArray();
}

void readDocumentAnchors(simdjson::ondemand::value v, std::vector<DocumentAnchor>& anchors)
{
    for (auto el : v.get_array()) {
        DocumentAnchor anchor;
        for (auto f : el.get_object()) {
            const auto key = json::keyOf(f);
            if (key == "document") anchor.document = json::toString(f.value());
            else if (key == "source") readAnchor(f.value().value(), anchor.source);
        }
        if (!validDocumentAnchor(anchor)) throw simdjson::simdjson_error(simdjson::TAPE_ERROR);
        anchors.push_back(std::move(anchor));
    }
}

}  // namespace sub0canvas

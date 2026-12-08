#include "source_placement.hpp"

#include <cstdint>
#include <limits>
#include <map>
#include <utility>
#include <simdjson.h>

namespace sub0canvas::app {

struct PublishedAnchorResolver::Document final : AnchorDocument
{
    struct File
    {
        const std::string* text;
        std::vector<const Block*> blocks;
    };

    Document(std::string_view scope) : scope(scope), resolver(*this) {}

    [[nodiscard]] const std::string& revision() const override { return revisionId; }

    [[nodiscard]] TextRef text(const std::string& path) const override
    {
        const auto found = files.find(path);
        return found != files.end() ? TextRef{Presence::present, found->second.text} : TextRef{Presence::absent, nullptr};
    }

    [[nodiscard]] Identity identity(const SourceAnchor& anchor) const override
    {
        const auto found = blocks.find(anchor.blockId);
        return {found == blocks.end() ? nullptr : &found->second, anchor.blockId};
    }

    [[nodiscard]] const Block* blockAt(const std::string& path, int line) const override
    {
        const auto found = files.find(path);
        if (found == files.end()) return nullptr;
        const Block* best = nullptr;
        for (const Block* block : found->second.blocks)
            if (line >= block->first && line <= block->last && (!best || block->last - block->first <= best->last - best->first))
                best = block;
        return best;
    }

    bool load(std::string_view snapshot)
    {
        simdjson::dom::parser entriesParser, turnParser;
        std::string root, tip;
        std::int64_t lastTurn = -1;
        simdjson::dom::array entries = entriesParser.parse(snapshot).get_array();
        for (const auto entry : entries) {
            const auto path = entry["path"].get_string().value();
            const auto parent = path.substr(0, path.rfind('/'));
            if (root.empty()) root = parent;
            if (root != parent) return false;
            const auto raw = entry["text"].get_string().value();
            simdjson::dom::object turn = turnParser.parse(raw).get_object();
            const auto number = turn["turn"].get_int64().value();
            if (number > lastTurn) {
                lastTurn = number;
                tip = raw;
            }
            const auto table = turn["texts"];
            if (table.error() != simdjson::NO_SUCH_FIELD) {
                const simdjson::dom::object contents = table.get_object().value();
                for (const auto [id, value] : contents)
                    texts.try_emplace(std::string(id), value.get_string().value());
            }
        }
        if (tip.empty()) return false;
        simdjson::dom::object current = turnParser.parse(tip).get_object();
        const simdjson::dom::object fileTable = current["files"].get_object().value();
        for (const auto [path, file] : fileTable) {
            const auto value = texts.find(file["textId"].get_string().value());
            if (value == texts.end()) return false;
            files.emplace(path, File{&value->second, {}});
        }
        const simdjson::dom::array blockTable = current["blocks"].get_array().value();
        for (const auto entry : blockTable) {
            const auto file = files.find(entry["path"].get_string().value());
            const auto first = entry["first"].get_int64().value(), last = entry["last"].get_int64().value();
            if (file == files.end() || first < 1 || last < first || last > std::numeric_limits<int>::max()) return false;
            const std::string id(entry["id"].get_string().value());
            const auto [block, inserted] = blocks.emplace(id, Block{id, file->first, {}, {}, static_cast<int>(first), static_cast<int>(last)});
            if (id.empty() || !inserted) return false;
            file->second.blocks.push_back(&block->second);
        }
        return true;
    }

    std::string scope, revisionId;  // A publication can contain independently revisioned files.
    std::map<std::string, std::string, std::less<>> texts;
    std::map<std::string, File, std::less<>> files;
    std::map<std::string, Block, std::less<>> blocks;
    std::size_t bytesLeft = 32 * 1024 * 1024;
    AnchorResolver resolver;
};

PublishedAnchorResolver::PublishedAnchorResolver(std::string_view snapshot, std::string_view scope)
{
    try {
        auto document = std::make_unique<Document>(scope);
        if (document->load(snapshot)) document_ = std::move(document);
    } catch (const simdjson::simdjson_error&) {
        // The source publication remains readable even if its outline cannot be used for placement.
    }
}

PublishedAnchorResolver::~PublishedAnchorResolver() = default;

std::optional<Resolution> PublishedAnchorResolver::place(const DocumentAnchor& anchor)
{
    if (!document_) return {};
    auto& doc = *document_;
    const auto& stats = doc.resolver.stats();
    // Each search can scan its whole file. Budget repeated scans as well as fuzzy windows.
    if (stats.resolves >= 2048 || stats.fuzzyWindows + doc.resolver.policy().fuzzyWindowBudget > 32'000) return {};
    const Block* identity = anchor.document == doc.scope ? doc.identity(anchor.source).block : nullptr;
    const auto file = doc.files.find(identity ? identity->path : std::string_view{anchor.source.path});
    const auto& address = anchor.source;
    const std::size_t cost = address.quote.size() + address.prefix.size() + address.suffix.size() + (file == doc.files.end() ? 0 :
        file->second.text->size() + file->second.blocks.size() * sizeof(Block));
    if (cost > doc.bytesLeft) return {};
    doc.bytesLeft -= cost;
    auto resolution = doc.resolver.resolve(anchor, doc.scope);
    if (resolution.truncated && resolution.outcome == Outcome::orphaned) return {};
    resolution.editable = false;  // Scoped placement is a read projection.
    return resolution;
}

}  // namespace sub0canvas::app

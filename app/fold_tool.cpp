#include "fold_tool.hpp"

#include "json_util.hpp"
#include "sub0canvas/memory_source.hpp"
#include "sub0canvas/outline.hpp"

#include <algorithm>
#include <array>
#include <ranges>

namespace sub0canvas::io {
namespace {

constexpr std::array<std::string_view, 5> kLevels{"line", "names", "signatures", "declarations", "full"};

std::optional<FoldLevel> levelOf(std::string_view name)
{
    const auto at = std::ranges::find(kLevels, name);
    if (at == kLevels.end()) return std::nullopt;
    return static_cast<FoldLevel>(at - kLevels.begin());
}

}  // namespace

std::expected<std::string, std::string> foldToolJson(std::string_view request)
{
    if (request.size() > kMaxFoldToolRequestBytes) return std::unexpected("Folding request exceeds 1 MiB");
    simdjson::dom::parser parser;
    const simdjson::padded_string storage(request);
    simdjson::dom::object input;
    if (parser.parse(storage).get(input)) return std::unexpected("Expected a folding request object");

    std::string_view path, text, level;
    if (input["path"].get_string().get(path) || path.empty() || path.size() > 1024 ||
        input["text"].get_string().get(text) || text.size() > 256 * 1024 ||
        input["level"].get_string().get(level)) return std::unexpected("Expected path, text and level within the folding limits");
    const auto initial = levelOf(level);
    if (!initial) return std::unexpected("Unknown fold level");

    const FileRef file{kWorktreeRevision, std::string(path)};
    FoldSpec spec{*initial, {}};
    if (const auto budget = input["budget"]; budget.error() != simdjson::NO_SUCH_FIELD) {
        std::uint64_t bytes = 0;
        if (budget.get_uint64().get(bytes) || bytes > 1024 * 1024) return std::unexpected("Invalid whole-file expansion budget");
        spec.budget = static_cast<std::size_t>(bytes);
    }
    if (const auto requests = input["requests"]; requests.error() != simdjson::NO_SUCH_FIELD) {
        simdjson::dom::array actions;
        if (requests.get_array().get(actions) || actions.size() > 64) return std::unexpected("Expected at most 64 folding actions");
        for (const auto action : actions) {
            std::string_view target, kind;
            if (action["target"].get_string().get(target) || target.size() > 1024 || action["kind"].get_string().get(kind))
                return std::unexpected("Expected an action with target and kind");
            FoldRequest fold{file.path, std::string(target), FoldRequestKind::expand, {}, file.revision};
            if (kind == "detail") {
                fold.kind = FoldRequestKind::detail;
                if (const auto parameter = action["level"]; parameter.error() != simdjson::NO_SUCH_FIELD) {
                    std::string_view value;
                    if (parameter.get_string().get(value) || !(fold.level = levelOf(value))) return std::unexpected("Invalid action level");
                }
            } else if (kind != "expand") {
                return std::unexpected("Unknown folding action");
            }
            spec.requests.push_back(std::move(fold));
        }
    }

    const MemorySource::Files files{{file.path, std::string(text)}};
    const MemorySource source(files);
    const auto views = foldView(source, {file}, spec);
    const auto& view = views.front().view;
    json::Writer out;
    out.beginObject().kv("path", file.path).kv("rendered", renderFoldView(view)).key("rows").beginArray();
    for (const auto& row : view.rows) {
        out.beginObject();
        if (row.kind == FoldRowKind::source) {
            out.kv("kind", "source").kv("line", row.number).kv("text", row.text);
        } else if (row.kind == FoldRowKind::fold) {
            const auto& fold = view.folds[row.foldIndex];
            out.kv("kind", "fold").kv("first", fold.first).kv("last", fold.last).kv("target", fold.target).kv("text", fold.label)
                .kv("level", kLevels[static_cast<std::size_t>(fold.level)]);
        } else {
            out.kv("kind", "notice").kv("text", row.text);
        }
        out.endObject();
    }
    out.endArray().endObject();
    return out.take();
}

}  // namespace sub0canvas::io

#include "sub0canvas/fold_budget.hpp"
#include "fold_tool.hpp"

#include "filesystem_source.hpp"
#include "git_source.hpp"
#include "worktree_tip.hpp"

#include "json_util.hpp"
#include "scan.hpp"
#include "sub0canvas/memory_source.hpp"
#include "sub0canvas/outline.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <ranges>
#include <map>
#include <set>
#include <utility>

namespace sub0canvas::io {
namespace {

constexpr std::array<std::string_view, 5> kLevels{"line", "names", "signatures", "declarations", "full"};

}  // namespace

std::optional<FoldLevel> parseFoldLevel(std::string_view name)
{
    if (name == "context") return FoldLevel::signatures;
    const auto at = std::ranges::find(kLevels, name);
    if (at == kLevels.end()) return std::nullopt;
    return static_cast<FoldLevel>(at - kLevels.begin());
}

std::optional<FoldTextFormat> parseFoldTextFormat(std::string_view name)
{
    if (name == "descriptive") return FoldTextFormat::descriptive;
    if (name == "ranges") return FoldTextFormat::ranges;
    return std::nullopt;
}

std::optional<FoldLineNumbers> parseFoldLineNumbers(std::string_view name)
{
    if (name == "all") return FoldLineNumbers::all;
    if (name == "nonWhitespace") return FoldLineNumbers::nonWhitespace;
    if (name == "folds") return FoldLineNumbers::folds;
    return std::nullopt;
}

FoldRequest foldSetting(const FileRef& file, std::string_view target, FoldLevel level)
{
    FoldRequest setting{file.path, std::string(target), FoldRequestKind::summary, level, file.revision};
    setting.apply = FoldApply::target;
    if (!target.starts_with(file.path) || target.size() <= file.path.size() || target[file.path.size()] != '#')
        return setting;

    const auto outlineTarget = target.substr(file.path.size() + 1);
    if (outlineTarget == "*" || outlineTarget == "**") {
        setting.target = file.path;
        setting.apply = outlineTarget == "*" ? FoldApply::children : FoldApply::subtree;
    } else if (outlineTarget.ends_with("/*") || outlineTarget.ends_with("/**")) {
        const bool recursive = outlineTarget.ends_with("/**");
        setting.target.resize(target.size() - (recursive ? 3 : 2));
        setting.apply = recursive ? FoldApply::subtree : FoldApply::children;
    }
    return setting;
}

namespace {

std::expected<FoldTextOptions, std::string> textOptionsOf(const simdjson::dom::object& input)
{
    FoldTextOptions textOptions;
    if (const auto field = input["textFormat"]; field.error() != simdjson::NO_SUCH_FIELD) {
        std::string_view format;
        if (field.get_string().get(format)) return std::unexpected("Invalid textFormat");
        const auto parsed = parseFoldTextFormat(format);
        if (!parsed) return std::unexpected("Expected textFormat descriptive or ranges");
        textOptions.format = *parsed;
    }
    if (const auto field = input["lineNumbers"]; field.error() != simdjson::NO_SUCH_FIELD) {
        std::string_view numbering;
        if (field.get_string().get(numbering)) return std::unexpected("Invalid lineNumbers");
        const auto parsed = parseFoldLineNumbers(numbering);
        if (!parsed) return std::unexpected("Expected lineNumbers all, nonWhitespace or folds");
        textOptions.lineNumbers = *parsed;
    }

    return textOptions;
}

std::expected<std::optional<std::size_t>, std::string> budgetOf(const simdjson::dom::object& input)
{
    const auto budget = input["budget"];
    if (budget.error() == simdjson::NO_SUCH_FIELD) return std::optional<std::size_t>{};
    std::uint64_t bytes = 0;
    if (budget.get_uint64().get(bytes) || bytes > 1024 * 1024) return std::unexpected("Invalid view budget");
    return std::optional<std::size_t>{static_cast<std::size_t>(bytes)};
}

struct PlannedDocument
{
    FoldFileView file;
    std::string_view text;
    bool symbols;
    std::optional<FoldBudgetAudit> audit;
};

std::expected<PlannedDocument, std::string> planDocument(const simdjson::dom::object& input, FoldTextOptions textOptions, bool collectDemands)
{
    std::string_view path, text, level;
    if (input["path"].get_string().get(path) || path.empty() || path.size() > 1024 ||
        input["text"].get_string().get(text) || text.size() > 256 * 1024 ||
        input["level"].get_string().get(level)) return std::unexpected("Expected path, text and level within the folding limits");
    const auto initial = parseFoldLevel(level);
    if (!initial) return std::unexpected("Unknown fold level");

    const FileRef file{kWorktreeRevision, std::string(path)};
    FoldSpec spec{*initial, {}};
    spec.textOptions = textOptions;
    const auto readBudget = budgetOf(input);
    if (!readBudget) return std::unexpected(readBudget.error());
    spec.budget = *readBudget;
    spec.includeBudgetDemands = collectDemands;
    if (auto threshold = input["autoExpandBodyLines"]; threshold.error() != simdjson::NO_SUCH_FIELD) {
        std::uint64_t lines = 0;
        if (threshold.get_uint64().get(lines) || lines > 256 * 1024) return std::unexpected("Invalid short-body line limit");
        spec.autoExpandBodyLines = static_cast<std::size_t>(lines);
    }
    if (const auto requests = input["requests"]; requests.error() != simdjson::NO_SUCH_FIELD) {
        simdjson::dom::array actions;
        if (requests.get_array().get(actions) || actions.size() > 64) return std::unexpected("Expected at most 64 folding actions");
        for (const auto action : actions) {
            std::string_view target, kind;
            const auto foldLevel = action["fold"];
            const auto reveal = action["reveal"];
            const bool setsLevel = foldLevel.error() != simdjson::NO_SUCH_FIELD;
            const bool revealsRange = reveal.error() != simdjson::NO_SUCH_FIELD;
            if (setsLevel || revealsRange) {
                if ((setsLevel && revealsRange) || action["kind"].error() != simdjson::NO_SUCH_FIELD ||
                    action["scope"].error() != simdjson::NO_SUCH_FIELD || action["apply"].error() != simdjson::NO_SUCH_FIELD)
                    return std::unexpected("Use either a fold or reveal action, with scope in the fold target");
                if (setsLevel) {
                    std::string_view name;
                    if (action["target"].get_string().get(target) || target.size() > 1024 || foldLevel.get_string().get(name))
                        return std::unexpected("Expected a fold action with target and level");
                    const auto parsed = parseFoldLevel(name);
                    if (!parsed) return std::unexpected("Unknown fold level");
                    spec.requests.push_back(foldSetting(file, target, *parsed));
                } else {
                    if (reveal.get_string().get(target) || target.size() > 1024 ||
                        action["target"].error() != simdjson::NO_SUCH_FIELD)
                        return std::unexpected("Expected a reveal action with one source range");
                    spec.requests.push_back({file.path, std::string(target), FoldRequestKind::revealRange, {}, file.revision});
                }
                continue;
            }
            if (action["target"].get_string().get(target) || target.size() > 1024 || action["kind"].get_string().get(kind))
                return std::unexpected("Expected an action with target and kind");
            FoldRequest fold{file.path, std::string(target), FoldRequestKind::expand, {}, file.revision};
            if (kind == "adjust") {
                std::int64_t steps = 0;
                if (action["steps"].get_int64().get(steps) || steps < -4 || steps > 4) return std::unexpected("Invalid level adjustment");
                fold.kind = FoldRequestKind::adjust;
                fold.steps = static_cast<int>(steps);
                if (auto reference = action["fromLevel"]; reference.error() != simdjson::NO_SUCH_FIELD) {
                    std::string_view value;
                    if (reference.get_string().get(value) || !(fold.referenceLevel = parseFoldLevel(value)))
                        return std::unexpected("Invalid adjustment reference level");
                }
            } else if (kind == "revealSourceRange") {
                fold.kind = FoldRequestKind::revealRange;
            } else if (kind == "detail" || kind == "summary" || kind == "setFoldLevel") {
                fold.kind = kind == "detail" ? FoldRequestKind::detail : FoldRequestKind::summary;
                if (const auto parameter = action["level"]; parameter.error() != simdjson::NO_SUCH_FIELD) {
                    std::string_view value;
                    if (parameter.get_string().get(value) || !(fold.level = parseFoldLevel(value))) return std::unexpected("Invalid action level");
                }
            } else if (kind != "expand") {
                return std::unexpected("Unknown folding action");
            }
            const bool explicitSet = kind == "setFoldLevel";
            if (explicitSet && (!fold.level || action["scope"].error() == simdjson::NO_SUCH_FIELD))
                return std::unexpected("setFoldLevel requires a level and scope");
            if (auto application = action[explicitSet ? "scope" : "apply"]; application.error() != simdjson::NO_SUCH_FIELD) {
                std::string_view scope;
                if (application.get_string().get(scope) || (fold.kind != FoldRequestKind::summary && fold.kind != FoldRequestKind::adjust))
                    return std::unexpected("Expected apply on a summary or adjustment");
                if (scope == "target") fold.apply = FoldApply::target;
                else if (scope == "children") fold.apply = FoldApply::children;
                else if (scope == "subtree") fold.apply = FoldApply::subtree;
                else return std::unexpected("Unknown fold scope");
            }
            spec.requests.push_back(std::move(fold));
        }
    }

    std::vector<std::size_t> requestOrders;
    if (const auto field = input["requestOrders"]; field.error() != simdjson::NO_SUCH_FIELD) {
        simdjson::dom::array entries;
        if (!collectDemands || field.get_array().get(entries) || entries.size() != spec.requests.size())
            return std::unexpected("Expected one workspace order per folding action");
        for (const auto entry : entries) {
            std::uint64_t order = 0;
            if (entry.get_uint64().get(order) || order == 0 || order > 0xffffffffu ||
                (!requestOrders.empty() && order <= requestOrders.back()))
                return std::unexpected("Workspace action orders must increase");
            requestOrders.push_back(static_cast<std::size_t>(order));
        }
    }

    const MemorySource::Files files{{file.path, std::string(text)}};
    const MemorySource source(files);
    FoldView view;
    std::optional<FoldStructure> structure;
    bool includeAudit = false;
    includeAudit = !input["budgetAudit"].get_bool().get(includeAudit) && includeAudit;
    FoldBudgetAudit audit;
    std::vector<FoldBudgetDemand> resolvedDemands;
    const auto selection = input["selection"];
    if (selection.error() == simdjson::NO_SUCH_FIELD) {
        bool includeStructure = false;
        spec.includeStructure = !input["structure"].get_bool().get(includeStructure) && includeStructure;
        auto result = foldView(source, {file}, spec, includeAudit ? &audit : nullptr);
        view = std::move(result.front().view);
        structure = std::move(result.front().structure);
        resolvedDemands = std::move(result.front().budgetDemands);
    } else {
        simdjson::dom::array spans;
        if (selection.get_array().get(spans) || spans.size() > 512) return std::unexpected("Invalid projection selection");
        struct SelectionSpan { int first, last; FoldLevel level; };
        std::vector<SelectionSpan> selected;
        int previous = 0;
        for (const auto span : spans) {
            std::int64_t first = 0, last = 0;
            std::string_view grade;
            if (span["first"].get_int64().get(first) || span["last"].get_int64().get(last) || first <= previous ||
                last < first || last > 256 * 1024 + 1 || span["level"].get_string().get(grade))
                return std::unexpected("Invalid projection span");
            const auto detail = parseFoldLevel(grade);
            if (!detail) return std::unexpected("Invalid projection detail");
            previous = static_cast<int>(last);
            selected.push_back({static_cast<int>(first), previous, *detail});
        }
        const bool mixed = !selected.empty() && std::ranges::any_of(selected, [&](const auto& span) {
            return span.level != selected.front().level;
        });
        const auto implicitAdjustment = [](const FoldRequest& request) {
            return request.kind == FoldRequestKind::adjust && request.steps != 0 && !request.referenceLevel;
        };
        if (mixed && !requestOrders.empty()) {
            std::vector<std::size_t> retained;
            for (std::size_t i = 0; i < spec.requests.size(); ++i)
                if (!implicitAdjustment(spec.requests[i])) retained.push_back(requestOrders[i]);
            requestOrders = std::move(retained);
        }
        const bool skippedAdjustment = mixed && std::erase_if(spec.requests, implicitAdjustment) != 0;
        const auto budget = std::exchange(spec.budget, std::nullopt);
        spec.includeBudgetDemands = collectDemands || budget.has_value();
        std::vector<FoldBudgetDemand> demands;
        const auto project = [&](FoldLevel ceiling) {
            struct IndexedView { FoldView view; std::vector<const FoldRow*> rows; };
            std::map<FoldLevel, IndexedView> projected;
            FoldView combined;
            for (const auto& [first, last, grade] : selected) {
                const auto level = std::min(grade, ceiling);
                auto [entry, inserted] = projected.try_emplace(level);
                if (inserted) {
                    spec.level = level;
                    auto& index = entry->second;
                    auto planned = foldView(source, {file}, spec);
                    index.view = std::move(planned.front().view);
                    demands.insert(demands.end(), planned.front().budgetDemands.begin(), planned.front().budgetDemands.end());
                    for (const auto& row : index.view.rows)
                        if (row.kind == FoldRowKind::source || row.kind == FoldRowKind::fold) index.rows.push_back(&row);
                }
                const auto& [plan, rows] = entry->second;
                const auto rowEnding = [&](const FoldRow* row) {
                    return row->kind == FoldRowKind::source ? row->number : plan.folds[row->foldIndex].last;
                };
                for (auto found = std::ranges::lower_bound(rows, first, {}, rowEnding); found != rows.end(); ++found) {
                    auto row = **found;
                    if ((row.kind == FoldRowKind::source ? row.number : plan.folds[row.foldIndex].first) > last) break;
                    if (row.kind == FoldRowKind::source) {
                        if (row.number >= first) combined.rows.push_back(std::move(row));
                        continue;
                    }
                    auto fold = plan.folds[row.foldIndex];
                    if (fold.first < first || fold.last > last) {
                        fold.first = std::max(fold.first, first);
                        fold.last = std::min(fold.last, last);
                        fold.target = std::to_string(fold.first) + "-" + std::to_string(fold.last);
                        fold.label = fold.target;
                        row.text.clear();
                    }
                    row.foldIndex = combined.folds.size();
                    combined.folds.push_back(std::move(fold));
                    combined.rows.push_back(std::move(row));
                }
            }
            return combined;
        };
        view = project(FoldLevel::full);
        if (budget && !demands.empty()) {
            FoldFileView combined{file, Presence::present, std::move(view), {}, std::move(demands)};
            const auto fit = budgetFoldViews(std::span(&combined, 1), *budget, textOptions, includeAudit ? &audit : nullptr);
            view = std::move(combined.view);
            if (fit.outcome != FoldBudgetOutcome::requested)
                view.rows.push_back({FoldRowKind::notice, std::format(
                    "(projection budget {} bytes; content uses {} bytes)", *budget, fit.bytes)});
        } else if (budget && !selected.empty()) {
            const auto initialCost = foldViewCost(view, textOptions);
            const auto requested = std::ranges::max(selected, {}, &SelectionSpan::level).level;
            const bool retryLevel = !spec.requests.empty() || spec.autoExpandBodyLines > 0;
            auto next = static_cast<int>(requested) - (retryLevel ? 0 : 1);
            const auto fit = fitFoldBudget(*budget, initialCost, [&]() -> std::optional<std::size_t> {
                if (next < static_cast<int>(FoldLevel::line)) return std::nullopt;
                spec.requests.clear();
                spec.autoExpandBodyLines = 0;
                view = project(static_cast<FoldLevel>(next--));
                return foldViewCost(view, textOptions);
            });
            if (includeAudit) {
                audit.limit = *budget;
                audit.requestedBytes = initialCost;
                audit.finalBytes = fit.bytes;
                audit.usedMinimum = fit.outcome == FoldBudgetOutcome::minimum;
            }
            if (fit.outcome != FoldBudgetOutcome::requested) {
                const auto message = fit.outcome == FoldBudgetOutcome::minimum ?
                    "(minimum projection summaries need {} bytes; exceed the {} byte view budget)" :
                    "(projection reduced to {} bytes for the {} byte view budget)";
                view.rows.push_back({FoldRowKind::notice, std::vformat(message, std::make_format_args(fit.bytes, *budget))});
            }
        }
        if (collectDemands) resolvedDemands = std::move(demands);
        if (skippedAdjustment)
            view.rows.push_back({FoldRowKind::notice, "(select a reference level or set an exact summary for a mixed-detail view)"});
    }
    if (!requestOrders.empty())
        for (auto& demand : resolvedDemands) demand.order = requestOrders.at(demand.order - 1);
    bool symbols = false;
    symbols = !input["symbols"].get_bool().get(symbols) && symbols;
    return PlannedDocument{{file, Presence::present, std::move(view), std::move(structure), std::move(resolvedDemands)},
        text, symbols, includeAudit ? std::optional(std::move(audit)) : std::nullopt};
}

void writeBudgetAudit(json::Writer& out, const FoldBudgetAudit& audit)
{
    out.key("budgetAudit").beginObject().kv("limit", static_cast<std::int64_t>(audit.limit))
        .kv("requestedBytes", static_cast<std::int64_t>(audit.requestedBytes))
        .kv("finalBytes", static_cast<std::int64_t>(audit.finalBytes))
        .kv("rowsExamined", static_cast<std::int64_t>(audit.rowsExamined))
        .kv("candidates", static_cast<std::int64_t>(audit.candidates)).kvBool("minimum", audit.usedMinimum)
        .key("reductions").beginArray();
    for (const auto& decision : audit.reductions)
        out.beginObject().kv("path", decision.path).kv("first", decision.first).kv("last", decision.last)
            .kv("requestOrder", static_cast<std::int64_t>(decision.requestOrder))
            .kv("bytesBefore", static_cast<std::int64_t>(decision.bytesBefore))
            .kv("bytesAfter", static_cast<std::int64_t>(decision.bytesAfter)).endObject();
    out.endArray().endObject();
}

void writeLevelResult(json::Writer& out, const std::optional<FoldLevelResult>& level)
{
    if (!level) return;
    constexpr std::array outcomes{"applied", "hiddenByAncestor", "budgetRefused", "budgetReduced"};
    out.key("levelResult").beginObject()
        .kv("requested", kLevels[static_cast<std::size_t>(level->requested)])
        .kv("outcome", outcomes[static_cast<std::size_t>(level->outcome)]);
    if (level->effective) out.kv("effective", kLevels[static_cast<std::size_t>(*level->effective)]);
    out.endObject();
}

void writeDocument(json::Writer& out, const PlannedDocument& document, FoldTextOptions textOptions)
{
    const auto& view = document.file.view;
    const auto& structure = document.file.structure;
    const std::string_view path = document.file.file.path;
    const auto text = document.text;
    const auto lines = structure ? scan::splitViews(text) : std::vector<std::string_view>{};
    out.beginObject().kv("path", path).kv("rendered", renderFoldView(view, textOptions)).key("rows").beginArray();
    for (const auto& row : view.rows) {
        out.beginObject();
        if (row.kind == FoldRowKind::source) {
            out.kv("kind", "source").kv("line", row.number).kv("text", row.text);
        } else if (row.kind == FoldRowKind::fold) {
            const auto& fold = view.folds[row.foldIndex];
            out.kv("kind", "fold").kv("first", fold.first).kv("last", fold.last).kv("target", fold.target).kv("text", fold.label)
                .kv("level", kLevels[static_cast<std::size_t>(fold.level)]);
            if (structure && fold.target == path && (fold.first != 1 || fold.last != structure->lines)) {
                out.kv("role", "file-content");
                const auto gap = std::span{lines}.subspan(static_cast<std::size_t>(fold.first - 1),
                                                          static_cast<std::size_t>(fold.last - fold.first + 1));
                if (std::ranges::all_of(gap, [](auto line) { return line.find_first_not_of(" \t\r") == line.npos; }))
                    out.kvBool("blank", true);
            }
        } else {
            out.kv("kind", "notice").kv("text", row.text);
        }
        out.endObject();
    }
    out.endArray();
    if (structure) {
        out.key("structure").beginObject().kv("language", structure->language).kv("provider", structure->provider)
            .kv("lines", structure->lines).kvBool("partial", structure->partial);
        if (structure->support != OutlineSupport::tree) out.kv("support", structure->support == OutlineSupport::legacy ? "legacy" : "none");
        if (structure->level) out.kv("level", kLevels[static_cast<std::size_t>(*structure->level)]);
        writeLevelResult(out, structure->levelResult);
        out.key("scopes").beginArray();
        for (const auto& scope : structure->scopes) {
            out.beginObject().kv("kind", scope.kind).kv("name", scope.name).kv("target", scope.target)
                .kv("first", scope.first).kv("nameLine", scope.nameLine).kv("last", scope.last);
            if (scope.wholeLines) out.kvBool("wholeLines", true);
            if (scope.level) out.kv("level", kLevels[static_cast<std::size_t>(*scope.level)]);
            writeLevelResult(out, scope.levelResult);
            if (scope.parent) out.kv("parent", static_cast<std::int64_t>(*scope.parent));
            out.endObject();
        }
        out.endArray().endObject();
    }
    if (document.audit) writeBudgetAudit(out, *document.audit);
    if (document.symbols) {
        out.key("symbols").beginArray();
        for (const auto& region : foldRegionsFor(path, std::string(text), true)) {
            if (region.name.empty()) continue;
            out.beginObject().kv("target", region.name).kv("first", region.spanFirst > 0 ? region.spanFirst : region.first).kv("last", region.bodyTo).endObject();
        }
        out.endArray();
    }
    out.endObject();
}

constexpr std::size_t kMaxProjectDocuments = 512;

/// `FoldTreeRole` as the tool's JSON names it, in the enum's order.
constexpr std::array<std::string_view, 8> kRoles{"", "folder", "openFile", "file", "run", "moreFolders", "absent", "unavailable"};

/// A project fold: `root` anchors it (a folder ends in `/`), `level` is the root's level and each request sets a folder (`src/core/`) or a target in a file
/// (`src/a.cpp#Parser::term`). `tree` is the repository to list and read; without one the request's documents are the tree.
std::expected<std::string, std::string> projectJson(const simdjson::dom::object& input, FoldTextOptions textOptions, const DocumentSource* tree = nullptr,
                                                    const std::string& at = kWorktreeRevision)
{
    std::string_view root, level;
    if (input["root"].get_string().get(root) || root.size() > 1024) return std::unexpected("Expected a root path within the folding limits");
    FoldSpec spec;
    spec.textOptions = textOptions;
    spec.level = FoldLevel::names;
    if (const auto field = input["level"]; field.error() != simdjson::NO_SUCH_FIELD) {
        const auto parsed = field.get_string().get(level) ? std::nullopt : parseFoldLevel(level);
        if (!parsed) return std::unexpected("Unknown fold level");
        spec.level = *parsed;
    }
    if (const auto field = input["budget"]; field.error() != simdjson::NO_SUCH_FIELD) {
        std::uint64_t bytes = 0;
        if (field.get_uint64().get(bytes) || bytes > 1024 * 1024) return std::unexpected("Invalid view budget");
        spec.workspaceBudget = static_cast<std::size_t>(bytes);
    }
    MemorySource::Files files;
    if (tree) {
        if (input["documents"].error() != simdjson::NO_SUCH_FIELD) return std::unexpected("A repository fold takes no documents");
    } else {
        simdjson::dom::array documents;
        if (input["documents"].get_array().get(documents) || documents.size() > kMaxProjectDocuments)
            return std::unexpected("Expected at most 512 documents with a root");
        for (const auto entry : documents) {
            std::string_view path, text;
            if (entry["path"].get_string().get(path) || path.empty() || path.size() > 1024 || entry["text"].get_string().get(text) ||
                !files.emplace(std::string(path), std::string(text)).second)
                return std::unexpected("Expected distinct documents with a path and text");
        }
    }
    const std::string& revision = at;
    if (const auto requests = input["requests"]; requests.error() != simdjson::NO_SUCH_FIELD) {
        simdjson::dom::array actions;
        if (requests.get_array().get(actions) || actions.size() > 64) return std::unexpected("Expected at most 64 folding actions");
        for (const auto action : actions) {
            std::string_view target, name, apply;
            const auto reveal = action["reveal"];
            if (reveal.error() != simdjson::NO_SUCH_FIELD) {
                if (reveal.get_string().get(target) || target.size() > 1024 || target.find('#') == target.npos)
                    return std::unexpected("Expected a reveal of path#first-last");
                const auto split = target.find('#');
                spec.requests.push_back({std::string(target.substr(0, split)), std::string(target.substr(split + 1)), FoldRequestKind::revealRange, {}, revision});
                continue;
            }
            if (action["target"].get_string().get(target) || target.empty() || target.size() > 1024 || action["fold"].get_string().get(name))
                return std::unexpected("Expected a fold action with target and level");
            const auto parsed = parseFoldLevel(name);
            if (!parsed) return std::unexpected("Unknown fold level");
            auto setting = foldTreeSetting(revision, target, *parsed);
            if (const auto field = action["apply"]; field.error() != simdjson::NO_SUCH_FIELD) {
                if (field.get_string().get(apply)) return std::unexpected("Unknown fold scope");
                if (apply == "children") setting.apply = FoldApply::children;
                else if (apply == "subtree") setting.apply = FoldApply::subtree;
                else if (apply != "target") return std::unexpected("Unknown fold scope");
            }
            spec.requests.push_back(std::move(setting));
        }
    }

    const MemorySource memory(files);
    const auto result = foldProject(tree ? *tree : memory, revision, root, spec);
    json::Writer out;
    out.beginObject().kv("root", root).kv("files", static_cast<std::int64_t>(result.files)).kv("read", static_cast<std::int64_t>(result.read))
        .kv("rendered", renderFoldView(result.view, textOptions)).key("rows").beginArray();
    for (std::size_t i = 0; i < result.view.rows.size(); ++i) {
        const auto& row = result.view.rows[i];
        out.beginObject().kv("path", result.rowPath[i]);
        if (row.kind == FoldRowKind::source) out.kv("kind", "source").kv("line", row.number).kv("text", row.text);
        else if (row.kind == FoldRowKind::fold) {
            const auto& fold = result.view.folds[row.foldIndex];
            out.kv("kind", "fold").kv("first", fold.first).kv("last", fold.last).kv("target", fold.target).kv("text", fold.label)
                .kv("level", kLevels[static_cast<std::size_t>(fold.level)]);
        } else out.kv("kind", row.kind == FoldRowKind::tree ? "tree" : "notice").kv("text", row.text);
        if (row.role != FoldTreeRole::none) out.kv("role", kRoles[static_cast<std::size_t>(row.role)]);
        out.endObject();
    }
    out.endArray().endObject();
    return out.take();
}

}  // namespace

FoldRequest foldTreeSetting(const std::string& revision, std::string_view target, FoldLevel level)
{
    // A trailing `/` is a folder whatever its name holds; `#` otherwise starts a target inside a file (`a.cpp#Foo/*`).
    if (const auto split = target.find('#'); !target.ends_with('/') && split != target.npos && split > 0)
        return foldSetting({revision, std::string(target.substr(0, split))}, target, level);
    auto apply = FoldApply::target;
    std::string path(target);
    if (path.ends_with("/**")) {
        apply = FoldApply::subtree;
        path.resize(path.size() - 2);
    } else if (path.ends_with("/*")) {
        apply = FoldApply::children;
        path.resize(path.size() - 1);
    }
    FoldRequest setting{path, path, FoldRequestKind::summary, level, revision};
    setting.apply = apply;
    return setting;
}

ShownSource::ShownSource(const app::GitSource& commit, std::size_t maxBytes)
    : source_(commit), maxBytes_(maxBytes), bounded_([&commit](const FileRef& ref, std::size_t limit) { return commit.fileWithin(ref, limit).file; }) {}

ShownSource::ShownSource(const app::WorktreeTip& tip, std::size_t maxBytes)
    : source_(tip), maxBytes_(maxBytes), bounded_([&tip](const FileRef& ref, std::size_t limit) {
          if (tip.stat(ref.path).size > limit) return FileText::unknown();
          return std::move(tip.read({ref}).front());
      }) {}

ShownSource::ShownSource(const app::FileSystemSource& directory, std::size_t maxBytes)
    : source_(directory), maxBytes_(maxBytes), bounded_([&directory](const FileRef& ref, std::size_t limit) {
          if (directory.stat(ref.path).size > limit) return FileText::unknown();
          return std::move(directory.read({ref}).front());
      }) {}

History ShownSource::history(const std::string& to, const Scope& scope, std::size_t limit) const { return source_.history(to, scope, limit); }
std::optional<std::vector<PathChange>> ShownSource::changes(const std::string& parent, const std::string& revision) const
{
    return source_.changes(parent, revision);
}
std::vector<FileText> ShownSource::read(const std::vector<FileRef>& refs) const
{
    std::vector<FileText> out;
    out.reserve(refs.size());
    for (const auto& ref : refs) {
        auto file = bounded_(ref, maxBytes_);
        if (file.presence == Presence::present && file.text.find('\0') != std::string::npos) file = FileText::unknown();
        out.push_back(std::move(file));
    }
    return out;
}
Listing ShownSource::list(const std::string& revision, const Scope& scope) const { return source_.list(revision, scope); }
std::optional<std::string> ShownSource::resolve(const std::string& name) const { return source_.resolve(name); }

std::expected<std::string, std::string> foldTreeToolJson(const DocumentSource& source, const std::string& revision, std::string_view request)
{
    if (request.size() > kMaxFoldToolRequestBytes) return std::unexpected("Folding request exceeds 1 MiB");
    simdjson::dom::parser parser;
    const simdjson::padded_string storage(request);
    simdjson::dom::object input;
    if (parser.parse(storage).get(input)) return std::unexpected("Expected a folding request object");
    const auto options = textOptionsOf(input);
    if (!options) return std::unexpected(options.error());
    return projectJson(input, *options, &source, revision);
}

std::expected<std::string, std::string> foldToolJson(std::string_view request)
{
    if (request.size() > kMaxFoldToolRequestBytes) return std::unexpected("Folding request exceeds 1 MiB");
    simdjson::dom::parser parser;
    const simdjson::padded_string storage(request);
    simdjson::dom::object input;
    if (parser.parse(storage).get(input)) return std::unexpected("Expected a folding request object");

    const auto options = textOptionsOf(input);
    if (!options) return std::unexpected(options.error());
    if (input["root"].error() != simdjson::NO_SUCH_FIELD) return projectJson(input, *options);
    json::Writer out;
    const auto documents = input["documents"];
    if (documents.error() == simdjson::NO_SUCH_FIELD) {
        const auto document = planDocument(input, *options, false);
        if (!document) return std::unexpected(document.error());
        writeDocument(out, *document, *options);
        return out.take();
    }

    simdjson::dom::array entries;
    if (documents.get_array().get(entries) || entries.size() > 64)
        return std::unexpected("Expected at most 64 folding documents");
    const auto budget = budgetOf(input);
    if (!budget) return std::unexpected(budget.error());
    std::vector<PlannedDocument> planned;
    std::vector<FoldFileView> views;
    std::set<std::string, std::less<>> paths;
    for (const auto entry : entries) {
        simdjson::dom::object object;
        if (entry.get_object().get(object)) return std::unexpected("Expected a folding document object");
        auto document = planDocument(object, *options, budget->has_value());
        if (!document) return std::unexpected(document.error());
        if (!paths.insert(document->file.file.path).second) return std::unexpected("Duplicate folding document path");
        views.push_back(std::move(document->file));
        planned.push_back(std::move(*document));
    }

    FoldBudgetAudit audit;
    if (*budget) {
        const auto fit = budgetFoldViews(views, **budget, *options, &audit);
        if (fit.outcome != FoldBudgetOutcome::requested && !views.empty())
            views.front().view.rows.push_back({FoldRowKind::notice, std::format(
                "(workspace view budget {} bytes; content uses {} bytes)", **budget, fit.bytes)});
    }
    out.beginObject().key("documents").beginArray();
    for (std::size_t i = 0; i < planned.size(); ++i) {
        planned[i].file = std::move(views[i]);
        writeDocument(out, planned[i], *options);
    }
    out.endArray();
    if (*budget) writeBudgetAudit(out, audit);
    out.endObject();
    return out.take();
}

}  // namespace sub0canvas::io

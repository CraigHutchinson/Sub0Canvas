#include "sub0canvas/view_definition.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>

namespace sub0canvas {
namespace {

constexpr std::array<std::string_view, 5> levels{"line", "names", "signatures", "declarations", "full"};
constexpr int lastLineLimit = std::numeric_limits<int>::max() - 1;
constexpr std::size_t spanLimit = 65536;
constexpr std::size_t intervalWorkLimit = 1024 * 1024;

template<class Emit>
void sweep(const std::vector<ViewSpan>& left, const std::vector<ViewSpan>& right, Emit emit)
{
    std::size_t a = 0, b = 0;
    while (a != left.size() || b != right.size()) {
        const auto& key = b == right.size() || (a != left.size() && left[a].file < right[b].file) ? left[a].file : right[b].file;
        const auto boundary = [&](const auto& spans, std::size_t i, int line) {
            if (i == spans.size() || spans[i].file != key) return std::numeric_limits<int>::max();
            return line < spans[i].first ? spans[i].first : spans[i].last + 1;
        };
        const auto grade = [&](const auto& spans, std::size_t i, int line) -> std::optional<FoldLevel> {
            if (i != spans.size() && spans[i].file == key && spans[i].first <= line) return spans[i].level;
            return std::nullopt;
        };
        int line = std::min(boundary(left, a, 0), boundary(right, b, 0));
        while (line != std::numeric_limits<int>::max()) {
            const int next = std::min(boundary(left, a, line), boundary(right, b, line));
            emit(key, line, next - 1, grade(left, a, line), grade(right, b, line));
            if (a != left.size() && left[a].file == key && left[a].last + 1 == next) ++a;
            if (b != right.size() && right[b].file == key && right[b].last + 1 == next) ++b;
            line = next;
        }
    }
}

std::optional<FoldLevel> splitGrade(std::optional<FoldLevel> a, std::optional<FoldLevel> b, ViewSetOp op)
{
    switch (op) {
        case ViewSetOp::unite: return std::max(a, b);
        case ViewSetOp::intersect: return std::min(a, b);
        case ViewSetOp::subtract: return b ? std::nullopt : a;
        case ViewSetOp::difference: return a && b ? std::nullopt : std::max(a, b);
        case ViewSetOp::overlay: return b ? b : a;
    }
    return std::nullopt;
}

std::string_view string(simdjson::dom::element value)
{
    return value.get_string().value();
}

int line(simdjson::dom::element value, int minimum)
{
    const auto n = value.get_int64().value();
    if (n < minimum || n > lastLineLimit) throw std::invalid_argument("Invalid line address");
    return static_cast<int>(n);
}

std::string_view pathString(simdjson::dom::element value, bool root)
{
    const auto path = string(value);
    if (root && path.empty()) return path;
    if (path.empty() || path.size() > 1024 || path.find_first_of("\\:\r\n") != std::string_view::npos)
        throw std::invalid_argument("Invalid source path");
    auto rest = path;
    for (;;) {
        const auto separator = rest.find('/');
        const auto part = rest.substr(0, separator);
        if (part.empty() || part == "." || part == ".." || part.find('\0') != std::string_view::npos)
            throw std::invalid_argument("Invalid source path");
        if (separator == std::string_view::npos) break;
        rest.remove_prefix(separator + 1);
    }
    return path;
}

FoldLevel level(simdjson::dom::element value)
{
    const auto at = std::ranges::find(levels, string(value));
    if (at == levels.end()) throw std::invalid_argument("Unknown fold detail");
    return static_cast<FoldLevel>(at - levels.begin());
}

struct BoundFile
{
    std::string revision;
    int lines;
    simdjson::dom::element metadata;
};

class Evaluation
{
public:
    explicit Evaluation(simdjson::dom::object input)
    {
        if (auto refs = input["refs"]; refs.error() != simdjson::NO_SUCH_FIELD)
            refs_ = refs.get_object().value();
        const simdjson::dom::array files = input["files"].get_array().value();
        for (const auto entry : files) {
            const auto mount = string(entry["mount"].value());
            const auto path = pathString(entry["path"].value(), false);
            const auto revision = string(entry["revision"].value());
            if (mount.empty() || revision.empty() || !files_.emplace(std::pair{std::string(mount), std::string(path)},
                BoundFile{std::string(revision), line(entry["lines"].value(), 0), entry}).second)
                throw std::invalid_argument("Invalid or duplicate source binding");
        }
    }

    std::vector<ViewSpan> evaluate(simdjson::dom::element expr, int depth = 0)
    {
        if (depth > 32 || ++nodes_ > 4096) throw std::invalid_argument("View expression exceeds evaluation limits");
        const auto kind = string(expr["op"].value());
        if (kind == "empty") return {};
        if (kind == "ref") {
            const auto id = string(expr["revision"].value());
            if (const auto cached = cache_.find(id); cached != cache_.end()) {
                charge(cached->second.size());
                return cached->second;
            }
            if (!active_.insert(id).second) throw std::invalid_argument("Cyclic view reference");
            if (!refs_) throw std::invalid_argument("Referenced revision is unavailable");
            auto referenced = (*refs_)[id];
            if (referenced.error()) throw std::invalid_argument("Referenced revision is unavailable");
            auto result = evaluate(referenced.value(), depth + 1);
            active_.erase(id);
            charge(result.size());
            cache_.emplace(id, result);
            return result;
        }
        if (kind == "file" || kind == "folder" || kind == "range" || kind == "block") return select(expr, kind);
        if (kind == "stack") {
            std::vector<ViewStackLayer> layers;
            std::size_t inputSpans = 0;
            const simdjson::dom::array expressions = expr["layers"].get_array().value();
            for (const auto layer : expressions) {
                auto& current = layers.emplace_back();
                if (auto exclude = layer["exclude"]; exclude.error() != simdjson::NO_SUCH_FIELD)
                    current.exclude = evaluate(exclude.value(), depth + 1);
                current.selection = evaluate(layer["expression"].value(), depth + 1);
                inputSpans += current.exclude.size() + current.selection.size();
                if (inputSpans > spanLimit) throw std::invalid_argument("Layer stack exceeds coverage limit");
            }
            charge(inputSpans);
            return stackViewSpans(layers);
        }
        static constexpr std::pair<std::string_view, ViewSetOp> operators[]{
            {"union", ViewSetOp::unite}, {"intersection", ViewSetOp::intersect}, {"difference", ViewSetOp::subtract},
            {"symmetricDifference", ViewSetOp::difference}, {"complement", ViewSetOp::subtract}, {"patch", ViewSetOp::overlay}};
        const auto op = std::ranges::find(operators, kind, &std::pair<std::string_view, ViewSetOp>::first);
        if (op == std::end(operators)) throw std::invalid_argument("Unknown view expression");
        auto left = evaluate(expr[kind == "complement" ? "universe" : "left"].value(), depth + 1);
        auto right = evaluate(expr["right"].value(), depth + 1);
        if (kind == "patch") {
            if (auto exclude = expr["exclude"]; exclude.error() != simdjson::NO_SUCH_FIELD)
                left = combineViewSpans(left, evaluate(exclude.value(), depth + 1), ViewSetOp::subtract);
        }
        if (unfolded_ && kind != "patch") {
            retainUnfolded(left);
            retainUnfolded(right);
        }
        charge(left.size() + right.size());
        auto result = combineViewSpans(left, right, op->second);
        if (result.size() > spanLimit) throw std::invalid_argument("View exceeds coverage limit");
        return result;
    }

    bool unfolded_ = false;
    std::size_t visited = 0;

private:
    void charge(std::size_t intervals)
    {
        intervalWork_ += intervals;
        if (intervalWork_ > intervalWorkLimit) throw std::invalid_argument("View exceeds interval work limit");
    }

    static void retainUnfolded(std::vector<ViewSpan>& spans)
    {
        std::erase_if(spans, [](const auto& value) { return value.level != FoldLevel::full; });
    }

    std::vector<ViewSpan> select(simdjson::dom::element expr, std::string_view kind)
    {
        const auto mount = string(expr["mount"].value());
        const auto path = pathString(expr["path"].value(), kind == "folder");
        const auto selectedLevel = level(expr["level"].value());
        std::vector<ViewSpan> out;
        if (kind == "folder") {
            const auto prefix = path.empty() ? std::string{} : std::string(path) + '/';
            for (auto it = files_.lower_bound({std::string(mount), prefix}); it != files_.end() &&
                 it->first.first == mount && it->first.second.starts_with(prefix); ++it) {
                if (++visited > spanLimit) throw std::invalid_argument("View exceeds source coverage limit");
                if (it->second.lines != 0)
                    out.push_back({{it->first.first, it->second.revision, it->first.second}, 1, it->second.lines, selectedLevel});
            }
            return out;
        }
        const auto found = files_.find({std::string(mount), std::string(path)});
        if (found == files_.end()) throw std::invalid_argument("Selected source is unavailable");
        if (++visited > spanLimit) throw std::invalid_argument("View exceeds source coverage limit");
        const auto& file = found->second;
        int first = 1, last = file.lines;
        if (kind == "range" || kind == "block") {
            if (auto revision = expr["pin"]; (kind == "range" || revision.error() != simdjson::NO_SUCH_FIELD) &&
                string(revision.value()) != file.revision) throw std::invalid_argument("Target pin differs from source binding");
            if (kind == "range") {
                first = line(expr["first"].value(), 1);
                last = line(expr["last"].value(), first);
            } else {
                const auto target = string(expr["target"].value());
                int matches = 0;
                const simdjson::dom::array blocks = file.metadata["blocks"].get_array().value();
                for (auto block : blocks) {
                    if (string(block["target"].value()) != target) continue;
                    if (++matches > 1) throw std::invalid_argument("Block target is ambiguous");
                    first = line(block["first"].value(), 1);
                    last = line(block["last"].value(), first);
                }
                if (!matches) throw std::invalid_argument("Block target is unavailable");
            }
            if (last > file.lines) throw std::invalid_argument("Target exceeds source bounds");
        }
        if (last >= first) out.push_back({{std::string(mount), file.revision, std::string(path)}, first, last, selectedLevel});
        return out;
    }

    std::map<std::pair<std::string, std::string>, BoundFile> files_;
    std::optional<simdjson::dom::object> refs_;
    std::map<std::string, std::vector<ViewSpan>, std::less<>> cache_;
    std::set<std::string_view> active_;
    std::size_t nodes_ = 0, intervalWork_ = 0;
};

void writeKey(json::Writer& writer, const ViewFileKey& key, int first, int last)
{
    writer.beginObject().kv("mount", key.mount).kv("revision", key.revision).kv("path", key.path).kv("first", first).kv("last", last);
}

std::vector<ViewSpan> readCoverage(simdjson::dom::element value)
{
    const auto rows = value.get_array().value();
    if (rows.size() > spanLimit) throw std::invalid_argument("Coverage exceeds comparison limits");
    std::vector<ViewSpan> out;
    out.reserve(rows.size());
    for (const auto row : rows) {
        const int first = line(row["first"].value(), 1);
        const int last = line(row["last"].value(), first);
        ViewSpan span{{std::string(string(row["mount"].value())), std::string(string(row["revision"].value())),
            std::string(pathString(row["path"].value(), false))}, first, last, level(row["level"].value())};
        if (span.file.mount.empty() || span.file.revision.empty() || (!out.empty() &&
            (out.back().file > span.file || (out.back().file == span.file && out.back().last >= span.first))))
            throw std::invalid_argument("Expected canonical coverage");
        out.push_back(std::move(span));
    }
    return out;
}

void writeChanges(json::Writer& out, const std::vector<ViewSpan>& before, const std::vector<ViewSpan>& after)
{
    out.key("changes").beginArray();
    for (const auto& change : compareViewSpans(before, after)) {
        writeKey(out, change.file, change.first, change.last);
        for (auto [label, grade] : {std::pair{"before", change.before}, std::pair{"after", change.after}}) {
            out.key(label);
            if (grade) out.str(levels[static_cast<std::size_t>(*grade)]);
            else out.null();
        }
        out.endObject();
    }
    out.endArray();
}

}  // namespace

std::vector<ViewSpan> combineViewSpans(const std::vector<ViewSpan>& left, const std::vector<ViewSpan>& right, ViewSetOp op)
{
    std::vector<ViewSpan> out;
    sweep(left, right, [&](const auto& key, int first, int last, auto a, auto b) {
        if (const auto grade = splitGrade(a, b, op)) {
            if (!out.empty() && out.back().file == key && out.back().last + 1 == first && out.back().level == *grade)
                out.back().last = last;
            else out.push_back({key, first, last, *grade});
        }
    });
    return out;
}

std::vector<ViewSpan> stackViewSpans(const std::vector<ViewStackLayer>& layers)
{
    if (layers.empty()) return {};
    if (layers.size() == 1 && layers.front().exclude.empty()) return layers.front().selection;
    struct Boundary
    {
        const ViewFileKey* file;
        int line;
        std::size_t priority;
        bool start;
        std::optional<FoldLevel> level;
    };
    std::vector<Boundary> points;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        for (const auto& span : layers[i].exclude) {
            points.push_back({&span.file, span.first, i * 2, true, {}});
            points.push_back({&span.file, span.last + 1, i * 2, false, {}});
        }
        for (const auto& span : layers[i].selection) {
            points.push_back({&span.file, span.first, i * 2 + 1, true, span.level});
            points.push_back({&span.file, span.last + 1, i * 2 + 1, false, {}});
        }
    }
    std::ranges::sort(points, [](const auto& a, const auto& b) {
        return std::tie(*a.file, a.line, a.start) < std::tie(*b.file, b.line, b.start);
    });
    std::map<std::size_t, std::optional<FoldLevel>> active;
    std::vector<ViewSpan> out;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& point = points[i];
        if (point.start) active[point.priority] = point.level;
        else active.erase(point.priority);
        if (i + 1 == points.size() || *point.file != *points[i + 1].file || point.line == points[i + 1].line ||
            active.empty() || !active.rbegin()->second) continue;
        const auto grade = *active.rbegin()->second;
        const int last = points[i + 1].line - 1;
        if (!out.empty() && out.back().file == *point.file && out.back().last + 1 == point.line && out.back().level == grade)
            out.back().last = last;
        else out.push_back({*point.file, point.line, last, grade});
    }
    return out;
}

std::vector<ViewSpanChange> compareViewSpans(const std::vector<ViewSpan>& before, const std::vector<ViewSpan>& after)
{
    std::vector<ViewSpanChange> out;
    sweep(before, after, [&](const auto& key, int first, int last, auto a, auto b) {
        if (a != b) out.push_back({key, first, last, a, b});
    });
    return out;
}

std::expected<std::string, std::string> evaluateViewJson(std::string_view request)
{
    if (request.size() > 1024 * 1024) return std::unexpected("View request exceeds 1 MiB");
    try {
        simdjson::dom::parser parser;
        const simdjson::padded_string storage(request);
        auto input = parser.parse(storage).get_object().value();
        if (auto coverage = input["coverage"]; coverage.error() != simdjson::NO_SUCH_FIELD) {
            const auto pair = coverage.value();
            const auto before = readCoverage(pair["before"].value());
            const auto after = readCoverage(pair["after"].value());
            json::Writer result;
            result.beginObject();
            writeChanges(result, before, after);
            result.endObject();
            return result.take();
        }
        Evaluation evaluation(input);
        if (auto domain = input["domain"]; domain.error() != simdjson::NO_SUCH_FIELD) {
            const auto name = string(domain.value());
            if (name != "unfolded" && name != "scope") return std::unexpected("Unknown selection domain");
            evaluation.unfolded_ = name == "unfolded";
        }
        auto selection = evaluation.evaluate(input["expression"].value());
        if (evaluation.unfolded_) std::erase_if(selection, [](const auto& span) { return span.level != FoldLevel::full; });
        json::Writer out;
        out.beginObject().key("spans").beginArray();
        for (const auto& span : selection) {
            writeKey(out, span.file, span.first, span.last);
            out.kv("level", levels[static_cast<std::size_t>(span.level)]).endObject();
        }
        out.endArray();
        if (auto baseline = input["baseline"]; baseline.error() != simdjson::NO_SUCH_FIELD) {
            auto before = evaluation.evaluate(baseline.value());
            if (evaluation.unfolded_) std::erase_if(before, [](const auto& span) { return span.level != FoldLevel::full; });
            writeChanges(out, before, selection);
        }
        out.kv("filesVisited", static_cast<std::int64_t>(evaluation.visited)).endObject();
        return out.take();
    } catch (const simdjson::simdjson_error&) {
        return std::unexpected("Invalid view expression or source binding");
    } catch (const std::invalid_argument& error) {
        return std::unexpected(error.what());
    }
}

}  // namespace sub0canvas

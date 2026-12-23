#include "sub0canvas/canvas_events.hpp"

#include "json_util.hpp"
#include "scan.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/view.hpp"

#include <algorithm>
#include <format>

namespace sub0canvas {

namespace {

constexpr std::string_view kOpNames[] = {"replaceLines", "insertAfter", "replaceSymbol"};   // CanvasOp::Kind, in its order
constexpr std::string_view kExternal = "external";

std::optional<CanvasOp::Kind> opKind(std::string_view name)
{
    for (std::size_t i = 0; i < std::size(kOpNames); ++i)
        if (kOpNames[i] == name) return static_cast<CanvasOp::Kind>(i);
    return std::nullopt;
}

}  // namespace

bool operator==(const CanvasEdit& a, const CanvasEdit& b) { return canvasEditJson(a) == canvasEditJson(b); }

std::string canvasEditJson(const CanvasEdit& edit)
{
    json::Writer w;
    w.beginObject().kv("path", edit.path).kv("by", edit.by).kv("base", edit.base).kv("result", edit.result);
    w.key("ops").beginArray();
    for (const CanvasOp& op : edit.ops) {
        w.beginObject().kv("kind", kOpNames[static_cast<std::size_t>(op.kind)]).kv("from", op.from).kv("to", op.to);
        if (!op.symbol.empty()) w.kv("symbol", op.symbol);
        w.kv("text", op.text).endObject();
    }
    w.endArray();
    w.endObject();
    return w.take();
}

std::expected<CanvasEdit, std::string> parseCanvasEdit(std::string_view text)
{
    CanvasEdit edit;
    std::string unknownKind;
    try {
        json::withObject(text, [&](simdjson::ondemand::object& obj) {
            for (auto f : obj) {
                const std::string_view k = json::keyOf(f);
                auto v = f.value();
                if (k == "path") edit.path = json::toString(v);
                else if (k == "by") edit.by = json::toString(v);
                else if (k == "base") edit.base = json::toString(v);
                else if (k == "result") edit.result = json::toString(v);
                else if (k == "ops") {
                    for (auto item : v.get_array()) {
                        CanvasOp op;
                        for (auto of : item.get_object()) {
                            const std::string_view ok = json::keyOf(of);
                            auto ov = of.value();
                            if (ok == "kind") {
                                const std::string name = json::toString(ov);
                                if (const auto kind = opKind(name)) op.kind = *kind;
                                else unknownKind = name;
                            } else if (ok == "from") op.from = static_cast<int>(ov.get_int64());
                            else if (ok == "to") op.to = static_cast<int>(ov.get_int64());
                            else if (ok == "symbol") op.symbol = json::toString(ov);
                            else if (ok == "text") op.text = json::toString(ov);
                        }
                        edit.ops.push_back(std::move(op));
                    }
                }
            }
        });
    } catch (const simdjson::simdjson_error& e) {
        return std::unexpected(std::string{"canvas.edit: "} + e.what());
    }
    if (!unknownKind.empty()) return std::unexpected("canvas.edit: unknown operation " + unknownKind);
    if (edit.path.empty() || edit.result.empty()) return std::unexpected(std::string{"canvas.edit: a path and a result are required"});
    return edit;
}

std::expected<CanvasEdit, std::string> recordEdit(const std::string& path, const std::optional<std::string>& before, const std::string& after,
                                                 const std::string& by, BodyStore& bodies)
{
    CanvasEdit edit;
    edit.path = path;
    edit.by = by;
    edit.result = contentId(after);
    if (before) {
        auto kept = bodies.put(*before);
        if (!kept) return std::unexpected(kept.error());
        edit.base = std::move(*kept);
        std::vector<CanvasOp> ops;
        for (const LineHunk& h : diffLines(*before, after)) ops.push_back(opFor(h));
        Canvas trial;   // operations are recorded only when they make these bytes (a missing final newline, say, they cannot)
        trial.addFile(path, *before);
        if (!ops.empty() && trial.apply({path, 1, by, ops}).ok && trial.text(path) == after) edit.ops = std::move(ops);
    }
    if (edit.ops.empty())
        if (auto kept = bodies.put(after); !kept) return std::unexpected(kept.error());
    return edit;
}

void adoptText(Canvas& canvas, const std::string& path, const std::string& text, const std::string& by)
{
    if (!canvas.has(path)) {
        canvas.addFile(path, text);
        return;
    }
    if (canvas.text(path) == text) return;
    std::vector<CanvasOp> ops;
    for (const LineHunk& hunk : diffLines(canvas.text(path), text)) ops.push_back(opFor(hunk));
    {
        CanvasTrial trial(canvas);
        if (!ops.empty() && canvas.apply({path, canvas.revision(path), by, ops}).ok && canvas.text(path) == text) {
            trial.keep();
            return;
        }
    }
    (void)canvas.replaceText(path, text, by, canvas.revision(path));
}

namespace {

/// `text` with the line endings of `base`: CRLF where the base has it.
std::string endingsOf(const std::string& base, std::string_view text)
{
    if (base.find("\r\n") == std::string::npos) return std::string(text);
    std::string out;
    for (const char c : text) {
        if (c == '\n' && !out.ends_with('\r')) out += '\r';
        out += c;
    }
    return out;
}

/// Takes the line ending off the end of `text`: a text that ended without one keeps ending without one.
void dropFinalEnding(std::string& text)
{
    if (!text.ends_with('\n')) return;
    text.pop_back();
    if (text.ends_with('\r')) text.pop_back();
}

std::expected<std::string, EditRefusal> replacedLines(const std::string& base, std::vector<TextChange> changes)
{
    const auto lines = scan::splitViews(base);
    const int count = static_cast<int>(lines.size());
    std::ranges::stable_sort(changes, {}, &TextChange::from);
    const std::string ending = endingsOf(base, "\n");
    std::string out;
    // Adds `piece` as a line of its own: only the base's last line can lack an ending, and it gets one when something follows it.
    const auto add = [&](std::string_view piece) {
        if (!out.empty() && !out.ends_with('\n')) out += ending;
        out += piece;
    };
    int next = 1;   // the first line of the base not yet written or replaced
    const auto keep = [&](int until) {
        for (; next < until; ++next) {   // as the base has it, ending and all
            add(lines[static_cast<std::size_t>(next) - 1]);
            if (next < count || base.ends_with('\n')) out += '\n';
        }
    };
    for (const TextChange& change : changes) {
        if (change.from < next || change.to < change.from - 1 || change.to > count || change.from > count + 1)
            return std::unexpected(EditRefusal{"bad-request", "ops",
                                              std::format("lines {}-{}: not a range of the {} lines, or it overlaps another", change.from, change.to, count)});
        keep(change.from);
        if (!change.with.empty()) {
            add(endingsOf(base, change.with));
            if (!out.ends_with('\n')) out += ending;
        }
        next = change.to + 1;
    }
    keep(count + 1);
    // A byte order mark marks the file, not its first line: replacing that line, or putting lines before it, keeps it first.
    if (base.starts_with(scan::kByteOrderMark)) {
        for (auto at = out.find(scan::kByteOrderMark); at != std::string::npos; at = out.find(scan::kByteOrderMark, at)) out.erase(at, scan::kByteOrderMark.size());
        out.insert(0, scan::kByteOrderMark);
    }
    if (!base.empty() && !base.ends_with('\n')) dropFinalEnding(out);
    return out;
}

std::expected<std::string, EditRefusal> replacedText(const std::string& base, const std::vector<TextChange>& changes)
{
    std::string out = base;
    for (const TextChange& change : changes) {
        const std::string quote = endingsOf(base, change.quote);
        if (quote.empty()) return std::unexpected(EditRefusal{"bad-request", "ops", "an empty quote names no place"});
        const std::size_t at = out.find(quote);
        if (at == std::string::npos) return std::unexpected(EditRefusal{"not-found", "ops", std::format("the text does not hold: {}", change.quote)});
        if (out.find(quote, at + 1) != std::string::npos)
            return std::unexpected(EditRefusal{"ambiguous-address", "ops", std::format("the text holds more than one of: {}", change.quote)});
        out.replace(at, quote.size(), endingsOf(base, change.with));
    }
    return out;
}

}  // namespace

std::expected<EditPlan, EditRefusal> planEdit(Canvas& canvas, const std::string& path, std::string_view base, const std::vector<TextChange>& changes,
                                              const std::string& by)
{
    if (changes.empty()) return std::unexpected(EditRefusal{"bad-request", "ops", "no change"});
    const TextChange::Kind kind = changes.front().kind;
    if (std::ranges::any_of(changes, [&](const TextChange& c) { return c.kind != kind; }))
        return std::unexpected(EditRefusal{"bad-request", "ops", "one kind of change a request"});
    const int revision = canvas.revisionWith(path, base);
    if (revision == 0) return std::unexpected(EditRefusal{"stale-base", "base", "that text is not one this document knows: read the file again"});

    const std::string read = canvas.textAt(path, revision);
    auto wanted = kind == TextChange::Kind::replaceLines ? replacedLines(read, changes) : replacedText(read, changes);
    if (!wanted) return std::unexpected(wanted.error());
    if (*wanted == read) return std::unexpected(EditRefusal{"bad-request", "ops", "the changes leave the text as it is"});

    EditPlan plan;
    plan.before = canvas.text(path);
    if (revision == canvas.revision(path)) {
        plan.after = std::move(*wanted);
        return plan;
    }
    std::vector<CanvasOp> ops;
    for (const LineHunk& hunk : diffLines(read, *wanted)) ops.push_back(opFor(hunk));
    if (ops.empty()) return std::unexpected(EditRefusal{"conflict", "ops", "only the final newline would change, in a text that has since changed"});
    const CanvasTrial trial(canvas);   // on the canvas itself, then taken off: a copy would cost every revision it holds
    const TxResult applied = canvas.apply({path, revision, by, ops});
    if (!applied.ok) return std::unexpected(EditRefusal{"conflict", "ops", applied.error});
    plan.after = canvas.text(path);
    if (!plan.before.empty() && !plan.before.ends_with('\n')) dropFinalEnding(plan.after);
    plan.rebased = true;
    return plan;
}

bool registerCanvasReducers(ReducerRegistry& registry)
{
    return registry.add(std::string{kCanvasEditKind}, [](StoreState& s, const Event& e) {
        auto edit = parseCanvasEdit(e.payload);
        if (!edit) { ++s.skipped; return; }
        s.ext<CanvasEditsState>().edits.push_back(std::move(*edit));
    });
}

std::expected<void, std::string> replayEdits(Canvas& canvas, const CanvasEditsState& recorded, const BodyStore& bodies)
{
    for (const CanvasEdit& edit : recorded.edits) {
        const auto body = [&](const std::string& id) -> std::expected<std::string, std::string> {
            if (auto held = bodies.get(id)) return std::move(*held);
            return std::unexpected(std::format("{}: the text {} is not held", edit.path, id));
        };
        const auto tip = [&] { return canvas.has(edit.path) ? canvas.textId(edit.path, canvas.revision(edit.path)) : std::string{}; };
        if (!edit.base.empty() && tip() != edit.base) {
            auto base = body(edit.base);
            if (!base) return std::unexpected(base.error());
            adoptText(canvas, edit.path, *base, std::string{kExternal});
        }
        if (edit.ops.empty()) {
            auto result = body(edit.result);
            if (!result) return std::unexpected(result.error());
            if (canvas.has(edit.path)) (void)canvas.replaceText(edit.path, std::move(*result), edit.by, canvas.revision(edit.path));
            else canvas.addFile(edit.path, std::move(*result));
        } else {
            const TxResult applied = canvas.apply({edit.path, canvas.revision(edit.path), edit.by, edit.ops});
            if (!applied.ok) return std::unexpected(std::format("{}: {}", edit.path, applied.error));
        }
        if (tip() != edit.result) return std::unexpected(std::format("{}: the recorded operations do not make {}", edit.path, edit.result));
    }
    return {};
}

}  // namespace sub0canvas

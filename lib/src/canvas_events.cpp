#include "sub0canvas/canvas_events.hpp"

#include "json_util.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0canvas/view.hpp"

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
    if (!edit.requestId.empty()) w.key("request").beginObject().kv("id", edit.requestId).kv("digest", edit.requestDigest).endObject();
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
                } else if (k == "request") {
                    for (auto rf : v.get_object()) {
                        const std::string_view rk = json::keyOf(rf);
                        auto rv = rf.value();
                        if (rk == "id") edit.requestId = json::toString(rv);
                        else if (rk == "digest") edit.requestDigest = json::toString(rv);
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
            if (canvas.has(edit.path)) (void)canvas.replaceText(edit.path, *base, std::string{kExternal});
            else canvas.addFile(edit.path, std::move(*base));
        }
        if (edit.ops.empty()) {
            auto result = body(edit.result);
            if (!result) return std::unexpected(result.error());
            if (canvas.has(edit.path)) (void)canvas.replaceText(edit.path, *result, edit.by);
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

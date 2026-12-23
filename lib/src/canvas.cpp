#include "sub0canvas/canvas.hpp"
#include "sub0canvas/content_id.hpp"

#include "json_util.hpp"
#include "reply_rows.hpp"
#include "reply_framing.hpp"
#include "scan.hpp"
#include "edit_apply.hpp"
#include "sub0canvas/edits.hpp"
#include "sub0canvas/markers.hpp"
#include "sub0canvas/outline.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <span>
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <string_view>

namespace sub0canvas {

const std::string Canvas::empty_;

namespace {

using scan::joinLines;
using scan::splitLines;

struct Span { int from = 0, to = 0; std::vector<std::string> repl; bool insert = false; };   // 1-based inclusive; an insertion is to == from - 1

/// The number of lines `splitLines` would give.
int lineCount(std::string_view text)
{
    return static_cast<int>(scan::countNewlines(text)) + (!text.empty() && text.back() != '\n' ? 1 : 0);
}

bool trimmedEmpty(std::string_view l) { return l.find_first_not_of(" \t\r") == std::string::npos; }

}  // namespace

std::optional<CanvasChangeSpan> CanvasLogEntry::rebase(int& first, int& last) const
{
    const CanvasChangeSpan envelope{from, to, delta};
    if (wholeFile) return envelope;
    const std::span<const CanvasChangeSpan> changes = spans.empty()
        ? std::span{&envelope, std::size_t{1}} : std::span<const CanvasChangeSpan>{spans};
    int shift = 0;
    for (const auto& change : changes) {
        if (change.to < first) shift += change.delta;
        else if (change.from <= last) return change;
    }
    first += shift;
    last += shift;
    return std::nullopt;
}

void Canvas::rewind(Mark mark)
{
    while (log_.size() > mark.log) {   // every logged entry made one revision
        File& file = files_.at(log_.back().path);
        file.revisions.pop_back();
        if (file.ids.size() > file.revisions.size()) file.ids.resize(file.revisions.size());
        log_.pop_back();
    }
    while (added_.size() > mark.added) {
        files_.erase(added_.back());
        added_.pop_back();
    }
}

void Canvas::addFile(const std::string& path, std::string text)
{
    if (!files_.contains(path)) added_.push_back(path);
    files_[path] = File{{std::move(text)}, {}};
    log_.erase(std::remove_if(log_.begin(), log_.end(), [&](const CanvasLogEntry& e) { return e.path == path; }), log_.end());
}

bool Canvas::has(const std::string& path) const { return files_.contains(path); }
const std::string& Canvas::text(const std::string& path) const { const auto it = files_.find(path); return it == files_.end() ? empty_ : it->second.revisions.back(); }
int Canvas::revision(const std::string& path) const { const auto it = files_.find(path); return it == files_.end() ? 0 : static_cast<int>(it->second.revisions.size()); }
std::string Canvas::textAt(const std::string& path, int rev) const
{
    const auto it = files_.find(path);
    return it == files_.end() || rev < 1 || rev > static_cast<int>(it->second.revisions.size()) ? std::string{} : it->second.revisions[static_cast<std::size_t>(rev) - 1];
}

std::string Canvas::textId(const std::string& path, int revision) const
{
    const auto it = files_.find(path);
    if (it == files_.end() || revision < 1 || revision > static_cast<int>(it->second.revisions.size())) return {};
    const File& file = it->second;
    if (file.ids.size() < file.revisions.size()) file.ids.resize(file.revisions.size());
    std::string& id = file.ids[static_cast<std::size_t>(revision) - 1];
    if (id.empty()) id = contentId(file.revisions[static_cast<std::size_t>(revision) - 1]);
    return id;
}

int Canvas::revisionWith(const std::string& path, std::string_view wanted, int hint) const
{
    if (wanted.empty()) return 0;
    if (textId(path, hint) == wanted) return hint;
    for (int at = has(path) ? revision(path) : 0; at > 0; --at)
        if (textId(path, at) == wanted) return at;
    return 0;
}

namespace {

/// Whether line `line` is under a preprocessor condition other than an include guard, where code may not be compiled. The outline has no node for one.
bool underCondition(const std::vector<std::string_view>& lines, int line)
{
    const auto directive = [](std::string_view text) {
        const auto skip = [&] { while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1); };
        skip();
        if (!text.starts_with('#')) return std::string_view{};
        text.remove_prefix(1);
        skip();
        return text.substr(0, text.find_first_of(" \t("));
    };
    std::vector<bool> open;   // for each condition still open, whether it is an include guard
    for (int i = 0; i < line - 1 && i < static_cast<int>(lines.size()); ++i) {
        const auto word = directive(lines[static_cast<std::size_t>(i)]);
        if (word == "if" || word == "ifdef" || word == "ifndef") {
            const bool guard = word == "ifndef" && static_cast<std::size_t>(i) + 1 < lines.size() && directive(lines[static_cast<std::size_t>(i) + 1]) == "define";
            open.push_back(guard);
        } else if (word == "endif" && !open.empty()) {
            open.pop_back();
        }
    }
    return std::ranges::contains(open, false);
}

/// The closing line of the namespace a C++ file ends with, else `otherwise`. `main` and additions to `std` may follow it; anything else declared after it
/// may be what a new function needs.
int namespaceEnd(const std::vector<OutlineNode>& nodes, const std::vector<std::string_view>& lines, int otherwise)
{
    for (auto node = nodes.rbegin(); node != nodes.rend(); ++node) {
        if (node->kind == "namespace" && node->name == "std") continue;
        if (node->kind == "function" && node->name == "main") continue;
        if (node->kind == "region") return namespaceEnd(node->children, lines, otherwise);
        const bool usable = node->kind == "namespace" && node->closer > node->first && !underCondition(lines, node->first);
        return usable ? node->closer : otherwise;
    }
    return otherwise;
}

/// The lines of a text as `scan::splitViews` gives them, found only as far as they are asked for: an edit near the top of a long file reads no further.
class Lines
{
public:
    explicit Lines(std::string_view text) : text_(text) {}
    /// Whether there is a line `line`, counted from 0.
    [[nodiscard]] bool has(std::size_t line)
    {
        while (starts_.size() <= line) {
            const std::size_t newline = text_.find('\n', starts_.back());
            if (newline == text_.npos || newline + 1 >= text_.size()) return false;
            starts_.push_back(newline + 1);
        }
        return !text_.empty();
    }
    /// How many there are, which reads the whole text.
    [[nodiscard]] int count()
    {
        std::size_t line = starts_.size();
        while (has(line)) ++line;
        return text_.empty() ? 0 : static_cast<int>(starts_.size());
    }
    /// Where line `line` begins; the text's end when there is none.
    [[nodiscard]] std::size_t start(std::size_t line) { return has(line) ? starts_[line] : text_.size(); }
    /// The line, which there must be, without its newline.
    [[nodiscard]] std::string_view operator[](std::size_t line)
    {
        const std::size_t from = start(line);
        const std::size_t end = text_.find('\n', from);
        return text_.substr(from, (end == text_.npos ? text_.size() : end) - from);
    }

private:
    std::string_view text_;
    std::vector<std::size_t> starts_{0};
};

}  // namespace

TxResult Canvas::apply(const Transaction& tx)
{
    TxResult r;
    auto fit = files_.find(tx.path);
    if (fit == files_.end()) { r.error = "no such file '" + tx.path + "' on the canvas"; return r; }
    File& file = fit->second;
    const int current = static_cast<int>(file.revisions.size());
    r.revision = current;
    if (tx.baseRevision < 1 || tx.baseRevision > current) { r.error = "base revision " + std::to_string(tx.baseRevision) + " does not exist (the file is at revision " + std::to_string(current) + ")"; return r; }
    if (tx.ops.empty()) { r.error = "the transaction has no operations"; return r; }

    // 1. Resolve every operation to a span in the numbering of the BASE revision.
    const std::string& baseText = file.revisions[static_cast<std::size_t>(tx.baseRevision) - 1];
    Lines baseLines(baseText);
    // Whether the base has a line, counted from 1. The count itself is asked for only by a refusal and by what appends to the file.
    const auto inBase = [&](int line) { return baseLines.has(static_cast<std::size_t>(line) - 1); };
    std::vector<Span> spans;
    for (const auto& op : tx.ops) {
        Span s;
        if (op.kind == CanvasOp::Kind::replaceSymbol) {
            const auto outline = nestInMarkerRegions(defaultLanguages().outline(tx.path, baseText, OutlineDetail::foldTargets), baseText, tx.path);
            const auto matches = symbolTargets(outline, tx.path, op.symbol);
            if (matches.size() > 1) {
                r.error = "ambiguous SYMBOL '" + op.symbol + "':";
                for (const auto& candidate : matches)
                    r.error += " " + candidate.node->qualifiedName + " (line " + std::to_string(candidate.node->nameLine) + ")";
                return r;
            }
            if (matches.size() == 1) {
                s.from = matches.front().node->nameLine;
                const auto& found = *matches.front().node;
                s.to = found.bodyTo > 0 ? found.bodyTo : found.last;   // `=> value` has no body lines of its own
            } else {
                const auto declares = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> bool {
                    return std::ranges::any_of(nodes, [&](const OutlineNode& node) {
                        const bool named = node.kind == "declaration" || hasFoldableBody(node.kind);
                        return (named && (node.name == op.symbol || node.qualifiedName == op.symbol)) || self(self, node.children);
                    });
                };
                if (outline.partial || declares(declares, outline.nodes)) {
                    r.error = "cannot create SYMBOL '" + op.symbol + "': the outline is incomplete or already declares that name";
                    return r;
                }
                // A function the file does not have yet is ADDED (SYMBOL means replace or create): in C++ before the line that closes the namespace the file
                // ends with, else at the end of the file, after a blank line. Refused, a worker that needed a helper had no simple way to write it (10
                // refusals in the 35B runs of 2026-11-17).
                const int baseCount = baseLines.count();
                const int at = outline.language == "cpp" ? namespaceEnd(outline.nodes, scan::splitViews(baseText), baseCount + 1) : baseCount + 1;
                s.from = at; s.to = at - 1; s.insert = true;
                s.repl = splitLines(op.text);
                const bool blankBefore = at > 1 && trimmedEmpty(baseLines[static_cast<std::size_t>(at) - 2]);
                if (!blankBefore) s.repl.insert(s.repl.begin(), std::string{});
                if (at <= baseCount) s.repl.push_back(std::string{});
                spans.push_back(std::move(s));
                continue;
            }
        } else if (op.kind == CanvasOp::Kind::insertAfter) {
            if (op.from < 0 || (op.from > 0 && !inBase(op.from))) { r.error = "insert after line " + std::to_string(op.from) + ": the file has " + std::to_string(baseLines.count()) + " lines"; return r; }
            s.from = op.from + 1; s.to = op.from; s.insert = true;
        } else {
            if (op.from < 1 || op.to < op.from || !inBase(op.to)) { r.error = "lines " + std::to_string(op.from) + "-" + std::to_string(op.to) + ": the file has " + std::to_string(baseLines.count()) + " lines"; return r; }
            s.from = op.from; s.to = op.to;
        }
        s.repl = splitLines(op.text);
        if (op.kind == CanvasOp::Kind::replaceSymbol && !s.repl.empty()) {
            // A function written from column 0 keeps the place it replaces: it is shifted to the old one's indentation (tier 0b of 2026-11-17: a member
            // function sent unindented landed at column 0 inside its class). Indentation is meaning in Python, so this matters beyond looks.
            // The block is aligned by its CLOSING line, which a model writes consistently with the body; a first line out of step with it (the signature
            // sent from column 0, the body copied at its old indentation: tier 0 of 2026-11-17, a body pushed four columns too far) is set on its own.
            const auto indentOf = [](std::string_view l) { return std::string(l.substr(0, l.find_first_not_of(" \t"))); };
            const std::string want = indentOf(baseLines[static_cast<std::size_t>(s.from) - 1]);
            const auto first = std::ranges::find_if(s.repl, [](const std::string& l) { return !trimmedEmpty(l); });
            const auto last = std::find_if(s.repl.rbegin(), s.repl.rend(), [](const std::string& l) { return !trimmedEmpty(l); });
            if (first != s.repl.end()) {
                const std::string closing = indentOf(*last), opening = indentOf(*first);
                if (closing.size() < want.size() && want.compare(0, closing.size(), closing) == 0) {
                    const std::string extra = want.substr(closing.size());
                    for (auto& l : s.repl) if (!trimmedEmpty(l)) l = extra + l;
                }
                // the stray first line, set where the block now starts. Its own indentation is measured now: the shift above may already have moved it, and
                // cutting by the size it had before left it indented twice.
                if (opening.size() != closing.size()) *first = want + first->substr(first->find_first_not_of(" \t"));
            }
        }
        spans.push_back(std::move(s));
    }
    if (spans.size() > 1)   // stable: two insertions after the same line keep the order they were given in (and one edit needs no buffer for it)
        std::ranges::stable_sort(spans, [](const Span& a, const Span& b) { return a.from < b.from || (a.from == b.from && a.to < b.to); });
    for (std::size_t i = 1; i < spans.size(); ++i)
        if (spans[i].from <= spans[i - 1].to) { r.error = "two operations overlap at line " + std::to_string(spans[i].from); return r; }

    // 2. Rebase through the edits made since the base revision. Each logged edit is in the numbering of the revision before it, which is where our span is
    // by then: an edit wholly before the span shifts it, one wholly after leaves it, anything else touched our lines and is a conflict.
    std::size_t since = log_.size();   // the first logged edit of this file after the base, found from the newest: an edit of the current text looks at none
    for (std::size_t i = log_.size(), left = static_cast<std::size_t>(current - tx.baseRevision); left > 0 && i > 0; --i)
        if (log_[i - 1].path == tx.path) { since = i - 1; --left; }
    for (auto& s : spans) {
        const int from = s.from, to = s.to;
        for (std::size_t i = since; i < log_.size(); ++i) {
            const CanvasLogEntry& e = log_[i];
            if (e.path != tx.path || e.revision <= tx.baseRevision) continue;
            if (const auto conflict = e.rebase(s.from, s.to)) {
                r.error = "lines " + std::to_string(from) + "-" + std::to_string(to) + " were changed by " +
                          (e.by.empty() ? std::string{"another edit"} : e.by) + " in revision " + std::to_string(e.revision) +
                          " (lines " + std::to_string(conflict->from) + "-" + std::to_string(conflict->to) + "): read the current text and redo this edit";
                return r;
            }
        }
    }

    // 3. Splice the current text, all or nothing: what lies between the spans is copied in one piece, and only the new lines are handled one at a time.
    // A new line ends as the current text does at its place, whatever else the transaction changes.
    const std::string& previous = file.revisions.back();
    std::optional<Lines> rebased;
    if (tx.baseRevision != current) rebased.emplace(previous);
    Lines& lines = rebased ? *rebased : baseLines;
    int firstLine = std::numeric_limits<int>::max(), lastLine = 0, delta = 0;
    std::size_t added = 0;
    for (const Span& span : spans) {
        if (span.from < 1 || (span.to > 0 && !lines.has(static_cast<std::size_t>(span.to) - 1)) || span.to < span.from - 1) { r.error = "internal: the rebased span is outside the file"; return r; }
        for (const std::string& line : span.repl) added += line.size() + 2;
    }
    const auto startOf = [&](std::size_t line) { return lines.start(line); };
    std::string updated;
    updated.reserve(previous.size() + added);
    std::size_t done = 0;   // lines of `previous` already dealt with
    for (const Span& span : spans) {
        const auto first = static_cast<std::size_t>(span.from - 1);
        const auto nearby = lines.has(first) ? first : (first == 0 ? 0 : first - 1);
        const bool crlf = lines.has(nearby) && (lines[nearby].ends_with('\r') ||
                          (!lines.has(nearby + 1) && !previous.ends_with('\n') && nearby != 0 && lines[nearby - 1].ends_with('\r')));
        updated.append(previous, startOf(done), startOf(first) - startOf(done));
        if (!span.repl.empty() && !updated.empty() && updated.back() != '\n')   // the last line had no ending, and now needs one
            updated += crlf && updated.back() != '\r' ? "\r\n" : "\n";
        for (std::string_view line : span.repl) {
            if (line.ends_with('\r')) line.remove_suffix(1);
            updated += line;
            if (crlf) updated += '\r';
            updated += '\n';
        }
        done = static_cast<std::size_t>(span.to);
        firstLine = std::min(firstLine, span.from);
        lastLine = std::max(lastLine, span.to);
        delta += static_cast<int>(span.repl.size()) - (span.to - span.from + 1);
    }
    updated.append(previous, startOf(done));
    // A byte order mark stays at the start: replacing line 1 keeps it, and inserting before line 1 does not move it into the file.
    if (previous.starts_with(scan::kByteOrderMark) && !updated.empty() && !updated.starts_with(scan::kByteOrderMark)) {
        if (const auto moved = updated.find(scan::kByteOrderMark); moved != std::string::npos) updated.erase(moved, scan::kByteOrderMark.size());
        updated.insert(0, scan::kByteOrderMark);
    }
    if (!updated.empty() && updated.back() != '\n') updated += '\n';
    CanvasLogEntry entry{tx.path, tx.by, current + 1, tx.baseRevision, firstLine, lastLine, delta};
    if (spans.size() > 1) {
        entry.spans.reserve(spans.size());
        for (const auto& span : spans)
            entry.spans.push_back({span.from, span.to, static_cast<int>(span.repl.size()) - (span.to - span.from + 1)});
    }
    if (!updated.empty() && !previous.empty() && !previous.ends_with('\n')) {
        updated.pop_back();
        if (updated.ends_with('\r')) updated.pop_back();
    }
    file.revisions.push_back(std::move(updated));
    log_.push_back(std::move(entry));
    r.ok = true;
    r.revision = current + 1;
    return r;
}

TxResult Canvas::replaceText(const std::string& path, std::string text, const std::string& by, int baseRevision)
{
    TxResult r;
    if (path.ends_with('/')) { r.error = "cannot write folder bound '" + path + "' as a file"; return r; }
    auto it = files_.find(path);
    const int current = it == files_.end() ? 0 : static_cast<int>(it->second.revisions.size());
    if (baseRevision != current) {
        r.revision = current;
        r.error = "whole-file replacement requires the current revision of '" + path + "': shown revision " +
                  std::to_string(baseRevision) + ", current revision " + std::to_string(current);
        return r;
    }
    if (it == files_.end()) { addFile(path, std::move(text)); r.ok = true; r.revision = 1; return r; }
    const int oldCount = lineCount(it->second.revisions.back()), newCount = lineCount(text);
    it->second.revisions.push_back(std::move(text));
    log_.push_back({path, by, current + 1, current, 1, std::max(1, oldCount), newCount - oldCount, {}, true});
    r.ok = true;
    r.revision = current + 1;
    return r;
}

std::vector<std::string> Canvas::paths() const
{
    std::vector<std::string> v;
    for (const auto& [path, file] : files_) v.push_back(path);
    return v;
}

std::map<std::string, std::string> Canvas::files() const
{
    std::map<std::string, std::string> m;
    for (const auto& [path, file] : files_) m[path] = file.revisions.back();
    return m;
}

std::string Canvas::logJson() const
{
    json::Writer w;
    w.beginObject().key("files").beginObject();
    for (const auto& [path, file] : files_) w.kv(path, static_cast<int>(file.revisions.size()));
    w.endObject().key("log").beginArray();
    for (const auto& e : log_)
        w.beginObject().kv("path", e.path).kv("by", e.by).kv("revision", e.revision).kv("base", e.baseRevision).kv("from", e.from).kv("to", e.to).kv("delta", e.delta).endObject();
    w.endArray().endObject();
    return w.take();
}

TxResult Canvas::revertTo(const std::string& path, int revision, const std::string& by, int baseRevision)
{
    TxResult r;
    auto it = files_.find(path);
    if (it == files_.end() || revision < 1 || revision > static_cast<int>(it->second.revisions.size())) { r.error = "no such revision"; return r; }
    const int current = static_cast<int>(it->second.revisions.size());
    if (baseRevision != current) {
        r.revision = current;
        r.error = "a revert requires the current revision of '" + path + "': shown revision " + std::to_string(baseRevision) + ", current revision " +
                  std::to_string(current);
        return r;
    }
    const std::string old = it->second.revisions[static_cast<std::size_t>(revision) - 1];
    const int oldCount = lineCount(it->second.revisions.back()), newCount = lineCount(old);
    it->second.revisions.push_back(old);
    log_.push_back({path, by, current + 1, current, 1, std::max(1, oldCount), newCount - oldCount, {}, true});
    r.ok = true;
    r.revision = current + 1;
    return r;
}

// ---- replies as transactions -----------------------------------------------------------------------------------------------------------------------
namespace {


/// The body of a block: trailing blank lines removed and the number column stripped. A model wraps code in a markdown fence, which is dropped. In a
/// markdown file a fence is usually the text itself, so only a pair that names markdown as what it wraps is taken for the model's wrapping.
std::string blockText(std::vector<std::string> body, bool markdown)
{
    for (auto& l : body) if (!l.empty() && l.back() == '\r') l.pop_back();
    while (!body.empty() && body.back().find_first_not_of(" \t") == std::string::npos) body.pop_back();
    const bool wrapped = !markdown || (body.size() > 1 && (body.front() == "```markdown" || body.front() == "```md") && body.back() == "```");
    if (wrapped && !body.empty() && body.front().starts_with("```")) body.erase(body.begin());
    if (wrapped && !body.empty() && body.back().starts_with("```")) body.pop_back();
    while (!body.empty() && body.back().find_first_not_of(" \t") == std::string::npos) body.pop_back();
    return detail::stripRenderedNumbers(joinLines(body));
}

}  // namespace

CanvasReply parseCanvasReply(const std::string& original, const FoldEchoes& echoes,
                             const std::map<std::string, std::string>& base, const FoldEchoWindow* window)
{
    CanvasReply out;
    const auto frames = detail::frameReply(original);
    if (!frames) {
        out.error = frames.error();
        return out;
    }
    out.reads = parseReadRequests(original);
    const auto txFor = [&](const std::string& path) -> Transaction& {
        for (auto& t : out.transactions) if (t.path == path) return t;
        out.transactions.push_back({path, 0, {}, {}});
        return out.transactions.back();
    };
    for (const auto& frame : *frames) {
        const std::string head(frame.head);
        if (frame.kind == detail::ReplyKind::read) continue;
        bool whole = frame.kind == detail::ReplyKind::file;
        const std::string pathKey = whole ? head : head.substr(0, head.find_first_of(" \t"));
        if (frame.wrapped) {   // an EDIT holding a FILE block of the same path: read only where it means the same either way, the whole file
            std::istringstream address(head);
            std::string path, kind, spec, extra;
            address >> path >> kind >> spec;
            int from = 0, to = 0;
            const auto before = base.find(path);
            whole = kind.empty() || ((kind == "LINES" || kind == "LINE") && detail::parseEditAddress(kind, spec, from, to) && !(address >> extra) &&
                                     from == 1 && before != base.end() && to >= lineCount(before->second));
            if (!whole) {
                out.error = "the EDIT of '" + path + "' holds a FILE block but does not replace the whole file: put only the new lines between EDIT and END EDIT, "
                            "or write the FILE block on its own";
                return out;
            }
        }
        auto scoped = window ? window->forPath(pathKey) : FoldEchoes{};
        if (window) scoped.insert(echoes.begin(), echoes.end());
        const auto& issued = window ? scoped : echoes;
        const auto lookup = [&](const std::string& path) -> std::string_view {
            const auto found = base.find(path);
            return found == base.end() ? std::string_view{} : found->second;
        };
        if (whole) {
            if (!frame.literal && !issued.empty()) {
                const auto filtered = detail::filterReplyRows(frame.body, issued, lookup(pathKey));
                if (filtered.removed != 0) {
                    out.foldEchoesRemoved += filtered.removed;
                    out.error = "a plain FILE contains copied view rows; use a source-only body or FILE BYTES";
                    return out;
                }
            }
            if (!out.wholeFiles.try_emplace(pathKey, frame.body).second) {
                out.error = "more than one FILE block names '" + pathKey + "'";
                return out;
            }
            continue;
        }
        std::string raw(frame.body);
        if (!issued.empty()) {
            const auto filtered = detail::filterReplyRows(raw, issued, lookup(pathKey), true);
            out.foldEchoesRemoved += filtered.removed;
            if (filtered.echoOnlySection) {
                out.error = "an edit section contains only copied view rows";
                return out;
            }
            if (filtered.removed != 0) raw = filtered.text;
        }
        const bool search = detail::findReplyMarker(raw, "<<<<<<< SEARCH") != raw.npos;
        std::istringstream in(head);
        std::string path, kind, spec;
        in >> path >> kind >> spec;
        if (path.empty()) { out.error = "an EDIT block names no path"; return out; }
        if (kind.empty()) {
            if (!search) { out.error = "the EDIT of '" + path + "' names no LINES a-b, AFTER n or SYMBOL name and holds no SEARCH block"; return out; }
            out.searchEdits += "=== EDIT: " + path + " ===\n" + raw + "=== END EDIT ===\n";
            continue;
        }
        CanvasOp op;
        op.text = blockText(splitLines(replacementOfMarkedBlock(raw)), defaultLanguages().detect(path, {}) == "markdown");   // markers a worker wrapped the new text in are dropped, never written
        if (kind == "SYMBOL") {
            if (spec.empty()) { out.error = "the EDIT of '" + path + "' says SYMBOL but names no function"; return out; }
            if (op.text.empty()) { out.error = "the SYMBOL edit of '" + spec + "' is empty: give the whole function, from its signature to its last line"; return out; }
            op.kind = CanvasOp::Kind::replaceSymbol;
            op.symbol = spec;
        } else if (kind == "LINES" || kind == "LINE" || kind == "AFTER") {
            std::string extra;
            if (!detail::parseEditAddress(kind, spec, op.from, op.to) || in >> extra) {
                out.error = "invalid " + kind + " address in the EDIT of '" + path + "'";
                return out;
            }
            op.kind = kind == "AFTER" ? CanvasOp::Kind::insertAfter : CanvasOp::Kind::replaceLines;
        } else { out.error = "the EDIT of '" + path + "' has an unknown form '" + kind + "' (use LINES a-b, AFTER n or SYMBOL name)"; return out; }
        txFor(path).ops.push_back(std::move(op));
    }
    return out;
}

namespace {

/// `=== EDIT: path ===` blocks of SEARCH/REPLACE pairs split into one block per pair, so each can apply on its own. Text that is not a recognisable pair
/// (an unclosed block) is passed on whole, so `applyEdits` names what is wrong with it.
std::vector<std::string> splitSnippets(const std::string& edits)
{
    std::vector<std::string> out;
    const auto frames = detail::frameReply(edits);
    if (!frames) return {edits};
    for (const auto& frame : *frames) {
        if (frame.kind != detail::ReplyKind::edit) continue;
        const std::string head = "=== EDIT: " + std::string(frame.head) + " ===\n";
        const std::string body(frame.body);
        std::size_t b = 0;
        bool any = false;
        while (true) {
            const std::size_t s0 = detail::findReplyMarker(body, "<<<<<<< SEARCH", b);
            if (s0 == std::string::npos) break;
            const std::size_t r0 = detail::findReplyMarker(body, ">>>>>>> REPLACE", s0 + 1);
            if (r0 == std::string::npos) { out.push_back(head + body.substr(s0) + "\n=== END EDIT ===\n"); any = true; break; }
            const std::size_t r1 = r0 + std::string_view{">>>>>>> REPLACE"}.size();
            out.push_back(head + body.substr(s0, r1 - s0) + "\n=== END EDIT ===\n");
            any = true;
            b = r1;
        }
        if (!any) out.push_back(head + body + "\n=== END EDIT ===\n");
    }
    if (out.empty()) out.push_back(edits);
    return out;
}

/// The application itself, in place. All or nothing is made atomic by the caller (`applyReply` tries it and rewinds the canvas on a refusal).
std::string applyInPlace(Canvas& canvas, const CanvasReply& reply, const ApplyOptions& o, std::vector<std::string>* skipped)
{
    const auto fail = [&](const std::string& why) { if (skipped) skipped->push_back(why); return !skipped; };   // true: stop with this refusal
    std::map<std::string, int> shown;   // the revision each edited file was at when the author saw it: every operation's line numbers are in that view
    for (const Transaction& tx : reply.transactions)   // before the whole files are written: a file the reply creates was not shown
        if (canvas.has(tx.path)) shown.try_emplace(tx.path, o.baseRevision > 0 ? o.baseRevision : canvas.revision(tx.path));
    for (const auto& [path, text] : reply.wholeFiles) {
        if (!o.allowed.count(path)) { const std::string why = "'" + path + "' is not one of the files you may write"; if (fail(why)) return why; continue; }
        // A reply that says no revision was shown the files as they are.
        const int base = !canvas.has(path) ? 0 : o.baseRevision > 0 ? o.baseRevision : canvas.revision(path);
        if (const auto written = canvas.replaceText(path, text, o.by, base); !written.ok && fail(written.error))
            return written.error;
    }
    for (Transaction tx : reply.transactions) {
        std::string why;
        if (!o.allowed.count(tx.path)) why = "'" + tx.path + "' is not one of the files you may write";
        else if (!shown.count(tx.path)) why = "there is no '" + tx.path + "' yet: write it whole with === FILE: " + tx.path + " ===";
        else if (reply.wholeFiles.count(tx.path)) why = "'" + tx.path + "' is both rewritten whole and edited in one reply: use one or the other";
        if (!why.empty()) { if (fail(why)) return why; continue; }
        tx.by = o.by;
        if (!skipped) {   // all or nothing: the file's operations as one transaction
            tx.baseRevision = o.baseRevision > 0 ? o.baseRevision : canvas.revision(tx.path);
            if (const TxResult r = canvas.apply(tx); !r.ok) return tx.path + ": " + r.error;
            continue;
        }
        for (const auto& op : tx.ops) {   // partial: each operation on its own, against the revision shown (rebased over those applied before it)
            const Transaction one{tx.path, shown[tx.path], o.by, {op}};
            if (const TxResult r = canvas.apply(one); !r.ok) skipped->push_back(tx.path + ": " + r.error);
        }
    }
    const auto applySnippets = [&](const std::string& edits) {
        auto edited = detail::applyEditsFrom(edits, [&](const std::string& path) { return canvas.has(path) ? &canvas.text(path) : nullptr; }, o.allowed);
        if (!edited) return edited.error();
        for (auto& [path, text] : *edited)
            if (canvas.text(path) != text) (void)canvas.replaceText(path, std::move(text), o.by, canvas.revision(path));
        return std::string{};
    };
    if (!reply.searchEdits.empty()) {
        if (!skipped) { if (std::string err = applySnippets(reply.searchEdits); !err.empty()) return err; }
        else for (const auto& one : splitSnippets(reply.searchEdits)) if (std::string err = applySnippets(one); !err.empty()) skipped->push_back(err);
    }
    return {};
}

}  // namespace

std::expected<ReplyApplied, std::string> applyReply(Canvas& canvas, const CanvasReply& reply, const ApplyOptions& options)
{
    if (!reply.error.empty()) return std::unexpected(reply.error);
    ReplyApplied out;
    out.foldEchoesRemoved = reply.foldEchoesRemoved;
    if (options.partial) {
        if (std::string err = applyInPlace(canvas, reply, options, &out.skipped); !err.empty()) return std::unexpected(err);
        return out;
    }
    CanvasTrial trial(canvas);   // all or nothing: a refusal must leave the canvas exactly as it was, whole files written before it included
    if (std::string err = applyInPlace(canvas, reply, options, nullptr); !err.empty()) return std::unexpected(err);
    trial.keep();
    return out;
}

std::expected<std::map<std::string, std::string>, std::string> applyReplyText(const std::string& reply, const std::map<std::string, std::string>& files,
                                                                             const std::set<std::string>& allowed, const std::string& by, const FoldEchoes& echoes)
{
    Canvas canvas;
    for (const auto& [path, text] : files) canvas.addFile(path, text);
    const CanvasReply parsed = parseCanvasReply(reply, echoes, files);
    if (parsed.error.empty() && !parsed.hasEdits()) return std::unexpected(std::string{"the reply holds no edit blocks"});
    if (auto r = applyReply(canvas, parsed, {allowed, by, false}); !r) return std::unexpected(r.error());
    return canvas.files();
}

}  // namespace sub0canvas

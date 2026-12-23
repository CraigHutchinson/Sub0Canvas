// The canvas against an independent model (docs/REQUIREMENTS.md, R-CAN-1 to R-CAN-5): random sequences of transactions, stale transactions, malformed
// ones and reverts, checked after every step. The model restates the canvas's rules from the requirements, not from its code, so the canvas may be
// rewritten freely as long as it still agrees. First written as Sub0Squad's `canvasModelCheck` (test_blocks, block 5); it uses only the library's API,
// so it lives with the library.
#include "sub0canvas/canvas_source.hpp"
#include "sub0canvas/outline.hpp"
#include "sub0platform/testing/check.hpp"
#include "sub0canvas/canvas.hpp"
#include "bench/rng.hpp"
#include "scan.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

using namespace sub0canvas;
using testsupport::joinLines;
using testsupport::splitLines;

namespace {

struct ModelOp
{
    CanvasOp::Kind kind;
    int from, to;
    std::vector<std::string> text;
};   // replaceLines [from,to], or insertAfter from

/// The independent model: operations in the numbering of the base, applied together from the bottom up. False when one is out of range or two touch
/// the same place (R-CAN-1: all or nothing; R-CAN-3: overlapping operations are refused).
bool modelApply(std::vector<std::string>& lines, const std::vector<ModelOp>& ops)
{
    const int n = static_cast<int>(lines.size());
    struct Span { int lo, hi; std::vector<std::string> text; };   // replaces the half-open 0-based range [lo, hi)
    std::vector<Span> spans;
    for (const auto& op : ops) {
        if (op.kind == CanvasOp::Kind::insertAfter) {
            if (op.from < 0 || op.from > n) return false;
            spans.push_back({op.from, op.from, op.text});
        } else {
            if (op.from < 1 || op.to < op.from || op.to > n) return false;
            spans.push_back({op.from - 1, op.to, op.text});
        }
    }
    std::ranges::stable_sort(spans, [](const Span& a, const Span& b) { return a.lo < b.lo || (a.lo == b.lo && a.hi < b.hi); });
    for (std::size_t i = 1; i < spans.size(); ++i) {
        const bool prevInsert = spans[i - 1].lo == spans[i - 1].hi;
        const int prevEnd = prevInsert ? spans[i - 1].lo : spans[i - 1].hi;   // 1-based last line touched (an insertion "touches" up to lo)
        if (spans[i].lo + 1 <= prevEnd) return false;
    }
    for (auto it = spans.rbegin(); it != spans.rend(); ++it) {
        lines.erase(lines.begin() + it->lo, lines.begin() + it->hi);
        lines.insert(lines.begin() + it->lo, it->text.begin(), it->text.end());
    }
    return true;
}

Transaction toTransaction(const std::string& path, int base, const std::vector<ModelOp>& ops)
{
    Transaction tx{path, base, "model", {}};
    for (const auto& op : ops) tx.ops.push_back({op.kind, op.from, op.kind == CanvasOp::Kind::insertAfter ? 0 : op.to, {}, joinLines(op.text)});
    return tx;
}

std::string toReply(const std::string& path, const std::vector<ModelOp>& ops)
{
    std::string r;
    for (const auto& op : ops) {
        r += "=== EDIT: " + path + (op.kind == CanvasOp::Kind::insertAfter ? " AFTER " + std::to_string(op.from) : " LINES " + std::to_string(op.from) + "-" + std::to_string(op.to)) + " ===\n";
        r += joinLines(op.text) + "=== END EDIT ===\n";
    }
    return r;
}

struct ModelCheck { int cases = 0, steps = 0, failures = 0; std::string firstFailure; };

ModelCheck check(int cases, unsigned seed)
{
    ModelCheck out;
    sub0canvas::rng::SplitMix64 rng(seed);   // bench/rng.hpp: the same sequence on every standard library, one draw per statement
    const auto pick = [&](int lo, int hi) { return lo + static_cast<int>(rng.below(static_cast<std::size_t>(hi - lo + 1))); };
    int label = 0;
    const auto fresh = [&](int n) { std::vector<std::string> v; for (int i = 0; i < n; ++i) v.push_back("line " + std::to_string(++label)); return v; };
    const auto randomOps = [&](int count, int lineCount) {
        std::vector<ModelOp> ops;
        for (int i = 0; i < count; ++i) {
            if (pick(0, 3) == 0) {
                const int after = pick(0, lineCount);
                const int count = pick(1, 3);
                ops.push_back({CanvasOp::Kind::insertAfter, after, 0, fresh(count)});
            }
            else {
                const int a = pick(1, std::max(1, lineCount));
                const int span = pick(0, 3);
                const int b = std::min(lineCount, a + span);
                const int count = pick(0, 3);
                ops.push_back({CanvasOp::Kind::replaceLines, a, std::max(a, b), fresh(count)});
            }
        }
        return ops;
    };
    const auto fail = [&](int c, int step, const std::string& what) {
        ++out.failures;
        if (out.firstFailure.empty()) out.firstFailure = "case " + std::to_string(c) + " (seed " + std::to_string(seed) + "), step " + std::to_string(step) + ": " + what;
    };
    for (int c = 0; c < cases; ++c) {
        ++out.cases;
        const std::string path = "f.txt";
        Canvas canvas;
        std::vector<std::vector<std::string>> history = {fresh(pick(4, 30))};   // history[i] is the model's text at revision i + 1
        canvas.addFile(path, joinLines(history[0]));
        const int steps = pick(3, 9);
        bool bad = false;
        for (int s = 0; s < steps && !bad; ++s) {
            ++out.steps;
            const int current = static_cast<int>(history.size());
            const int kind = pick(0, 9);
            if (kind == 0 && current > 1) {   // R-CAN-5: restore an earlier revision as a new one
                const int to = pick(1, current - 1);
                const TxResult r = canvas.revertTo(path, to, "model", canvas.revision(path));
                history.push_back(history[static_cast<std::size_t>(to) - 1]);
                if (!r.ok || r.revision != current + 1) { fail(c, s, "revert was refused"); bad = true; }
            } else if (kind == 1 && current > 1) {
                // R-CAN-4: a STALE transaction, made against the previous revision: rebased when it does not touch what changed since (every line it
                // wrote is present, in order), otherwise refused with nothing changed.
                const auto ops = randomOps(pick(1, 2), static_cast<int>(history[static_cast<std::size_t>(current) - 2].size()));
                const TxResult r = canvas.apply(toTransaction(path, current - 1, ops));
                if (r.ok) {
                    const auto now = splitLines(canvas.text(path));
                    std::vector<std::string> wrote;
                    auto sorted = ops;
                    // The order the text takes is by the 0-based start of each span, then its end (modelApply's order): `AFTER 22` starts at 22 but `LINES 22` at 21,
                    // so sorting by `from` alone left that tie to std::sort (a sequence from a new generator found it).
                    const auto spanOf = [](const ModelOp& o) {
                        return o.kind == CanvasOp::Kind::insertAfter ? std::pair{o.from, o.from} : std::pair{o.from - 1, o.to};
                    };
                    std::ranges::stable_sort(sorted, [&](const ModelOp& a, const ModelOp& b) { return spanOf(a) < spanOf(b); });
                    for (const auto& op : sorted) wrote.insert(wrote.end(), op.text.begin(), op.text.end());
                    std::size_t at = 0;
                    for (const auto& l : now) if (at < wrote.size() && l == wrote[at]) ++at;
                    if (at != wrote.size()) { fail(c, s, "a rebased transaction lost lines it wrote"); bad = true; }
                    history.push_back(now);
                } else if (canvas.text(path) != joinLines(history.back()) || canvas.revision(path) != current) {
                    fail(c, s, "a refused stale transaction changed the file");
                    bad = true;
                }
            } else if (kind == 2) {   // R-CAN-1: out of range: refused whole even though its first operation is valid
                auto ops = randomOps(1, static_cast<int>(history.back().size()));
                ops.push_back({CanvasOp::Kind::replaceLines, static_cast<int>(history.back().size()) + 2, static_cast<int>(history.back().size()) + 3, fresh(1)});
                const TxResult r = canvas.apply(toTransaction(path, current, ops));
                if (r.ok || canvas.text(path) != joinLines(history.back()) || canvas.revision(path) != current) { fail(c, s, "an out-of-range transaction was not refused whole"); bad = true; }
            } else {   // up to date, one to three operations; half go through the reply text (R-EDIT-1: the reply form means the same transaction)
                const auto ops = randomOps(pick(1, 3), static_cast<int>(history.back().size()));
                auto model = history.back();
                const bool valid = modelApply(model, ops);
                Transaction tx = toTransaction(path, current, ops);
                if (pick(0, 1) == 0) {
                    const CanvasReply parsed = parseCanvasReply(toReply(path, ops));
                    if (!parsed.error.empty() || parsed.transactions.size() != 1) { fail(c, s, "the reply form did not parse: " + parsed.error); bad = true; break; }
                    tx = parsed.transactions[0];
                    tx.baseRevision = current;
                }
                const TxResult r = canvas.apply(tx);
                if (r.ok != valid) { fail(c, s, std::string{"the canvas "} + (r.ok ? "accepted" : "refused (" + r.error + ")") + " what the model " + (valid ? "accepts" : "refuses")); bad = true; }
                else if (valid) { history.push_back(model); if (canvas.text(path) != joinLines(model)) { fail(c, s, "the text differs from the model"); bad = true; } }
                else if (canvas.text(path) != joinLines(history.back()) || canvas.revision(path) != current) { fail(c, s, "a refused transaction changed the file"); bad = true; }
            }
            if (!bad && (canvas.revision(path) != static_cast<int>(history.size()) || canvas.text(path) != joinLines(history.back()))) { fail(c, s, "revision count or text out of step with the model"); bad = true; }
        }
        for (std::size_t i = 0; i < history.size() && !bad; ++i)   // R-CAN-5: every revision is kept
            if (canvas.textAt(path, static_cast<int>(i) + 1) != joinLines(history[i])) { fail(c, steps, "revision " + std::to_string(i + 1) + " is not retrievable"); bad = true; }
    }
    return out;
}

}  // namespace

/// The edit as lines say it: split, replace the spans from the bottom up, join, keep a missing final newline missing; CR where the neighbouring line has it.
std::string editedByLines(const std::string& previous, const std::vector<CanvasOp>& ops)   // ops sorted, not overlapping, in range
{
    const auto original = sub0canvas::scan::splitLines(previous);   // line endings are read here, never from what another op wrote
    auto lines = original;
    const std::size_t count = original.size();
    if (count > 1 && !previous.ends_with('\n') && original[count - 2].ends_with('\r') && !lines.back().ends_with('\r'))
        lines.back() += '\r';   // the unterminated last line of a CRLF file; taken off again below if it stays last
    for (auto op = ops.rbegin(); op != ops.rend(); ++op) {
        const bool insert = op->kind == CanvasOp::Kind::insertAfter;
        const std::size_t first = static_cast<std::size_t>(insert ? op->from : op->from - 1);
        const std::size_t end = static_cast<std::size_t>(insert ? op->from : op->to);
        const std::size_t nearby = first < count ? first : (first == 0 ? 0 : first - 1);
        const bool crlf = nearby < count && (original[nearby].ends_with('\r') ||
                          (nearby + 1 == count && !previous.ends_with('\n') && nearby != 0 && original[nearby - 1].ends_with('\r')));
        auto with = sub0canvas::scan::splitLines(op->text);
        for (auto& line : with) {
            if (line.ends_with('\r')) line.pop_back();
            if (crlf) line += '\r';
        }
        lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(first), lines.begin() + static_cast<std::ptrdiff_t>(end));
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(first), with.begin(), with.end());
    }
    auto out = sub0canvas::scan::joinLines(lines);
    if (!out.empty() && !previous.empty() && !previous.ends_with('\n')) {
        out.pop_back();
        if (out.ends_with('\r')) out.pop_back();
    }
    return out;
}

void checkEditsAgainstLines()
{
    std::uint32_t state = 20261208;
    const auto pick = [&](std::uint32_t n) { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return static_cast<int>(state % n); };
    const char* const pieces[] = {"a", "", "  b", "c\r", "\r", "dd"};
    const auto textOf = [&](int count, bool final) {
        std::string out;
        for (int i = 0; i < count; ++i) out += std::string(pieces[pick(6)]) + (i + 1 < count || final ? "\n" : "");
        return out;
    };
    int differing = 0;
    for (int run = 0; run < 20000; ++run) {
        const std::string before = textOf(pick(6), pick(2) == 0);
        const int count = static_cast<int>(sub0canvas::scan::splitLines(before).size());
        std::vector<CanvasOp> ops;
        for (int line = 0; line <= count && ops.size() < 3; ++line) {
            const int what = pick(5);
            if (what == 0) ops.push_back({CanvasOp::Kind::insertAfter, line, 0, {}, textOf(1 + pick(2), true)});
            else if (what == 1 && line < count) {
                const int to = std::min(count, line + 1 + pick(2));
                ops.push_back({CanvasOp::Kind::replaceLines, line + 1, to, {}, textOf(pick(3), pick(2) == 0)});
                line = to;
            }
        }
        if (ops.empty()) continue;
        Canvas canvas;
        canvas.addFile("a.txt", before);
        const TxResult done = canvas.apply({"a.txt", 1, "w", ops});
        if (!done.ok || canvas.text("a.txt") != editedByLines(before, ops)) ++differing;
    }
    CHECK_EQ(differing, 0);

    Canvas dos;   // a CRLF file stays CRLF: several insertions near an unterminated last line
    dos.addFile("a.txt", "a\r\nb\r\nc");
    CHECK(dos.apply({"a.txt", 1, "w", {{CanvasOp::Kind::insertAfter, 2, 0, {}, "x\n"}, {CanvasOp::Kind::insertAfter, 3, 0, {}, "y\n"}}}).ok);
    CHECK_EQ(dos.text("a.txt"), std::string("a\r\nb\r\nx\r\nc\r\ny"));
}

int main()
{
    checkEditsAgainstLines();
    {   // rewind returns to a mark: later revisions, log entries and files are gone, marks nest, and the canvas goes on as before
        Canvas canvas;
        canvas.addFile("a.cpp", "a\nb\n");
        CHECK(canvas.replaceText("a.cpp", "c\n", "one", canvas.revision("a.cpp")).ok);
        const std::string logBefore = canvas.logJson();
        const Canvas::Mark outer = canvas.mark();
        CHECK(canvas.replaceText("new.cpp", "n\n", "two", canvas.revision("new.cpp")).ok);
        const Canvas::Mark inner = canvas.mark();
        CHECK(canvas.replaceText("new.cpp", "m\n", "two", canvas.revision("new.cpp")).ok);
        const std::string kept = canvas.textId("new.cpp", 2);
        CHECK(!canvas.replaceText("a.cpp", "stale\n", "two", canvas.revision("a.cpp") - 1).ok);   // a whole text names the revision it was shown
        CHECK(!canvas.replaceText("a.cpp", "stale\n", "two", 0).ok && !canvas.revertTo("a.cpp", 1, "two", 0).ok);
        CHECK(canvas.replaceText("a.cpp", "d\n", "two", canvas.revision("a.cpp")).ok);
        canvas.rewind(inner);
        CHECK(canvas.text("new.cpp") == "n\n" && canvas.revision("new.cpp") == 1 && canvas.text("a.cpp") == "c\n");
        CHECK(canvas.replaceText("new.cpp", "o\n", "two", canvas.revision("new.cpp")).ok);
        CHECK(canvas.textId("new.cpp", 2) != kept);   // the id of a dropped revision is not kept for the next one
        canvas.rewind(outer);
        CHECK(!canvas.has("new.cpp"));
        CHECK_EQ(canvas.logJson(), logBefore);
        CHECK(canvas.apply({"a.cpp", 2, "one", {{CanvasOp::Kind::insertAfter, 1, 1, {}, "x\n"}}}).ok);
        CHECK_EQ(canvas.text("a.cpp"), std::string("c\nx\n"));
    }
    {   // E8: a whole-file revert conflicts with a stale insertion at either edge.
        for (const int line : {0, 2}) {
            Canvas canvas;
            canvas.addFile("a.cpp", "a\nb\n");
            CHECK(canvas.replaceText("a.cpp", "c\nd\n", "other", canvas.revision("a.cpp")).ok);
            CHECK(canvas.revertTo("a.cpp", 1, "owner", canvas.revision("a.cpp")).ok);
            const auto stale = canvas.apply({"a.cpp", 2, "writer", {
                {CanvasOp::Kind::insertAfter, line, line, {}, "inserted\n"}}});
            CHECK(!stale.ok && stale.error.contains("revision 3") && canvas.text("a.cpp") == "a\nb\n");
        }
    }
    {   // scan::findText and countNewlines answer as the standard library does: over short alphabets, where needles recur and overlap, and over lengths
        // around the counter's block.
        std::uint32_t state = 1;
        const auto pick = [&](std::size_t bound) {
            state = state * 1103515245u + 12345u;
            return static_cast<std::size_t>(state >> 16) % bound;
        };
        const std::string_view alphabet = " \tae\n;x1{";
        for (int trial = 0; trial < 4000; ++trial) {
            std::string text;
            for (std::size_t i = pick(trial % 8 == 0 ? 900 : 40); i > 0; --i) text += alphabet[pick(1 + static_cast<std::size_t>(trial) % alphabet.size())];
            std::string needle = text.substr(pick(text.size() + 1), pick(8));
            if (trial % 5 == 0) needle += alphabet[pick(alphabet.size())];
            const std::size_t from = pick(text.size() + 3);
            CHECK_EQ(sub0canvas::scan::findText(text, needle, from), std::string_view{text}.find(needle, from));
            CHECK_EQ(sub0canvas::scan::countNewlines(text), static_cast<std::size_t>(std::ranges::count(text, '\n')));
        }
        for (const std::size_t size : {std::size_t{191}, std::size_t{192}, std::size_t{193}, std::size_t{384}, std::size_t{10000}})
            CHECK_EQ(sub0canvas::scan::countNewlines(std::string(size, '\n')), size);
    }
    {   // scan::splitLines and joinLines agree with the getline reading on the edge texts: empty, one newline, a blank last line, no final newline, a CR
        for (const std::string& text : {std::string{}, std::string{"\n"}, std::string{"a\n\n"}, std::string{"a\nb"}, std::string{"a\nb\n"}, std::string{"a\r\nb"}, std::string{"\n\n\nx"}}) {
            const auto viaScan = sub0canvas::scan::splitLines(text);
            const auto viaGetline = testsupport::splitLines(text);
            CHECK(viaScan == viaGetline);
            CHECK_EQ(sub0canvas::scan::joinLines(viaScan), testsupport::joinLines(viaGetline));
        }
        CHECK(sub0canvas::scan::splitLines("").empty());
        CHECK_EQ(sub0canvas::scan::splitLines("\n").size(), std::size_t{1});
        CHECK_EQ(sub0canvas::scan::splitLines("a\n\n").size(), std::size_t{2});
        CHECK_EQ(sub0canvas::scan::joinLines({}), std::string{});
    }
    for (const auto& [cases, seed] : {std::pair{1000, 20261112u}, std::pair{200, 7u}}) {
        const ModelCheck m = check(cases, seed);
        if (m.failures) std::fprintf(stderr, "canvas model: %s\n", m.firstFailure.c_str());
        CHECK_EQ(m.cases, cases);
        CHECK_EQ(m.failures, 0);
        CHECK(m.steps > 3 * cases);
    }
    {   // R-CAN-4 through applyReply (ApplyOptions::baseRevision): a reply written against an older revision is rebased where its lines do not overlap
        // what changed since, and refused naming who changed them where they do, exactly as the canvas rules for one transaction; in either mode.
        const std::string base = "a\nb\nc\nd\n";
        for (const bool partial : {false, true}) {
            Canvas canvas;
            canvas.addFile("f.txt", base);
            const CanvasReply first = parseCanvasReply("=== EDIT: f.txt LINES 1 ===\nA\n=== END EDIT ===\n");
            CHECK(applyReply(canvas, first, {{"f.txt"}, "alice", partial, 0}).has_value());   // revision 2 changes line 1 only
            // bob was shown revision 1 and edits line 4: no overlap, so it lands on revision 3, with line 4 still line 4.
            const CanvasReply other = parseCanvasReply("=== EDIT: f.txt LINES 4 ===\nD\n=== END EDIT ===\n");
            const auto rebased = applyReply(canvas, other, {{"f.txt"}, "bob", partial, 1});
            CHECK(rebased.has_value() && (!rebased || rebased->skipped.empty()));
            CHECK(canvas.text("f.txt") == "A\nb\nc\nD\n" && canvas.revision("f.txt") == 3);
            // bob edits line 1 from the same stale view: refused, and the canvas stays as it was.
            const CanvasReply clash = parseCanvasReply("=== EDIT: f.txt LINES 1 ===\nX\n=== END EDIT ===\n");
            const auto refused = applyReply(canvas, clash, {{"f.txt"}, "bob", partial, 1});
            const std::string why = !refused ? refused.error() : refused->skipped.empty() ? std::string{} : refused->skipped.front();
            CHECK(why.contains("changed by alice in revision 2"));
            CHECK(canvas.text("f.txt") == "A\nb\nc\nD\n" && canvas.revision("f.txt") == 3);
            // Without a base the same reply is made against the current text and simply applies; a base that does not exist is refused.
            const auto current = applyReply(canvas, clash, {{"f.txt"}, "bob", partial, 0});
            CHECK(current.has_value() && canvas.text("f.txt") == "X\nb\nc\nD\n");
            const auto missing = applyReply(canvas, clash, {{"f.txt"}, "bob", partial, 9});
            const std::string gone = !missing ? missing.error() : missing->skipped.empty() ? std::string{} : missing->skipped.front();
            CHECK(gone.contains("base revision 9 does not exist"));
        }
    }
    {   // A canvas is a document source: a project view folds its files where they are, a pinned one holds them as later edits land.
        Canvas canvas;
        canvas.addFile("src/a.py", "def a():\n    return 1\n");
        const CanvasSource tip(canvas), pinned(canvas, CanvasSource::pinsAtTip(canvas), "p1");
        CHECK(canvas.replaceText("src/a.py", "def a():\n    return 2\n", "w", canvas.revision("src/a.py")).ok);
        canvas.addFile("src/b.py", "x = 1\n");
        const FoldSpec open{FoldLevel::full, {{"src/a.py", "", FoldRequestKind::detail, FoldLevel::full}}};
        const auto now = renderFoldView(foldProject(tip, "worktree", "", open).view);
        const auto then = renderFoldView(foldProject(pinned, "p1", "", open).view);
        CHECK(now.contains("return 2") && now.contains("src/b.py") && then.contains("return 1") && !then.contains("src/b.py"));
        const auto read = pinned.read({{"p1", "src/b.py"}, {"other", "src/a.py"}});
        CHECK(read[0].presence == Presence::absent && read[1].presence == Presence::unknown);
    }
    return finish();
}

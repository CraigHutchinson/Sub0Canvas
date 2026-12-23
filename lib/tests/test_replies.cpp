// Recorded replies (docs/REQUIREMENTS.md R-EDIT-7, R-EDIT-8, R-CAN-1): every reply shape seen on real runs, with the files before and the outcome that
// must follow (fixtures/replies, format in its README), applied the way an agent applies a reply: continuations joined (turn control), the reply parsed
// and applied all or nothing. Moved from Sub0Squad's test_blocks (block 1) with `applyReply` itself, 2026-11-18; the runner is restated here from the
// case format, and the cases are unchanged. argv[1] is the fixture directory.
#include "sub0platform/testing/check.hpp"
#include "sub0canvas/canvas.hpp"
#include "sub0canvas/edits.hpp"
#include "sub0canvas/reply_forms.hpp"
#include "sub0canvas/turn_control.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace sub0canvas;
using testsupport::slurpLf;
using testsupport::splitLines;

namespace {

struct ReplyCase
{
    std::string name;
    std::map<std::string, std::string> base, want;
    std::vector<std::string> replies;
    std::string expectError;          // non-empty: refused with a message containing this, and nothing changes
    int expectReads = -1;             // >= 0: only read requests, this many
    bool classic = false;             // the classic applier (`applyEdits`) must agree
    std::vector<std::string> allowed; // default: the paths of base and want
};

bool parseReplyCase(const std::string& text, ReplyCase& c, std::string& error)
{
    c = {};
    std::string kind, arg, body;
    bool inSection = false;
    const auto close = [&] {
        if (!inSection) return;
        if (kind == "base") c.base[arg] = body;
        else if (kind == "want") c.want[arg] = body;
        else if (kind == "reply") {
            if (!body.empty()) body.pop_back();
            if (arg == "cut" && !body.empty() && body.back() == '\\') body.pop_back();
            c.replies.push_back(body);
        }
        body.clear();
    };
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with("--- ")) {
            close();
            std::istringstream h(line.substr(4));
            kind.clear();
            arg.clear();
            h >> kind >> arg;
            if (kind != "base" && kind != "want" && kind != "reply") { error = "unknown section '" + kind + "'"; return false; }
            if (kind != "reply" && arg.empty()) { error = "a " + kind + " section names no path"; return false; }
            inSection = true;
            continue;
        }
        if (!inSection) {
            if (!line.starts_with("# ")) continue;
            const auto colon = line.find(": ");
            if (colon == std::string::npos) continue;
            const std::string key = line.substr(2, colon - 2), value = line.substr(colon + 2);
            if (key == "name") c.name = value;
            else if (key == "expect-error") c.expectError = value;
            else if (key == "expect-reads") c.expectReads = std::atoi(value.c_str());
            else if (key == "classic") c.classic = value == "yes";
            else if (key == "allowed") { std::istringstream a(value); for (std::string p; a >> p;) c.allowed.push_back(p); }
            continue;
        }
        body += line + "\n";
    }
    close();
    if (c.replies.empty()) { error = "the case has no reply"; return false; }
    if (c.expectError.empty() && c.expectReads < 0 && c.want.empty()) { error = "the case states no outcome (want, expect-error or expect-reads)"; return false; }
    return true;
}

/// "" when the case's outcome follows, else what went wrong.
std::string runReplyCase(const ReplyCase& c)
{
    std::set<std::string> allowed(c.allowed.begin(), c.allowed.end());
    if (allowed.empty()) {
        for (const auto& [p, t] : c.base) allowed.insert(p);
        for (const auto& [p, t] : c.want) allowed.insert(p);
    }
    std::string text;
    for (std::size_t i = 0; i < c.replies.size(); ++i) text = i == 0 ? c.replies[i] : joinContinuation(text, c.replies[i]);
    Canvas canvas;
    for (const auto& [p, t] : c.base) canvas.addFile(p, t);
    const CanvasReply parsed = parseCanvasReply(text, {}, c.base);   // as applyReplyText does: a reply is read against the files it is about
    if (c.expectReads >= 0) {
        if (parsed.hasEdits()) return "expected only read requests, but the reply holds an edit";
        if (static_cast<int>(parsed.reads.size()) != c.expectReads) return "expected " + std::to_string(c.expectReads) + " read request(s), found " + std::to_string(parsed.reads.size());
        return {};
    }
    const auto before = canvas.files();
    std::string refusal;
    if (parsed.hasEdits() || !parsed.error.empty()) {
        if (auto r = applyReply(canvas, parsed, {allowed, "case", false}); !r) refusal = r.error();
    } else {
        refusal = "the reply holds no edit";
    }
    if (!c.expectError.empty()) {
        if (refusal.empty()) return "expected a refusal containing '" + c.expectError + "', but the reply applied";
        if (!refusal.contains(c.expectError)) return "refused with '" + refusal + "', expected a message containing '" + c.expectError + "'";
        if (canvas.files() != before) return "refused, but the canvas changed";   // R-CAN-1: now checked on the canvas itself, not on a scratch copy
        return {};
    }
    if (!refusal.empty()) return "refused: " + refusal;
    for (const auto& [p, want] : c.want) {
        if (!canvas.has(p)) return "'" + p + "' was not written";
        if (canvas.text(p) != want) {
            const auto a = splitLines(canvas.text(p)), b = splitLines(want);
            std::size_t i = 0;
            while (i < a.size() && i < b.size() && a[i] == b[i]) ++i;
            return "'" + p + "' differs from the intended text at line " + std::to_string(i + 1) + ": got '" + (i < a.size() ? a[i] : std::string{"<end>"}) + "', want '" +
                   (i < b.size() ? b[i] : std::string{"<end>"}) + "'";
        }
    }
    if (c.classic) {
        const auto classic = applyEdits(text, c.base, allowed);
        if (!classic) return "the classic applier refused it: " + classic.error();
        for (const auto& [p, want] : c.want)
            if (classic->count(p) == 0 || classic->at(p) != want) return "the classic applier gives a different '" + p + "'";
    }
    return {};
}

}  // namespace

/// Every form a model is taught (reply_forms.hpp), with its placeholders filled in, is read by the parser and changes the file as the form says.
static void taughtForms()
{
    const auto filled = [](std::string_view form, std::initializer_list<std::pair<std::string_view, std::string_view>> values) {
        std::string out{form};
        for (const auto& [name, value] : values) {
            const auto at = out.find(name);
            CHECK(at != std::string::npos);
            if (at != std::string::npos) out.replace(at, name.size(), value);
        }
        return out;
    };
    const std::map<std::string, std::string> files{{"a.cpp", "int f() {\n    return 1;\n}\n"}};
    const std::set<std::string> allowed{"a.cpp"};

    const auto replaced = applyEdits(filled(reply_forms::kSearchReplace, {{"<path>", "a.cpp"}, {"<a few lines copied exactly from the file, without the line numbers>", "    return 1;"}, {"<what replaces them>", "    return 2;"}}), files, allowed);
    CHECK(replaced.has_value() && replaced->at("a.cpp") == "int f() {\n    return 2;\n}\n");

    const CanvasReply symbol = parseCanvasReply(filled(reply_forms::kSymbol, {{"<path>", "a.cpp"}, {"<function name>", "f"}, {"<the whole function, from its signature to its last line>", "int f() {\n    return 3;\n}"}}));
    CHECK(symbol.error.empty() && symbol.transactions.size() == 1);

    const CanvasReply whole = parseCanvasReply(filled(reply_forms::kFile, {{"<path>", "a.cpp"}, {"<file content>", "int g();"}}));
    CHECK(whole.error.empty() && whole.wholeFiles.contains("a.cpp") && whole.wholeFiles.at("a.cpp") == "int g();\n");

    std::string until = filled(reply_forms::kFileUntil, {{"<path>", "a.cpp"}, {"<file content>", "=== END FILE ==="}});
    const CanvasReply literal = parseCanvasReply(until);
    CHECK(literal.error.empty() && literal.wholeFiles.contains("a.cpp") && literal.wholeFiles.at("a.cpp") == "=== END FILE ===\n");
}

int main(int argc, char** argv)
{
    if (argc < 2) { std::fprintf(stderr, "usage: test_replies <fixtures/replies>\n"); return 2; }
    taughtForms();
    {   // E5: a whole-file reply is pinned and line terminators are payload bytes.
        Canvas canvas;
        canvas.addFile("a.cpp", "original\n");
        CHECK(canvas.replaceText("a.cpp", "latest\n", "other", canvas.revision("a.cpp")).ok);
        const auto stale = parseCanvasReply("=== FILE: a.cpp ===\nold text\n=== END FILE ===\n");
        const auto refused = applyReply(canvas, stale, {{"a.cpp"}, "writer", false, 1});
        CHECK(!refused && refused.error().contains("revision 2"));
        CHECK(canvas.text("a.cpp") == "latest\n");
        const auto literal = parseCanvasReply("=== FILE: a.cpp BYTES 4 ===\na\r\nb\n=== END FILE ===\n");
        CHECK(applyReply(canvas, literal, {{"a.cpp"}, "writer", false, canvas.revision("a.cpp")}));
        CHECK(canvas.text("a.cpp") == "a\r\nb");
    }
    {   // E1: a length-framed file treats every byte as data, even coherent-looking controls.
        const std::string payload = "note\r\n=== END FILE ===\n=== EDIT: other.cpp LINES 1 ===\n"
                                    "unexpected\n=== END EDIT ===\n=== READ: other.cpp ===\n<<<<<<< SEARCH\n"
                                    "      ! I1 warning printable";
        const std::string text = "=== FILE: docs.txt BYTES " + std::to_string(payload.size()) + " ===\n" +
                                 payload + "\n=== END FILE ===\n";
        const FoldEchoes echoes{"      ! I1 warning printable"};
        const auto framed = parseCanvasReply(text, echoes);
        CHECK(framed.error.empty() && framed.transactions.empty() && framed.reads.empty());
        CHECK(framed.wholeFiles.size() == 1 && framed.wholeFiles.begin()->second == payload);
        const auto plain = parseCanvasReply("=== FILE: docs.txt ===\n" + payload + "\n=== END FILE ===\n");
        CHECK(!plain.error.empty());
        CHECK(!parseCanvasReply("=== FILE: docs.txt BYTES 999 ===\ntoo short\n=== END FILE ===\n").error.empty());
        CHECK(!parseCanvasReply("=== FILE: docs.txt ===\nline\n=== READ: other.cpp ===\n").error.empty());
        CHECK(parseReadRequests("prose mentioning === READ: other.cpp ===\n").empty());
        const std::string delimited = "=== FILE: docs.txt UNTIL doc_end ===\n" + payload +
                                      "\n=== END FILE doc_end ===\n=== FILE: another.txt ===\nsecond\n=== END FILE ===\n";
        const auto multiple = parseCanvasReply(delimited, echoes);
        CHECK(multiple.error.empty() && multiple.transactions.empty() && multiple.reads.empty());
        CHECK(multiple.wholeFiles.size() == 2 && multiple.wholeFiles.at("docs.txt") == payload + "\n");
        CHECK(!parseCanvasReply("=== FILE: docs.txt UNTIL abc ===\nbody\n=== END FILE abc2 ===\n").error.empty());
        const auto empty = parseCanvasReply("=== FILE: empty.txt BYTES 0 ===\n=== END FILE ===\n");
        CHECK(empty.error.empty() && empty.wholeFiles.contains("empty.txt") && empty.wholeFiles.at("empty.txt").empty());
        CHECK(!parseCanvasReply("=== FILE: docs.txt BYTES ===\n=== END FILE ===\n").error.empty());
        CHECK(!parseCanvasReply("=== FILE: docs.txt ===\n      ! I1 warning printable\n=== END FILE ===\n", echoes).error.empty());
        Canvas canvas;
        canvas.addFile("other.cpp", "original\n");
        const auto bad = parseCanvasReply("=== EDIT: other.cpp LINE 1 ===\nchanged\n=== END EDIT ===\n"
                                          "=== FILE: docs.txt ===\n" + payload + "\n=== END FILE ===\n");
        CHECK(!applyReply(canvas, bad, {{"other.cpp", "docs.txt"}, "case", true}));
        CHECK(canvas.text("other.cpp") == "original\n" && !canvas.has("docs.txt"));
        CHECK(parseReadRequests(text).empty());
        const std::string edit = "=== EDIT: a.cpp LINES 1 ===\nconst char* s = \"=== EDIT: other.cpp ===\";\n=== END EDIT ===\n";
        const auto result = applyEdits(edit, {{"a.cpp", "old\n"}}, {"a.cpp"});
        CHECK(result && result->at("a.cpp") == "const char* s = \"=== EDIT: other.cpp ===\";\n");
    }
    {   // file-bound-holds-against-content: every form writes one file, and a refusal names the bound.
        const std::string path = "src/a.cpp", neighbor = "src/next/b.cpp";
        const std::map<std::string, std::string> base{{path, "int a() { return 1; }\n"}, {neighbor, "int b() { return 2; }\n"}};
        const std::set<std::string> allowed{path, neighbor};
        const std::string other = "=== EDIT: " + neighbor + " LINE 1 ===\nwrong\n=== END EDIT ===\n";
        std::vector<std::string> crossing;
        for (const auto* selector : {"LINE 1", "LINES 1-1", "AFTER 1", "SYMBOL a"})
            crossing.push_back("=== EDIT: " + path + " " + selector + " ===\ncontent\n" + other + "=== END EDIT ===\n");
        crossing.push_back("=== EDIT: " + path + " LINES 1-2 ===\ncontent\n=== END EDIT ===\n");
        crossing.push_back("=== EDIT: " + path + " AFTER 2 ===\ncontent\n=== END EDIT ===\n");
        crossing.push_back("=== EDIT: " + path + " ===\n<<<<<<< SEARCH\n"
                           "int a() { return 1; }\nint b() { return 2; }\n=======\nchanged\n>>>>>>> REPLACE\n=== END EDIT ===\n");
        crossing.push_back("=== FILE: " + path + " ===\ncontent\n=== END FILE ===\n" + other);
        for (const auto& reply : crossing) {
            Canvas canvas;
            for (const auto& [name, text] : base) canvas.addFile(name, text);
            const auto refused = applyReply(canvas, parseCanvasReply(reply), {allowed, "writer", false});
            CHECK(!refused && refused.error().contains(path));
            CHECK(canvas.files() == base);
        }
        for (const auto* selector : {"LINE 1", "LINES 1-1", "AFTER 1", "SYMBOL a"}) {
            const auto edited = applyReplyText("=== EDIT: " + path + " " + selector +
                                               " ===\nint a() { return 3; }\n=== END EDIT ===\n", base, allowed, "writer");
            CHECK(edited && edited->at(neighbor) == base.at(neighbor));
        }
        for (const std::string& framed : {"BYTES " + std::to_string(other.size()), std::string("UNTIL end_a")}) {
            const auto footer = framed.starts_with("BYTES") ? "=== END FILE ===" : "=== END FILE end_a ===";
            const auto edited = applyReplyText("=== FILE: " + path + " " + framed + " ===\n" + other + footer + "\n",
                                               base, allowed, "writer");
            CHECK(edited && edited->at(path) == other && edited->at(neighbor) == base.at(neighbor));
        }
        const auto folder = applyReplyText("=== FILE: src/ ===\nnew source\n=== END FILE ===\n", base, {"src/"}, "writer");
        CHECK(!folder && folder.error().contains("src/"));
    }
    {   // R-EDIT-7: every recorded case gives its intended result.
        std::vector<fs::path> files;
        for (const auto& e : fs::directory_iterator(argv[1]))
            if (e.path().extension() == ".case") files.push_back(e.path());
        std::ranges::sort(files);
        CHECK_GE(files.size(), static_cast<std::size_t>(30));   // every reply form and every refusal has a case
        for (const auto& f : files) {
            ReplyCase c;
            std::string error;
            if (!parseReplyCase(slurpLf(f), c, error)) { std::fprintf(stderr, "%s: unreadable case: %s\n", f.filename().string().c_str(), error.c_str()); CHECK(false); continue; }
            if (const std::string bad = runReplyCase(c); !bad.empty()) { std::fprintf(stderr, "%s: %s\n", f.filename().string().c_str(), bad.c_str()); CHECK(false); }
        }
        // The runner itself can fail: a case without an outcome is refused, and a wrong intended text is reported with its line.
        ReplyCase c;
        std::string err;
        CHECK(!parseReplyCase("# name: x\n--- reply\nhello\n", c, err) && err.contains("states no outcome"));
        CHECK(parseReplyCase("# name: x\n--- base a.py\nx = 1\n--- reply\n=== EDIT: a.py LINES 1 ===\nx = 2\n=== END EDIT ===\n--- want a.py\nx = 3\n", c, err));
        CHECK(runReplyCase(c).contains("differs from the intended text at line 1"));
    }
    {   // R-CAN-1 for a whole reply: a file written whole, then an edit that fails, leaves the canvas exactly as it was (no revision, no new file).
        Canvas cv;
        cv.addFile("a.py", "x = 1\n");
        const auto before = cv.files();
        const CanvasReply r = parseCanvasReply("=== FILE: b.py BYTES 6 ===\ny = 2\n=== END FILE ===\n=== EDIT: a.py LINES 9 ===\nx = 3\n=== END EDIT ===\n");
        const auto out = applyReply(cv, r, {{"a.py", "b.py"}, "w", false});
        CHECK(!out && out.error().contains("a.py"));
        CHECK(cv.files() == before && cv.revision("a.py") == 1 && !cv.has("b.py") && cv.log().empty());
        // The same reply applied partially: the whole file lands, the bad edit is reported.
        const auto part = applyReply(cv, r, {{"a.py", "b.py"}, "w", true});
        CHECK(part && part->skipped.size() == 1 && part->skipped[0].contains("a.py") && cv.text("b.py") == "y = 2\n" && cv.text("a.py") == "x = 1\n");
    }
    {   // R-EDIT-8: partial mode keeps the good operations beside a bad one, each against the revision the author was shown.
        Canvas cv;
        cv.addFile("f.txt", "a\nb\nc\nd\n");
        const CanvasReply r = parseCanvasReply("=== EDIT: f.txt LINES 1 ===\nA\n=== END EDIT ===\n=== EDIT: f.txt LINES 99 ===\nZ\n=== END EDIT ===\n=== EDIT: f.txt LINES 4 ===\nD\n=== END EDIT ===\n");
        CHECK(!applyReply(cv, r, {{"f.txt"}, "w", false}) && cv.text("f.txt") == "a\nb\nc\nd\n");
        const auto part = applyReply(cv, r, {{"f.txt"}, "w", true});
        CHECK(part && part->skipped.size() == 1 && cv.text("f.txt") == "A\nb\nc\nD\n");
    }
    {   // R-EDIT-5, R-EDIT-6 through the reply path: a path not allowed, an edit of a file that does not exist, a file both rewritten and edited.
        Canvas cv;
        cv.addFile("a.py", "x = 1\n");
        CHECK(applyReply(cv, parseCanvasReply("=== FILE: z.py ===\nq\n=== END FILE ===\n"), {{"a.py"}, "w", false}).error().contains("not one of the files"));
        CHECK(applyReply(cv, parseCanvasReply("=== EDIT: n.py LINES 1 ===\nq\n=== END EDIT ===\n"), {{"a.py", "n.py"}, "w", false}).error().contains("there is no 'n.py' yet"));
        CHECK(applyReply(cv, parseCanvasReply("=== FILE: a.py BYTES 6 ===\nx = 2\n=== END FILE ===\n=== EDIT: a.py LINES 1 ===\nx = 3\n=== END EDIT ===\n"), {{"a.py"}, "w", false})
                  .error().contains("both rewritten whole and edited"));
        CHECK(cv.text("a.py") == "x = 1\n" && cv.revision("a.py") == 1);
        // applyReplyText: the convenience form; a reply with no edit is refused.
        const auto files = applyReplyText("=== EDIT: a.py LINES 1 ===\nx = 5\n=== END EDIT ===\n", {{"a.py", "x = 1\n"}}, {"a.py"}, "w");
        CHECK(files && files->at("a.py") == "x = 5\n");
        CHECK(!applyReplyText("nothing to do", {{"a.py", "x = 1\n"}}, {"a.py"}, "w"));
    }
    return finish();
}

// Edit replies and the canvas they are applied to: each edit exactly once, every failure names the edit, other files untouched.
// Each block names the requirements of docs/REQUIREMENTS.md it checks (R-EDIT, R-VIEW, R-CAN).
#include <algorithm>
#include <sstream>
#include <filesystem>
#include <fstream>
#include "sub0canvas/canvas.hpp"
#include "sub0canvas/edits.hpp"
#include "sub0canvas/outline.hpp"
#include "sub0platform/testing/check.hpp"

using namespace sub0canvas;

namespace {
// The reason an edit set was refused; empty when it applied (so `.contains(..)` is false for a success).
std::string reasonOf(const std::expected<std::map<std::string, std::string>, std::string>& r) { return r ? std::string{} : r.error(); }
}  // namespace

/// A draft as a consumer shows it: whole where it fits `budget`, else with its bodies folded and the functions holding `failures` open.
std::string viewAround(const std::string& path, const std::string& text, const std::vector<int>& failures, std::size_t budget)
{
    FoldSpec spec{FoldLevel::full, {}};
    auto view = foldText(path, text, spec);
    if (foldViewCost(view) > budget) {
        spec.level = FoldLevel::declarations;
        spec.autoExpandBodyLines = 2;
        spec.requests = openAtLines(path, text, failures);
        view = foldText(path, text, spec);
    }
    return renderFoldView(view);
}

int main()
{
    {   // A view-only command can be opened for reading without creating a SYMBOL insertion.
        const std::string path = "deps.cmake";
        const std::string text = "CPMAddPackage(\n  NAME Fixture\n  GIT_TAG v1\n)\n";
        Canvas canvas;
        canvas.addFile(path, text);
        const auto result = canvas.apply({path, 1, "writer",
            {{CanvasOp::Kind::replaceSymbol, 0, 0, "CPMAddPackage(Fixture)", "message(Wrong)"}}});
        CHECK(!result.ok && result.error.contains("CPMAddPackage(Fixture)"));
        CHECK_EQ(canvas.text(path), text);
        CHECK(canvas.log().empty());
    }

    {   // lines-edit-keeps-eol and lines-edit-keeps-missing-eol
        for (const std::string source : {"one\r\ntwo\r\n", "one\r\ntwo", "one\ntwo", "one\ntwo\n"}) {
            const std::map<std::string, std::string> base{{"notes.md", source}};
            std::string expected = source;
            expected.replace(expected.find("two"), 3, "new");
            const std::string reply = "=== EDIT: notes.md LINE 2 ===\nnew\n=== END EDIT ===\n";
            const auto edited = applyReplyText(reply, base, {"notes.md"}, "writer");
            CHECK(edited && edited->at("notes.md") == expected);
        }
    }
    {   // number-column-exact-format: a changed view row loses its column, Markdown stays source.
        const std::map<std::string, std::string> base{{"notes.md", "before\n"}};
        const std::set<std::string> allowed{"notes.md"};
        for (const auto& [body, want] : std::vector<std::pair<std::string, std::string>>{
                 {"12|+x", "x\n"}, {"1|2", "1|2\n"}, {"1|2\nnext", "1|2\nnext\n"}}) {
            const std::string reply = "=== EDIT: notes.md LINES 1 ===\n" + body + "\n=== END EDIT ===\n";
            const auto classic = applyEdits(reply, base, allowed);
            const auto revisioned = applyReplyText(reply, base, allowed, "writer");
            CHECK(classic && classic->at("notes.md") == want);
            CHECK(revisioned && revisioned->at("notes.md") == want);
        }
    }
    {   // echo-older-turn-removed and the history is both bounded and path-specific.
        FoldEchoWindow views;
        views.remember("notes.md", {"      ! evicted"});
        views.remember("notes.md", {"      ! retained"});
        for (int turn = 0; turn < 3; ++turn) views.remember("notes.md", {});
        views.remember("elsewhere.md", {"      ! elsewhere"});
        const auto parsed = parseCanvasReply("=== EDIT: notes.md LINE 1 ===\n"
            "    ! retained\n      ! evicted\n      ! elsewhere\nupdated\n=== END EDIT ===\n", {}, {}, &views);
        CHECK(parsed.error.empty() && parsed.foldEchoesRemoved == 1);
        CHECK(parsed.transactions.size() == 1);
        if (parsed.transactions.size() == 1)
            CHECK(parsed.transactions[0].ops[0].text == "      ! evicted\n      ! elsewhere\nupdated\n");
    }
    {   // echo-real-source-line-kept and echo-reindented-removed.
        const std::string genuine = "      ! I1 a line of source";
        const std::string copied = "      ! I2 derived";
        const FoldEchoes echoes{genuine, copied};
        const std::string reply = "=== EDIT: notes.md LINES 1 ===\n" + genuine + "\n    ! I2 derived\nreal update\n=== END EDIT ===\n";
        const std::map<std::string, std::string> base{{"notes.md", genuine + "\n"}};
        const auto classic = applyEdits(reply, base, {"notes.md"}, echoes);
        const auto revisioned = applyReplyText(reply, base, {"notes.md"}, "writer", echoes);
        CHECK(classic && classic->at("notes.md") == genuine + "\nreal update\n");
        CHECK(revisioned && revisioned->at("notes.md") == genuine + "\nreal update\n");
    }

    {   // E6: LINES and AFTER share ordering and overlap rules in both edit APIs.
        const std::map<std::string, std::string> files{{"a.cpp", "a\nb\nc\nd\n"}};
        const std::set<std::string> allowed{"a.cpp"};
        const std::string after = "=== EDIT: a.cpp AFTER 2 ===\ninsert\n=== END EDIT ===\n";
        const std::string line = "=== EDIT: a.cpp LINE 2 ===\nreplace\n=== END EDIT ===\n";
        for (const auto& reply : {after + line, line + after}) {
            const auto result = applyEdits(reply, files, allowed);
            CHECK(result && result->at("a.cpp") == "a\nreplace\ninsert\nc\nd\n");
        }
        const std::string next = "=== EDIT: a.cpp AFTER 2 ===\nnext\n=== END EDIT ===\n";
        const auto inserts = applyEdits(after + next, files, allowed);
        CHECK(inserts && inserts->at("a.cpp") == "a\nb\ninsert\nnext\nc\nd\n");
        const std::string span = "=== EDIT: a.cpp LINES 1-3 ===\nreplace\n=== END EDIT ===\n";
        CHECK(!applyEdits(span + after, files, allowed));
        CHECK(!applyEdits(after + span, files, allowed));
    }
    {   // A SYMBOL edit cannot create a new declaration when that name already exists.
        const std::string nested = "def outer():\n    def inner():\n        return 1\n    return inner()\n";
        const auto uncertain = applyReplyText("=== EDIT: a.py SYMBOL inner ===\ndef inner():\n    return 2\n=== END EDIT ===\n",
                                              {{"a.py", nested}}, {"a.py"}, "writer");
        CHECK(!uncertain && uncertain.error().contains("inner"));
        for (const std::string text : {"int run();\n", "int run() {\n"}) {
            const auto result = applyReplyText("=== EDIT: a.cpp SYMBOL run ===\nint run() { return 2; }\n=== END EDIT ===\n",
                                               {{"a.cpp", text}}, {"a.cpp"}, "writer");
            CHECK(!result && result.error().contains("run"));
        }
    }
    {   // E2: exact name first. A leaf shared by two qualified names is ambiguous.
        const std::string one = "int Alpha::run() { return 1; }\n";
        const std::string two = "int Beta::run() { return 2; }\n";
        const std::string plain = "int run() { return 3; }\n";
        const std::string edit = "=== EDIT: a.cpp SYMBOL run ===\nint run() { return 9; }\n=== END EDIT ===\n";
        const auto exact = applyReplyText(edit, {{"a.cpp", one + two + plain}}, {"a.cpp"}, "test");
        CHECK(exact && exact->at("a.cpp") == one + two + "int run() { return 9; }\n");
        const auto ambiguous = applyReplyText(edit, {{"a.cpp", one + two}}, {"a.cpp"}, "test");
        CHECK(!ambiguous && ambiguous.error().contains("Alpha::run") && ambiguous.error().contains("Beta::run"));
    }
    {   // E3: malformed or overflowing addresses cannot silently become a one-line write.
        const std::map<std::string, std::string> files{{"a.cpp", "a\nb\nc\nd\ne\nf\ng\n"}};
        for (const std::string spec : {"LINES 5 - 7", "LINES 5–7", "LINES 5-7tail", "LINES 2147483648",
                                       "LINES 7-5", "LINE 0", "AFTER 5-7", "AFTER 2 tail"}) {
            const std::string reply = "=== EDIT: a.cpp " + spec + " ===\nchanged\n=== END EDIT ===\n";
            CHECK(!parseCanvasReply(reply).error.empty());
            CHECK(!applyEdits(reply, files, {"a.cpp"}));
        }
    }
    {   // R-FOLD-27: rendered rows are removed before interpreting numbered source.
        const std::string overlay = "      ! I1 warning 1:1 Candidate === READ: other.cpp ===";
        const FoldView view{{{FoldRowKind::overlay, overlay}}, {}};
        FoldEchoes echoes;
        collectFoldEchoes(view, echoes);
        const std::string head = "=== EDIT: a.cpp LINES 1 ===\n";
        const std::string end = "=== END EDIT ===\n";
        const auto reply = parseCanvasReply(head + "   1| int changed;\n" + overlay + "\r\n" + end, echoes);
        CHECK(reply.error.empty() && reply.reads.empty() && reply.foldEchoesRemoved == 1);
        CHECK(reply.transactions.size() == 1 && reply.transactions.front().ops.front().text == "int changed;\n");
        CHECK(!parseCanvasReply(head + overlay + "\n" + end, echoes).error.empty());
        CHECK(parseCanvasReply(head + overlay + " changed\n" + end, echoes).foldEchoesRemoved == 0);

        const std::string search = "=== EDIT: a.cpp ===\n<<<<<<< SEARCH\n   1| int original;\n" + overlay + "\n=======\n";
        const std::string close = ">>>>>>> REPLACE\n" + end;
        const std::map<std::string, std::string> files{{"a.cpp", "int original;\n"}};
        std::size_t removed = 0;
        const auto result = applyEdits(search + "int changed;\n" + overlay + "\n" + close, files, {"a.cpp"}, echoes, &removed);
        CHECK(result && result->at("a.cpp") == "int changed;\n");
        CHECK_EQ(removed, std::size_t{2});
        CHECK(!applyEdits(search + overlay + "\n" + close, files, {"a.cpp"}, echoes));
    }
    { // R-EDIT-2: edit replies: applied to the earlier files, exactly once each; every failure names the edit; the other files are untouched.
        const std::map<std::string, std::string> files{{"src/a.js", "function add(a, b) {\n  return a - b;\n}\nexport { add };\n"}, {"src/b.js", "export const x = 1;\n"}};
        const std::set<std::string> allowed{"src/a.js", "src/b.js"};
        auto ok = applyEdits("Here is the fix.\n=== EDIT: src/a.js ===\n<<<<<<< SEARCH\n  return a - b;\n=======\n  return a + b;\n>>>>>>> REPLACE\n=== END EDIT ===\n", files, allowed);
        CHECK(ok && ok->at("src/a.js") == "function add(a, b) {\n  return a + b;\n}\nexport { add };\n" && ok->at("src/b.js") == "export const x = 1;\n");
        auto two = applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\nfunction add(a, b)\n=======\nfunction add(a, b = 0)\n>>>>>>> REPLACE\n<<<<<<< SEARCH\n  return a - b;\n=======\n  return a + b;\n>>>>>>> REPLACE\n=== END EDIT ===\n=== EDIT: src/b.js ===\n<<<<<<< SEARCH\nconst x = 1;\n=======\nconst x = 2;\n>>>>>>> REPLACE\n=== END EDIT ===", files, allowed);
        CHECK(two && two->at("src/a.js").contains("b = 0") && two->at("src/a.js").contains("a + b") && two->at("src/b.js") == "export const x = 2;\n");
        {   // R-VIEW-1, R-VIEW-2, R-VIEW-6: folded views: structure stays, function bodies fold, focus regions open, READ requests are answered.
            std::string cpp = "#include <string>\nnamespace n {\nclass A {\npublic:\n  int get() const { return v; }\n  int v = 0;\n};\ndouble f(double x)\n{\n  double y = x;\n  if (y > 1) {\n    y = 2;\n  }\n  y += 1;\n  return y;\n}\nint g(int a) { return a; }\n}\n";
            const auto regions = foldRegionsFor("x.cpp", cpp);
            CHECK(regions.size() == 1 && regions[0].name == "n::f" && regions[0].first == 8 && regions[0].bodyFrom == 10 && regions[0].bodyTo == 16);   // g and get are one line: nothing to fold; namespace and class stay open
            const std::string small = viewAround("x.cpp", cpp, {}, 100000);
            CHECK(!small.contains("folded"));                                  // fits: shown whole
            std::string big = "namespace n {\nclass A {\n  int v = 0;\n};\n";   // two functions of 40 body lines each, so a budget can force folding
            for (const char* fn : {"first", "second"}) { big += std::string("double ") + fn + "(double x)\n{\n"; for (int k = 0; k < 40; ++k) big += "  x += " + std::to_string(k) + ";\n"; big += "  return x;\n}\n"; }
            big += "}\n";
            const std::string tight = viewAround("x.cpp", big, {}, 700);
            CHECK(tight.contains("lines folded: 7-47") && tight.contains("double first(double x)") && tight.contains("class A {") && !tight.contains("x += 20;"));
            const std::string open = viewAround("x.cpp", big, {70}, 1300);   // a failure at line 70 (inside `second`) keeps that function open, `first` stays folded
            CHECK(open.contains("lines folded: 7-47") && !open.contains("lines folded: 51-") && open.contains("x += 20;"));
            {   // Bodies of one or two lines are shown even when the view is folded; a failing test opening is pinned in test_canvas_agent (tier 0 write-tests).
                std::string tests = "#include \"helpers/check.hpp\"\n";
                for (int k = 0; k < 30; ++k) tests += "TEST(t" + std::to_string(k) + ") {\n    CHECK_EQ(f(" + std::to_string(k) + "), " + std::to_string(k) + ");\n}\n";
                tests += "TEST(long_one) {\n";
                for (int k = 0; k < 30; ++k) tests += "    CHECK_EQ(g(" + std::to_string(k) + "), 0);\n";
                tests += "}\n";
                const std::string view = viewAround("x.cpp", tests, {}, 2500);
                CHECK(view.contains("CHECK_EQ(f(7), 7);") && view.contains("lines folded") && !view.contains("CHECK_EQ(g(7), 0);"));
            }
            const auto reqs = parseReadRequests("Let me look.\n=== READ: src/a.cpp LINES 9-12 ===\n=== READ: src/a.cpp SYMBOL f ===\n");
            CHECK(reqs.size() == 2 && reqs[0].from == 9 && reqs[0].to == 12 && reqs[1].symbol == "f");
            const std::string ans = answerRead(reqs[0], cpp);
            CHECK(ans.contains("   9| {") && ans.contains("  12| ") && !ans.contains("  13| "));
            CHECK(answerRead(reqs[1], cpp).contains("double f(double x)"));
            CHECK(answerRead({"x.cpp", 99, 100, ""}, cpp).contains("do not exist"));
            const std::string py = "import math\n\ndef a(x):\n    y = x\n    return y\n\ndef b():\n    pass\n";
            const auto pr = foldRegionsFor("x.py", py);
            CHECK(pr.size() == 1 && pr[0].name == "a" && pr[0].first == 3 && pr[0].bodyTo == 5);
        }
        {   // R-CAN-1 to R-CAN-6: the canvas: transactions against a revision, all or nothing, rebased through earlier edits, conflicts named, any revision restorable.
            Canvas cv;
            cv.addFile("a.cpp", "l1\nl2\nl3\nl4\nl5\nl6\n");
            CHECK(cv.revision("a.cpp") == 1);
            auto ok = cv.apply({"a.cpp", 1, "w1", {{CanvasOp::Kind::replaceLines, 2, 3, "", "X\nY\nZ"}}});    // lines 2-3 become three lines: +1
            CHECK(ok.ok && ok.revision == 2 && cv.text("a.cpp") == "l1\nX\nY\nZ\nl4\nl5\nl6\n");
            auto stale = cv.apply({"a.cpp", 1, "w2", {{CanvasOp::Kind::replaceLines, 5, 5, "", "FIVE"}}});    // made against revision 1: line 5 is now line 6
            CHECK(stale.ok && stale.revision == 3 && cv.text("a.cpp") == "l1\nX\nY\nZ\nl4\nFIVE\nl6\n");
            auto clash = cv.apply({"a.cpp", 1, "w3", {{CanvasOp::Kind::replaceLines, 3, 3, "", "no"}}});       // line 3 was changed by w1 in revision 2
            CHECK(!clash.ok && clash.error.contains("w1") && clash.error.contains("revision 2") && clash.revision == 3);
            auto bad = cv.apply({"a.cpp", 3, "w3", {{CanvasOp::Kind::replaceLines, 1, 1, "", "ONE"}, {CanvasOp::Kind::replaceLines, 99, 99, "", "x"}}});   // the second op is invalid: nothing applies
            CHECK(!bad.ok && cv.text("a.cpp") == "l1\nX\nY\nZ\nl4\nFIVE\nl6\n" && cv.revision("a.cpp") == 3);
            auto multi = cv.apply({"a.cpp", 3, "w3", {{CanvasOp::Kind::replaceLines, 1, 1, "", "ONE"}, {CanvasOp::Kind::insertAfter, 7, 0, "", "tail"}}});   // numbering of the base revision
            CHECK(multi.ok && cv.text("a.cpp") == "ONE\nX\nY\nZ\nl4\nFIVE\nl6\ntail\n");
            auto overlap = cv.apply({"a.cpp", 4, "w3", {{CanvasOp::Kind::replaceLines, 2, 4, "", "a"}, {CanvasOp::Kind::replaceLines, 4, 5, "", "b"}}});
            CHECK(!overlap.ok && overlap.error.contains("overlap"));
            CHECK(cv.textAt("a.cpp", 1) == "l1\nl2\nl3\nl4\nl5\nl6\n");
            auto rv = cv.revertTo("a.cpp", 1, "owner", cv.revision("a.cpp"));
            CHECK(rv.ok && rv.revision == 5 && cv.text("a.cpp") == cv.textAt("a.cpp", 1));
            CHECK(!cv.apply({"a.cpp", 4, "w4", {{CanvasOp::Kind::replaceLines, 1, 1, "", "q"}}}).ok);   // a revert touched everything: older edits conflict
            // A stale edit in an untouched gap sees only the preceding operation's shift.
            cv.addFile("gap.cpp", "a\nb\nc\nd\ne\nf\n");
            CHECK(cv.apply({"gap.cpp", 1, "batch", {{CanvasOp::Kind::replaceLines, 2, 2, "", "B1\nB2"},
                                                    {CanvasOp::Kind::replaceLines, 5, 5, "", ""}}}).ok);
            CHECK(cv.apply({"gap.cpp", 2, "prefix", {{CanvasOp::Kind::insertAfter, 0, 0, "", "top"}}}).ok);
            CHECK(cv.apply({"gap.cpp", 1, "stale", {{CanvasOp::Kind::replaceLines, 4, 4, "", "D"}}}).ok);
            CHECK(cv.text("gap.cpp") == "top\na\nB1\nB2\nc\nD\nf\n");
            const auto overwritten = cv.apply({"gap.cpp", 1, "stale", {{CanvasOp::Kind::replaceLines, 5, 5, "", "E"}}});
            CHECK(!overwritten.ok && overwritten.error.contains("batch") && overwritten.error.contains("lines 5-5"));
            // Replace a function by name: no line arithmetic.
            cv.addFile("f.cpp", "int a() { return 1; }\ndouble f(double x)\n{\n  x += 1;\n  x += 2;\n  return x;\n}\nint z;\n");
            auto sym = cv.apply({"f.cpp", 1, "w5", {{CanvasOp::Kind::replaceSymbol, 0, 0, "f", "double f(double x) { return x; }"}}});
            CHECK(sym.ok && cv.text("f.cpp") == "int a() { return 1; }\ndouble f(double x) { return x; }\nint z;\n");
            // A member function sent from column 0 keeps the indentation of the one it replaces.
            cv.addFile("m.cpp", "struct P {\n    int g()\n    {\n        return 1;\n    }\n};\n");
            auto member = cv.apply({"m.cpp", 1, "w5", {{CanvasOp::Kind::replaceSymbol, 0, 0, "g", "int g()\n{\n    return 2;\n}"}}});
            CHECK(member.ok && cv.text("m.cpp") == "struct P {\n    int g()\n    {\n        return 2;\n    }\n};\n");
            // The signature from column 0 but the body at its old indentation (as copied from the view): the body stays, the signature joins it.
            auto mixed = cv.apply({"m.cpp", 2, "w5", {{CanvasOp::Kind::replaceSymbol, 0, 0, "g", "int g()\n    {\n        return 3;\n    }"}}});
            CHECK(mixed.ok && cv.text("m.cpp") == "struct P {\n    int g()\n    {\n        return 3;\n    }\n};\n");
            // Already right: nothing moves.
            auto same = cv.apply({"m.cpp", 3, "w5", {{CanvasOp::Kind::replaceSymbol, 0, 0, "g", "    int g()\n    {\n        return 4;\n    }"}}});
            CHECK(same.ok && cv.text("m.cpp") == "struct P {\n    int g()\n    {\n        return 4;\n    }\n};\n");
            // The signature already at the block's indentation but the body and the closing line from column 0 (the shape a section writer's reply takes in a
            // page's script): the whole block moves once, the first line not twice (Sub0Squad GW27 (c): `init` landed eight columns in, not four).
            cv.addFile("p.html", "<script>\n    function g() {\n        return 1;\n    }\n</script>\n");
            auto page = cv.apply({"p.html", 1, "w5", {{CanvasOp::Kind::replaceSymbol, 0, 0, "g", "    function g() {\n    return 2;\n}"}}});
            CHECK(page.ok && cv.text("p.html") == "<script>\n    function g() {\n        return 2;\n    }\n</script>\n");
            // A function that does not exist yet is added (at the end of the file, after a blank line), not refused.
            auto added = cv.apply({"f.cpp", 2, "w5", {{CanvasOp::Kind::replaceSymbol, 0, 0, "nope", "int nope() { return 0; }"}}});
            CHECK(added.ok && cv.text("f.cpp") == "int a() { return 1; }\ndouble f(double x) { return x; }\nint z;\n\nint nope() { return 0; }\n");
        }
        {   // R-EDIT-3, R-EDIT-4: line edits: the worker names lines of the numbered draft it was shown; several edits apply together against that numbering.
            std::map<std::string, std::string> f2 = {{"src/a.js", "one\ntwo\nthree\nfour\nfive\n"}};
            std::set<std::string> al = {"src/a.js"};
            auto one = applyEdits("=== EDIT: src/a.js LINES 2 ===\nTWO\n=== END EDIT ===", f2, al);
            CHECK(one && one->at("src/a.js") == "one\nTWO\nthree\nfour\nfive\n");
            auto range = applyEdits("=== EDIT: src/a.js LINES 2-3 ===\nX\nY\nZ\n=== END EDIT ===", f2, al);
            CHECK(range && range->at("src/a.js") == "one\nX\nY\nZ\nfour\nfive\n");
            auto del = applyEdits("=== EDIT: src/a.js LINES 4-5 ===\n=== END EDIT ===", f2, al);
            CHECK(del && del->at("src/a.js") == "one\ntwo\nthree\n");
            auto ins = applyEdits("=== EDIT: src/a.js AFTER 1 ===\nnew\n=== END EDIT ===", f2, al);
            CHECK(ins && ins->at("src/a.js") == "one\nnew\ntwo\nthree\nfour\nfive\n");
            auto both = applyEdits("=== EDIT: src/a.js LINES 1 ===\nONE\n=== END EDIT ===\n=== EDIT: src/a.js LINES 5 ===\nFIVE\n=== END EDIT ===", f2, al);   // numbering of the draft, not of the result
            CHECK(both && both->at("src/a.js") == "ONE\ntwo\nthree\nfour\nFIVE\n");
            CHECK(reasonOf(applyEdits("=== EDIT: src/a.js LINES 9 ===\nx\n=== END EDIT ===", f2, al)).contains("5 lines"));
            CHECK(reasonOf(applyEdits("=== EDIT: src/a.js LINES 2 ===\nx\n=== END EDIT ===\n=== EDIT: src/a.js ===\n<<<<<<< SEARCH\none\n=======\n1\n>>>>>>> REPLACE\n=== END EDIT ===", f2, al)).contains("one kind per file"));
            // A SEARCH copied with the numbered view's "N| " column still matches.
            auto numbered = applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\n   2| two\n=======\n2\n>>>>>>> REPLACE\n=== END EDIT ===", f2, al);
            CHECK(numbered && numbered->at("src/a.js") == "one\n2\nthree\nfour\nfive\n");
            // A LINES edit wrapped in search/replace markers (seen from the 35B): the new text is taken, the markers never reach the file.
            auto marked = applyEdits("=== EDIT: src/a.js LINES 2-3 ===\ntwo\nthree\n=======\nTWO\nTHREE\n>>>>>>> REPLACE\n=== END EDIT ===", f2, al);
            CHECK(marked && marked->at("src/a.js") == "one\nTWO\nTHREE\nfour\nfive\n");
            // Markers written with indentation still close a block.
            auto indented = applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\ntwo\n =======\n2\n  >>>>>>> REPLACE\n=== END EDIT ===", f2, al);
            CHECK(indented && indented->at("src/a.js") == "one\n2\nthree\nfour\nfive\n");
            // Resolving a merge conflict: the SEARCH holds the file's own ======= line; the separator is the one after it (tier 0 merge-conflict).
            const std::map<std::string, std::string> conflicted = {{"src/a.js", "a\n<<<<<<< HEAD\nb1\n=======\nb2\n>>>>>>> topic\nc\n"}};
            auto merged = applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\n<<<<<<< HEAD\nb1\n=======\nb2\n>>>>>>> topic\n=======\nb1\n>>>>>>> REPLACE\n=== END EDIT ===", conflicted, al);
            CHECK(merged && merged->at("src/a.js") == "a\nb1\nc\n");
            // A multi-line SEARCH whose first line lost its start (`else `, tier 0 fix-missing-check): one place fits, the start goes back on.
            const std::map<std::string, std::string> chain = {{"src/a.js", "    if (a) x();\n    else if (b) y();\n    else z();\n"}};
            auto tail = applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\n    if (b) y();\n    else z();\n=======\n    if (b) { y(); w(); }\n    else z();\n>>>>>>> REPLACE\n=== END EDIT ===", chain, al);
            CHECK(tail && tail->at("src/a.js") == "    if (a) x();\n    else if (b) { y(); w(); }\n    else z();\n");
            auto kept = applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\n    if (b) y();\n    else z();\n=======\n    else if (b) q();\n    else z();\n>>>>>>> REPLACE\n=== END EDIT ===", chain, al);
            CHECK(kept && kept->at("src/a.js") == "    if (a) x();\n    else if (b) q();\n    else z();\n");   // a replacement that kept the start is left alone
            // A SEARCH that matched only with its indentation ignored: the REPLACE moves to the file's indentation (both ways), not written verbatim.
            const std::map<std::string, std::string> nested = {{"src/a.js", "f() {\n        a();\n        b();\n}\n"}};
            auto deeper = applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\n    a();\n    b();\n=======\n    a();\n    if (x) {\n        b();\n    }\n>>>>>>> REPLACE\n=== END EDIT ===", nested, al);
            CHECK(deeper && deeper->at("src/a.js") == "f() {\n        a();\n        if (x) {\n            b();\n        }\n}\n");
            const std::map<std::string, std::string> flat = {{"src/a.js", "f() {\n  a();\n}\n"}};
            auto shallower = applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\n      a();\n=======\n      a();\n      if (x)\n          b();\n>>>>>>> REPLACE\n=== END EDIT ===", flat, al);
            CHECK(shallower && shallower->at("src/a.js") == "f() {\n  a();\n  if (x)\n      b();\n}\n");
            // A first line copied short names the whole line the file has.
            CHECK(reasonOf(applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\n    if (x) y();\n    w();\n=======\nz();\n>>>>>>> REPLACE\n=== END EDIT ===", {{"src/a.js", "a\n    else if (x) y();\nb\n"}}, al)).contains("line 2 of the file is `else if (x) y();`"));
        }
        {   // R-EDIT-4: the canvas reads a marked LINES edit the same way (tier 0 write-file: the markers were written into main.cpp and poisoned every later turn).
            const CanvasReply r = parseCanvasReply("=== EDIT: src/main.cpp LINES 67-68 ===\n    a();\n    b();\n=======\n    c();\n>>>>>>> REPLACE\n=== END EDIT ===\n");
            CHECK(r.error.empty() && r.transactions.size() == 1 && r.transactions[0].ops.size() == 1 && r.transactions[0].ops[0].text == "    c();\n");
        }
        {   // R-EDIT-6: a header written twice: the empty first copy is skipped, the block under the second applies (tier 0 write-function).
            const CanvasReply r = parseCanvasReply("=== EDIT: src/calc.cpp SYMBOL call ===\n=== EDIT: src/calc.cpp SYMBOL call ===\nint call()\n{\n    return 1;\n}\n=== END EDIT ===\n");
            CHECK(r.error.empty() && r.transactions.size() == 1 && r.transactions[0].ops.size() == 1 && r.transactions[0].ops[0].symbol == "call");
            const CanvasReply empty = parseCanvasReply("=== EDIT: src/calc.cpp SYMBOL call ===\n=== END EDIT ===\n");
            CHECK(!empty.error.empty());   // an empty block on its own is still refused
        }
        // R-EDIT-4: marked bodies; R-EDIT-2, R-EDIT-5, R-EDIT-6: refusals that name what is wrong.
        {   // A SYMBOL reply ended in a SEARCH/REPLACE footer, with no separator.
            const CanvasReply r = parseCanvasReply(
                "=== EDIT: src/calc.cpp SYMBOL call ===\nint call() { return 1; }\n    >>>>>>> REPLACE\n=== END EDIT ===\n");
            CHECK(r.error.empty() && r.transactions.size() == 1 && r.transactions[0].ops.size() == 1 &&
                  r.transactions[0].ops[0].text == "int call() { return 1; }\n");
        }
        CHECK(replacementOfMarkedBlock("a\nb\n") == "a\nb\n");
        CHECK(replacementOfMarkedBlock("a\n>>>>>>> REPLACE\nb\n") == "a\n>>>>>>> REPLACE\nb\n");
        CHECK(replacementOfMarkedBlock("a\n>>>>>>> REPLACE in example\n") == "a\n>>>>>>> REPLACE in example\n");
        CHECK(replacementOfMarkedBlock("<<<<<<< SEARCH\nold\n=======\nnew\n>>>>>>> REPLACE\n") == "new\n");
        CHECK(replacementOfMarkedBlock("old\n=======\n>>>>>>> REPLACE\n").empty());   // an empty replacement deletes
        CHECK(reasonOf(applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\n  return a * b;\n=======\n  return 0;\n>>>>>>> REPLACE\n=== END EDIT ===", files, allowed)).contains("does not appear"));
        CHECK(reasonOf(applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\n  \n=======\n  x\n>>>>>>> REPLACE\n=== END EDIT ===", {{"src/a.js", "  a\n  b\n"}}, allowed)).contains("more than once"));
        CHECK(reasonOf(applyEdits("=== EDIT: ../evil.js ===\n<<<<<<< SEARCH\nx\n=======\ny\n>>>>>>> REPLACE\n=== END EDIT ===", files, allowed)).contains("not one of the files"));
        CHECK(reasonOf(applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\nfoo\n=======\nbar\n=== END EDIT ===", files, allowed)).contains("not closed"));
        CHECK(reasonOf(applyEdits("no edits here", files, allowed)).contains("no edit blocks"));
        {   // the reason is the error value itself, exact where the message is fixed
            const auto none = applyEdits("no edits here", files, allowed);
            CHECK(!none.has_value());
            CHECK_EQ(none.error(), std::string{"the reply holds no edit blocks"});
            CHECK(reasonOf(applyEdits("=== EDIT: src/a.js", files, allowed)).contains("no closing"));
            CHECK(reasonOf(applyEdits("=== EDIT: src/c.js ===\n<<<<<<< SEARCH\nx\n=======\ny\n>>>>>>> REPLACE\n=== END EDIT ===", files, {"src/c.js"})).contains("no earlier version"));
            CHECK(reasonOf(applyEdits("=== EDIT: src/a.js ===\n<<<<<<< SEARCH\n=======\ny\n>>>>>>> REPLACE\n=== END EDIT ===", files, allowed)).contains("empty SEARCH"));
        }
    }
    {   // A SYMBOL takes the address a READ prints, and a duplicate method is edited only where it was meant.
        const std::string path = "src/a.cpp";
        const std::string code = "namespace n {\nstruct A {\n    int run() { return 1; }\n};\nstruct B {\n    int run() { return 2; }\n};\n}\n";
        const auto apply = [&](const std::string& symbol) {
            return applyReplyText("=== EDIT: " + path + " SYMBOL " + symbol + " ===\n    int run() { return 7; }\n=== END EDIT ===\n",
                                  {{path, code}}, {path}, "writer");
        };
        for (const std::string symbol : {"B::run", "B/run", "n::B::run", "n/B/run"}) {
            const auto result = apply(symbol);
            CHECK(result);
            if (!result) continue;
            const auto& text = result->at(path);
            CHECK(text.contains("int run() { return 1; }") && !text.contains("return 2") && text.contains("return 7"));
        }
        const auto both = apply("run");
        CHECK(!both && both.error().contains("n::A::run (line 3)") && both.error().contains("n::B::run (line 6)"));
    }
    {   // A new symbol goes inside the last namespace, whether or not its closing line says which it closes.
        const auto added = applyReplyText("=== EDIT: a.cpp SYMBOL two ===\nint two() { return 2; }\n=== END EDIT ===\n",
                                          {{"a.cpp", "namespace n {\nint one() { return 1; }\n}\n"}}, {"a.cpp"}, "writer");
        CHECK(added && added->at("a.cpp") == "namespace n {\nint one() { return 1; }\n\nint two() { return 2; }\n\n}\n");
    }
    {   // From review: not into `std`, a one-line or conditional namespace, or ahead of what is declared after the namespace.
        const auto add = [](const std::string& code) {
            const auto result = applyReplyText("=== EDIT: a.cpp SYMBOL two ===\nint two() { return 2; }\n=== END EDIT ===\n", {{"a.cpp", code}}, {"a.cpp"}, "writer");
            return result ? result->at("a.cpp") : result.error();
        };
        const std::string added = "int two() { return 2; }\n";
        const std::string app = "namespace app {\nint one() { return 1; }\n";
        CHECK_EQ(add(app + "}\nnamespace std {\nint x;\n}\n"), app + "\n" + added + "\n}\nnamespace std {\nint x;\n}\n");
        CHECK_EQ(add(app + "}\nint main() { return 0; }\n"), app + "\n" + added + "\n}\nint main() { return 0; }\n");
        CHECK_EQ(add("#ifndef A_H\n#define A_H\n" + app + "}\n#endif\n"), "#ifndef A_H\n#define A_H\n" + app + "\n" + added + "\n}\n#endif\n");
        for (const std::string& code : {std::string("namespace d { struct I; }\nstruct W {};\n"), std::string("int one() { return 1; }\nnamespace a { int x; }\n"),
                                        app + "}\nclass Later {};\n", std::string("int one() { return 1; }\n#if 0\nnamespace old {\nint y;\n}\n#endif\n")})
            CHECK_EQ(add(code), code + "\n" + added);
    }
    {   // A function whose body is an expression is replaced, not repeated.
        for (const auto& [path, code] : std::map<std::string, std::string>{
                 {"a.js", "export const add = (a, b) => a + b;\n"}, {"a.kt", "fun add() = 1\n"}, {"a.cs", "class A {\n    int add() => 1;\n}\n"}}) {
            const auto result = applyReplyText("=== EDIT: " + path + " SYMBOL add ===\nREPLACED\n=== END EDIT ===\n", {{path, code}}, {path}, "writer");
            CHECK(result && result->at(path).contains("REPLACED") && !result->at(path).contains(" add"));
        }
    }
    {   // search-edit-keeps-crlf: a reply's lines end in LF; the lines it replaces in a CRLF file end as the file's do, by either match.
        const std::string source = "int a;\r\nint b;\r\nint c;\r\n";
        for (const std::string search : {"int a;\nint b;", "int b;", "  int a;\nint b;"}) {
            const std::string reply = "=== EDIT: a.cpp ===\n<<<<<<< SEARCH\n" + search + "\n=======\nint x;\nint y;\n>>>>>>> REPLACE\n=== END EDIT ===\n";
            const auto edited = applyEdits(reply, {{"a.cpp", source}}, {"a.cpp"});
            CHECK(edited.has_value());
            if (!edited) continue;
            const std::string& text = edited->at("a.cpp");
            CHECK(text.contains("int x;\r\nint y;\r\n") && std::ranges::count(text, '\n') == std::ranges::count(text, '\r'));
        }
    }
    {   // markdown-fences-are-text: a fence a line edit writes into a markdown file stays; around code it is the model's wrapping and goes.
        const auto markdown = applyReplyText("=== EDIT: notes.md LINE 2 ===\n```sh\nls\n```\n=== END EDIT ===\n", {{"notes.md", "# t\nold\n"}},
                                             {"notes.md"}, "writer");
        CHECK(markdown && markdown->at("notes.md") == "# t\n```sh\nls\n```\n");
        const auto wrapper = applyReplyText("=== EDIT: notes.md LINE 2 ===\n```markdown\nnew\n```\n=== END EDIT ===\n", {{"notes.md", "# t\nold\n"}},
                                            {"notes.md"}, "writer");
        CHECK(wrapper && wrapper->at("notes.md") == "# t\nnew\n");
        const auto code = applyReplyText("=== EDIT: a.cpp LINE 1 ===\n```cpp\nint y;\n```\n=== END EDIT ===\n", {{"a.cpp", "int x;\n"}}, {"a.cpp"}, "writer");
        CHECK(code && code->at("a.cpp") == "int y;\n");
    }
    {   // byte-order-mark-stays-first: replacing line 1 keeps it, inserting before line 1 does not leave it inside the file.
        const std::string mark = "\xEF\xBB\xBF";
        for (const auto& [address, expected] : std::map<std::string, std::string>{{"LINE 1", mark + "y\ntwo\n"}, {"AFTER 0", mark + "y\none\ntwo\n"}}) {
            const auto edited = applyReplyText("=== EDIT: a.txt " + address + " ===\ny\n=== END EDIT ===\n", {{"a.txt", mark + "one\ntwo\n"}}, {"a.txt"}, "w");
            CHECK(edited && edited->at("a.txt") == expected);
        }
    }
    return finish();
}

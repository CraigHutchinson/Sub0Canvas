// Planning one edit (canvas_events.hpp): the changes a client asks for, against the text it read, carried over later edits or refused.
#include "sub0canvas/canvas_events.hpp"
#include "sub0canvas/content_id.hpp"
#include "sub0platform/testing/check.hpp"

#include <string>

using namespace sub0canvas;

namespace {

TextChange lines(int from, int to, std::string with) { return {TextChange::Kind::replaceLines, from, to, {}, std::move(with)}; }
TextChange quote(std::string text, std::string with) { return {TextChange::Kind::replaceText, 0, 0, std::move(text), std::move(with)}; }

std::string after(Canvas& canvas, const std::string& base, const std::vector<TextChange>& changes)
{
    const auto plan = planEdit(canvas, "f", contentId(base), changes, "person/p");
    return plan ? plan->after : "refused: " + plan.error().code;
}

}  // namespace

int main()
{
    const std::string text = "one\ntwo\nthree\n";
    Canvas canvas;
    canvas.addFile("f", text);

    CHECK_EQ(after(canvas, text, {lines(2, 2, "2")}), std::string("one\n2\nthree\n"));
    CHECK_EQ(after(canvas, text, {lines(3, 3, "3\n3b"), lines(1, 0, "zero")}), std::string("zero\none\ntwo\n3\n3b\n"));
    CHECK_EQ(after(canvas, text, {lines(4, 3, "four")}), std::string("one\ntwo\nthree\nfour\n"));
    CHECK_EQ(after(canvas, text, {lines(1, 2, "")}), std::string("three\n"));
    {   // a byte order mark stays the file's first bytes when a line edit replaces line 1 or puts lines before it
        const std::string marked = "\xEF\xBB\xBF" "one\ntwo\n";
        Canvas held;
        held.addFile("f", marked);
        CHECK_EQ(after(held, marked, {lines(1, 1, "1")}), std::string("\xEF\xBB\xBF" "1\ntwo\n"));
        CHECK_EQ(after(held, marked, {lines(1, 0, "zero")}), std::string("\xEF\xBB\xBF" "zero\none\ntwo\n"));
    }
    CHECK_EQ(after(canvas, text, {quote("two", "2"), quote("2\nthree", "23")}), std::string("one\n23\n"));
    CHECK_EQ(after(canvas, text, {quote("four", "4")}), std::string("refused: not-found"));
    CHECK_EQ(after(canvas, text, {quote("o", "0")}), std::string("refused: ambiguous-address"));
    CHECK_EQ(after(canvas, text, {quote("", "0")}), std::string("refused: bad-request"));
    CHECK_EQ(after(canvas, text, {lines(5, 5, "x")}), std::string("refused: bad-request"));
    CHECK_EQ(after(canvas, text, {lines(1, 2, "x"), lines(2, 3, "y")}), std::string("refused: bad-request"));
    CHECK_EQ(after(canvas, text, {lines(1, 1, "one")}), std::string("refused: bad-request"));
    CHECK_EQ(after(canvas, text, {lines(1, 1, "x"), quote("two", "2")}), std::string("refused: bad-request"));
    CHECK_EQ(after(canvas, text, {}), std::string("refused: bad-request"));
    CHECK_EQ(after(canvas, "never held\n", {lines(1, 1, "x")}), std::string("refused: stale-base"));

    // line endings and a missing final newline stay as they are
    Canvas windows;
    windows.addFile("f", "one\r\ntwo\r\n");
    CHECK_EQ(after(windows, "one\r\ntwo\r\n", {lines(2, 2, "2\n3")}), std::string("one\r\n2\r\n3\r\n"));
    CHECK_EQ(after(windows, "one\r\ntwo\r\n", {quote("one\ntwo", "1\n2")}), std::string("1\r\n2\r\n"));
    Canvas open;
    open.addFile("f", "one\ntwo");
    CHECK_EQ(after(open, "one\ntwo", {lines(2, 2, "2")}), std::string("one\n2"));

    // a CRLF text without a final newline: no stray CR, and no line left with another ending
    const std::string torn = "a\r\nb";
    Canvas crlf;
    crlf.addFile("f", torn);
    CHECK_EQ(after(crlf, torn, {lines(2, 2, "c")}), std::string("a\r\nc"));
    CHECK_EQ(after(crlf, torn, {lines(2, 2, "")}), std::string("a"));
    CHECK_EQ(after(crlf, torn, {lines(3, 2, "z")}), std::string("a\r\nb\r\nz"));
    CHECK(crlf.apply({"f", 1, "agent/a", {{CanvasOp::Kind::insertAfter, 0, 0, {}, "top\r"}}}).ok);
    CHECK_EQ(after(crlf, torn, {lines(2, 2, "c")}), std::string("top\r\na\r\nc"));
    // lines kept in a text of mixed endings are kept as they are
    Canvas mixed;
    mixed.addFile("f", "a\r\nb\nc\n");
    CHECK_EQ(after(mixed, "a\r\nb\nc\n", {lines(3, 3, "C")}), std::string("a\r\nb\nC\r\n"));

    // against an older text: carried over what changed since, or refused where they meet
    CHECK(canvas.apply({"f", 1, "agent/a", {{CanvasOp::Kind::insertAfter, 0, 0, {}, "zero"}}}).ok);
    const auto carried = planEdit(canvas, "f", contentId(text), {lines(3, 3, "3")}, "person/p");
    CHECK(carried.has_value() && carried->rebased && carried->before == "zero\none\ntwo\nthree\n");
    CHECK_EQ(carried ? carried->after : std::string{}, std::string("zero\none\ntwo\n3\n"));
    CHECK(canvas.revision("f") == 2 && canvas.log().size() == 1 && canvas.text("f") == "zero\none\ntwo\nthree\n");   // tried, and taken off again
    // a change made outside the canvas is carried over too, and refused only where the two meet
    adoptText(canvas, "f", "zero\nONE\ntwo\nthree\n", "external");
    CHECK_EQ(after(canvas, text, {lines(3, 3, "3")}), std::string("zero\nONE\ntwo\n3\n"));
    CHECK_EQ(after(canvas, text, {lines(1, 1, "nil")}), std::string("refused: conflict"));
    // a whole-text replacement leaves nothing to carry an edit over
    CHECK(canvas.replaceText("f", "other\n", "agent/a", canvas.revision("f")).ok);
    CHECK_EQ(after(canvas, text, {lines(3, 3, "3")}), std::string("refused: conflict"));
    return finish();
}

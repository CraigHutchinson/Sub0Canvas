#include "sub0canvas/turn_control.hpp"
#include "sub0canvas/outline.hpp"

#include "hash.hpp"
#include "reply_framing.hpp"
#include "reply_rows.hpp"
#include "scan.hpp"

#include <algorithm>
#include <cctype>
#include <array>
#include <bit>
#include <cstdint>
#include <memory>
#include <sstream>
#include <string_view>
#include <vector>

namespace sub0canvas {

namespace {

/// The complete lines of `text` (a last line without its newline is still being written and is left out).
std::vector<std::string> completeLines(std::string_view text)
{
    std::vector<std::string> v;
    std::size_t pos = 0;
    for (;;) {
        const auto nl = text.find('\n', pos);
        if (nl == std::string_view::npos) break;
        std::string line(text.substr(pos, nl - pos));
        if (!line.empty() && line.back() == '\r') line.pop_back();
        pos = nl + 1;
        v.push_back(std::move(line));
    }
    return v;
}

std::string trimmed(const std::string& l)
{
    const auto a = l.find_first_not_of(" \t");
    if (a == std::string::npos) return {};
    return l.substr(a, l.find_last_not_of(" \t") - a + 1);
}

std::vector<std::string> linesOf(const std::string& text)
{
    std::vector<std::string> v;
    std::istringstream in(text);
    for (std::string l; std::getline(in, l);) v.push_back(l);
    return v;
}

/// Hands `line` each complete line of `partial` + `piece` (without its newline or a CR before it, and where it ends in the whole reply), and keeps the rest.
template<class Line>
void takeLines(std::string& partial, std::size_t& taken, std::string_view piece, Line line)
{
    std::size_t from = 0;
    for (std::size_t nl = piece.find('\n'); nl != std::string_view::npos; from = nl + 1, nl = piece.find('\n', from)) {
        partial.append(piece.substr(from, nl - from));
        taken += partial.size() + 1;
        if (!partial.empty() && partial.back() == '\r') partial.pop_back();
        line(std::as_const(partial), taken);   // one buffer for every line, so a line costs no allocation
        partial.clear();
    }
    partial.append(piece.substr(from));
}

constexpr std::size_t kLongestCycle = 80;

/// `trimmed` of a line that stays where it is.
std::string_view trimmedView(std::string_view l)
{
    const auto a = l.find_first_not_of(" \t");
    return a == std::string_view::npos ? std::string_view{} : l.substr(a, l.find_last_not_of(" \t") - a + 1);
}

}  // namespace

// Each rule keeps what it needs of the lines already seen, so that a line costs the same however long the reply is. A rule that has found its fault keeps it
// (`first...`), except those that judge the end of the reply (a repeated line or cycle) or a block still being written (a restated file), which can pass.
struct RunawayGuard::State
{
    const std::map<std::string, std::string>& drafts;
    RunawayLimits lim;
    FoldEchoes echoes;

    std::string partial;
    std::size_t taken = 0;                 ///< bytes of the complete lines, newlines included
    // The last lines judged (a fold view's echo is not one), as many as the cycle rule looks back over: line i at i % kept. Of every line only where it ends
    // is kept, which a loop's rollback needs.
    static constexpr std::size_t kept = std::bit_ceil(kLongestCycle + 1);
    std::array<std::string, kept> recent;
    /// A hash of each of those lines, newest first and written twice, so that the lines before a new one are in one run from it: the cycle rule compares
    /// many at once. Two lines that differ with one hash would make a loop only where the lines around them repeat anyway.
    std::array<std::uint32_t, 2 * kept> prints{};
    std::vector<std::size_t> ends;              ///< where each line judged ends in the reply

    int inSearch = -1;
    Runaway longSearch;
    std::string lastTrimmed;
    std::size_t sameRun = 0;                                       ///< the lines at the end that trim to `lastTrimmed`
    std::array<std::uint32_t, kLongestCycle + 1> periodic{};       ///< by k: the lines at the end that each equal the one k before
    std::array<std::uint32_t, kLongestCycle + 1> due{};            ///< by k: how many of those make the k lines a loop (short cycles must repeat more often)
    bool cyclic = false;                                           ///< whether some k has that many
    std::map<std::string, std::vector<std::size_t>> heads;         ///< head line -> the line numbers it was written at, in this FILE block
    bool inFile = false;
    Runaway thirdHead;

    std::string restatePath;               ///< the file the open FILE block rewrites, when its draft was shown
    std::map<std::string, std::vector<std::string>> split;         ///< the drafts a header has named, each split into lines once
    const std::vector<std::string>* draft = nullptr;               ///< `restatePath`'s
    int same = 0, total = 0;
    Runaway firstRestate;                  ///< of a block that has ended
    int commentRun = 0, echoed = 0;
    Runaway firstComments, firstEcho;
    Runaway verdict;

    State(const std::map<std::string, std::string>& d, const RunawayLimits& l, const FoldEchoes& e) : drafts(d), lim(l), echoes(e)
    {
        for (std::size_t k = 2; k <= kLongestCycle; ++k)
            due[k] = static_cast<std::uint32_t>(k * (static_cast<std::size_t>(k <= 6 ? std::max(4, lim.maxRepeats / 2) : 3) - 1));
    }

    [[nodiscard]] std::size_t upToLine(std::size_t n) const { return n == 0 ? 0 : ends.at(n - 1); }

    [[nodiscard]] Runaway loop(const std::string& what, std::size_t keepLines) const
    {
        return {"repeat", "Your reply was stopped: it got stuck in a loop (" + what + "), writing out again what it had already written. What is written once is done. "
                          "Step back and come at it from a different angle: work out what is still missing, write each part once, and finish the transaction.",
                upToLine(keepLines), what};
    }

    [[nodiscard]] Runaway restated() const
    {
        if (restatePath.empty() || total < lim.restateMinLines || static_cast<double>(same) < lim.restateShare * static_cast<double>(total) ||
            draft->size() <= static_cast<std::size_t>(total) + 5)
            return {};
        return {"restate", "Your reply was stopped: it was writing " + restatePath + " out again unchanged (" + std::to_string(same) + " of its first " + std::to_string(total) +
                               " lines are the draft's). Do not rewrite the file. Reply with only the lines that change:\n=== EDIT: " + restatePath + " LINES a-b ===\n<the new text for those lines>\n=== END EDIT ==="};
    }

    void add(const std::string& line, std::size_t end)
    {
        if (!echoes.empty() && detail::matchesFoldEcho(line, echoes)) return;
        const std::size_t slot = ends.size() % kept;
        const std::string& l = recent[slot] = line;
        ends.push_back(end);
        const std::size_t n = ends.size();
        // The rules below look for a block's header or a SEARCH's markers, which most lines cannot be, by their first character.
        const bool marker = !l.empty() && (l.front() == '=' || l.front() == '<' || l.front() == '>');
        const bool header = marker && l.starts_with("=== ");

        // 1. A SEARCH block that goes on and on: the worker is copying the file to change a few lines of it.
        if (lim.maxSearchLines > 0) {
            if (marker && l.starts_with("<<<<<<< SEARCH")) inSearch = 0;
            else if (marker && (l.starts_with("=======") || l.starts_with(">>>>>>> REPLACE") || header)) inSearch = -1;
            else if (inSearch >= 0 && ++inSearch > lim.maxSearchLines && !longSearch)
                longSearch = {"long-search", "Your reply was stopped: its SEARCH block copied more than " + std::to_string(lim.maxSearchLines) +
                                                 " lines of the file. Do not copy the file. Name the lines to replace instead (the numbers are in the draft shown):\n"
                                                 "=== EDIT: <path> LINES a-b ===\n<only the new text for those lines>\n=== END EDIT ===\nKeep each edit to the few lines that change."};
        }

        // 2. A loop: the same line again and again, the same block of lines over and over (up to 80 lines: the 35B's write-tests reply cycled through the same
        //    8 tests, 32 lines, 18 times in 1 653 lines), or the same definition written a third time in one whole-file block. Only verbatim repeats of whole
        //    lines count, at counts no hand-written code reaches: code repeats itself by design (similar cases, boilerplate, closing braces), so this is no
        //    repetition penalty or chunk hash (Gemini CLI turns its content check off inside code blocks for that reason). The worker is told what repeated,
        //    that what is written once is done, and to come at it from a different angle; the agent rolls the reply back to where the loop began.
        if (lim.maxRepeats > 0) {
            const std::string_view now = trimmedView(l);
            sameRun = n > 1 && now == lastTrimmed ? sameRun + 1 : 1;
            lastTrimmed.assign(now);
            const auto print = static_cast<std::uint32_t>(hashing::hashView(l));
            const std::size_t newest = kept - 1 - (n - 1) % kept;
            prints[newest] = prints[newest + kept] = print;
            std::uint32_t some = 0;
            for (std::size_t k = 2, top = std::min(kLongestCycle, n - 1); k <= top; ++k) {
                periodic[k] = (periodic[k] + 1) & (0u - static_cast<std::uint32_t>(prints[newest + k] == print));
                some |= static_cast<std::uint32_t>(periodic[k] >= due[k]);
            }
            cyclic = some != 0;
            // The same definition head a third time inside one FILE block (at the left margin, opening a body; `namespace`/`extern` blocks may recur). Only
            // inside a FILE: an edit's SEARCH and REPLACE repeat the head they change by design (35B, 2026-11-18: after a rollback, the kept FILE, then an
            // EDIT of `enum class TokType {` in SEARCH and REPLACE, was called a loop at 303 characters).
            if (header) { heads.clear(); inFile = l.starts_with("=== FILE:"); }
            else if (inFile && !thirdHead) {
                const std::string_view r = std::string_view(l).substr(0, l.find_last_not_of(" \t\r") + 1);
                const bool head = r.size() >= 8 && !std::isspace(static_cast<unsigned char>(r[0])) && !r.starts_with("namespace") && !r.starts_with("extern") &&
                                  !r.starts_with("}") && (r.back() == '{' || r.starts_with("TEST(") || r.starts_with("def ") || r.starts_with("class ") || r.starts_with("struct "));
                if (head) {
                    auto& at = heads[std::string(r)];
                    at.push_back(n - 1);
                    if (at.size() >= 3) thirdHead = loop("`" + scan::excerpt(r, 80) + "` written a third time", at[1]);   // kept: everything before its first repeat
                }
            }
        }

        // 3. A whole-file block that reproduces the draft: a rewrite where an edit was asked for.
        if (lim.restateMinLines > 0 && !drafts.empty()) {
            if (header) {
                if (!firstRestate) firstRestate = restated();
                restatePath.clear();
                same = total = 0;
                if (l.starts_with("=== FILE:")) {
                    std::string path = l.substr(9);
                    if (const auto close = path.rfind("==="); close != std::string::npos) path.erase(close);
                    path = trimmed(path);
                    if (const auto d = drafts.find(path); d != drafts.end()) {
                        const auto [lines, first] = split.try_emplace(path);
                        if (first) lines->second = linesOf(d->second);
                        draft = &lines->second;
                        restatePath = std::move(path);
                    }
                }
            } else if (!restatePath.empty()) {
                const auto at = static_cast<std::size_t>(total);
                ++total;
                if (at < draft->size() && l == (*draft)[at]) ++same;
            }
        }

        // 5. Reasoning written as comments inside a block: comment lines and nothing else, one after another (`//`, or `#` that is not a preprocessor line).
        if (lim.maxCommentRun > 0 && !firstComments) {
            const std::string_view t = trimmedView(l);
            const bool comment = t.starts_with("//") ||
                                 (t.starts_with("#") && !t.starts_with("#include") && !t.starts_with("#define") && !t.starts_with("#pragma") && !t.starts_with("#if") &&
                                  !t.starts_with("#endif") && !t.starts_with("#else") && !t.starts_with("#elif") && !t.starts_with("#undef") && !t.starts_with("#!"));
            commentRun = comment ? commentRun + 1 : (t.empty() ? commentRun : 0);
            if (commentRun >= lim.maxCommentRun)
                firstComments = {"comment-run", "Your reply was stopped: it was reasoning in comments (" + std::to_string(commentRun) + " comment lines in a row). Decide first, then "
                                                "write only the code, with at most a short comment where it helps. Reply again with the edit."};
        }

        // 4. The numbered view echoed back: lines that carry the view's number column are a copy of what was shown, not an edit.
        if (lim.restateMinLines > 0 && !firstEcho) {
            if (header) echoed = 0;   // counted per block: one block of that many numbered lines is a copy
            else {
                if (scan::numberColumn(l) != std::string::npos) ++echoed;
                if (echoed >= lim.restateMinLines)
                    firstEcho = {"view-echo", "Your reply was stopped: it was copying the numbered view back (the `N| ` numbers are not part of the file). Reply with only the lines that change, without the number column:\n"
                                              "=== EDIT: <path> LINES a-b ===\n<the new text for those lines>\n=== END EDIT ==="};
            }
        }
    }

    /// The loop the reply ends in, if it ends in one.
    [[nodiscard]] Runaway endingLoop() const
    {
        const std::size_t n = ends.size();
        if (lim.maxRepeats <= 0 || n == 0) return {};
        if (lastTrimmed.size() >= 8 && static_cast<int>(sameRun) >= lim.maxRepeats)
            return loop("the line `" + scan::excerpt(lastTrimmed, 80) + "` " + std::to_string(sameRun) + " times", n - sameRun + 1);
        for (std::size_t k = 2; cyclic && k <= kLongestCycle; ++k) {   // a cycle of k lines: short cycles must repeat several times, long ones three times
            const std::size_t need = k + due[k];
            if (n < need) break;
            if (periodic[k] < due[k]) continue;
            int substantial = 0;
            for (std::size_t i = 0; i < k; ++i) if (trimmedView(recent[(n - 1 - i) % kept]).size() >= 8) ++substantial;
            if (substantial < (k <= 6 ? 1 : 3)) continue;
            // The cycle may have begun before the window: where the lines began to repeat (never looked for before line k - 1).
            const std::size_t start = n - need < k ? n - need : std::max<std::size_t>(n - periodic[k] - k, k - 1);
            return loop("the same " + std::to_string(k) + " lines " + std::to_string((n - start) / k) + " times over", start + k);   // its first copy is kept
        }
        return thirdHead;
    }

    [[nodiscard]] Runaway judge() const
    {
        if (longSearch) return longSearch;
        if (auto found = endingLoop()) return found;
        if (firstRestate) return firstRestate;
        if (auto open = restated()) return open;
        if (firstComments) return firstComments;
        return firstEcho;
    }
};

RunawayGuard::RunawayGuard(const std::map<std::string, std::string>& drafts, const RunawayLimits& limits, const FoldEchoes& echoes)
    : state_(std::make_unique<State>(drafts, limits, echoes))
{
}
RunawayGuard::RunawayGuard(RunawayGuard&&) noexcept = default;
RunawayGuard& RunawayGuard::operator=(RunawayGuard&&) noexcept = default;
RunawayGuard::~RunawayGuard() = default;

const Runaway& RunawayGuard::take(std::string_view piece)
{
    const std::size_t before = state_->ends.size();
    takeLines(state_->partial, state_->taken, piece, [&](const std::string& line, std::size_t end) { state_->add(line, end); });
    if (state_->ends.size() != before) state_->verdict = state_->judge();
    return state_->verdict;
}

Runaway detectRunaway(std::string_view reply, const std::map<std::string, std::string>& drafts, const RunawayLimits& limits, const FoldEchoes& echoes)
{
    RunawayGuard guard(drafts, limits, echoes);
    return guard.take(reply);
}

struct EditOverrunGuard::State
{
    const std::map<std::string, std::string>& locked;
    int maxEditLines;
    double searchShare;
    int minFileLines;

    std::string partial;
    std::size_t taken = 0;
    enum class In { none, wait, search, body } in = In::none;
    std::string path;
    int count = 0, fileLines = 0;
    std::map<std::string, int> counted;   ///< the lines of each file an edit header has named
    Runaway verdict;   ///< the first overrun: it stays

    State(const std::map<std::string, std::string>& files, int most, double share, int fewest)
        : locked(files), maxEditLines(most), searchShare(share), minFileLines(fewest)
    {
    }

    void add(const std::string& l)
    {
        if (verdict) return;
        if (l.starts_with("=== EDIT:")) {
            std::istringstream h(l.substr(9));
            std::string kind;
            h >> path >> kind;
            if (path.size() >= 3 && path.compare(path.size() - 3, 3, "===") == 0) path.resize(path.size() - 3);
            const auto file = locked.find(path);
            in = file == locked.end() ? In::none : kind == "SYMBOL" || kind == "LINES" || kind == "AFTER" ? In::body : In::wait;
            fileLines = 0;
            if (file != locked.end()) {
                const auto [lines, first] = counted.try_emplace(path, 0);
                if (first) lines->second = static_cast<int>(std::ranges::count(file->second, '\n'));
                fileLines = lines->second;
            }
            count = 0;
            return;
        }
        if (l.starts_with("=== ")) { in = In::none; return; }
        if (in == In::none) return;
        if (l.starts_with("<<<<<<< SEARCH")) { in = In::search; count = 0; return; }
        if (in == In::search && l.starts_with("=======")) { in = In::body; count = 0; return; }
        if (l.starts_with(">>>>>>> REPLACE")) { in = In::wait; return; }
        if (in == In::wait) return;
        ++count;
        if (in == In::search) {
            if (fileLines >= minFileLines && count >= 10 && static_cast<double>(count) >= searchShare * static_cast<double>(fileLines))
                verdict = {"rewrite-search", "Your reply was stopped: its SEARCH copies most of " + path + ", so it would replace the file whole, which exists and is not "
                                             "a stub. Improve it with edits instead: SYMBOL for a whole function (replaced, or added when it is new), a few functions a "
                                             "reply; a new design goes in function by function. The harness allows a restructure once edits stop making progress."};
        } else if (count > maxEditLines) {
            verdict = {"big-edit", "Your reply was stopped: one edit of " + path + " grew past " + std::to_string(maxEditLines) + " lines, a rewrite in one step. Keep "
                                   "each edit to one function: a long function is split into short helpers, each its own SYMBOL edit (a helper before the function that "
                                   "calls it), a few per reply; the next turn shows the file with them in place."};
        }
    }
};

EditOverrunGuard::EditOverrunGuard(const std::map<std::string, std::string>& locked, int maxEditLines, double searchShare, int minFileLines)
    : state_(std::make_unique<State>(locked, maxEditLines, searchShare, minFileLines))
{
}
EditOverrunGuard::EditOverrunGuard(EditOverrunGuard&&) noexcept = default;
EditOverrunGuard& EditOverrunGuard::operator=(EditOverrunGuard&&) noexcept = default;
EditOverrunGuard::~EditOverrunGuard() = default;

const Runaway& EditOverrunGuard::take(std::string_view piece)
{
    takeLines(state_->partial, state_->taken, piece, [&](const std::string& line, std::size_t) { state_->add(line); });
    return state_->verdict;
}

Runaway detectEditOverrun(std::string_view reply, const std::map<std::string, std::string>& locked, int maxEditLines, double searchShare, int minFileLines)
{
    EditOverrunGuard guard(locked, maxEditLines, searchShare, minFileLines);
    return guard.take(reply);
}

std::string trimOverlap(std::string_view partial, std::string_view continuation, std::size_t minChars)
{
    const std::size_t most = std::min(partial.size(), continuation.size());
    for (std::size_t n = most; n >= minChars && n > 0; --n) {
        if (partial.compare(partial.size() - n, n, continuation.substr(0, n)) != 0) continue;
        // Indentation alone is not evidence of a repeat: the next line may simply start with the same spaces.
        if (continuation.substr(0, n).find_first_not_of(" \t\r\n") == std::string_view::npos) break;
        return std::string(continuation.substr(n));
    }
    return std::string(continuation);
}

std::string continuationText(std::string_view partial, const std::string& reply)
{
    std::vector<std::string> lines;
    {
        std::istringstream in(reply);
        for (std::string l; std::getline(in, l);) lines.push_back(l);
    }
    // A header repeated at the very start (the model began the block again) and a fence around the text are not content.
    std::size_t first = 0;
    while (first < lines.size() && (lines[first].starts_with("```") || lines[first].starts_with("=== FILE:") || lines[first].starts_with("=== EDIT:"))) ++first;
    std::size_t last = lines.size();
    while (last > first && (trimmed(lines[last - 1]).empty() || lines[last - 1].starts_with("```"))) --last;
    std::string body;
    for (std::size_t i = first; i < last; ++i) body += lines[i] + "\n";
    if (first == 0 && last == lines.size() && !reply.empty() && reply.back() != '\n' && !body.empty()) body.pop_back();   // nothing stripped: keep the reply's own ending
    return trimOverlap(partial, body, 8);
}

namespace {

std::string rtrimmed(const std::string& l) { return l.substr(0, l.find_last_not_of(" \t\r") + 1); }
std::string ltrimmed(const std::string& l) { const auto a = l.find_first_not_of(" \t"); return a == std::string::npos ? std::string{} : l.substr(a); }
bool isWordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

/// The space a token boundary lost (seen from the 35B: `return` + `std::min(...)`, `a.size()` + `== 0)`): the continuation of a cut line began without the
/// space the next token carried. Restored only where a space is certain: after a keyword before a word, and between a word and a comparison or assignment.
bool lostSpace(const std::string& fragment, const std::string& piece)
{
    if (fragment.empty() || piece.empty() || std::isspace(static_cast<unsigned char>(fragment.back())) || std::isspace(static_cast<unsigned char>(piece.front()))) return false;
    const char a = fragment.back();
    if (isWordChar(a) && isWordChar(piece.front())) {
        std::size_t s = fragment.size();
        while (s > 0 && isWordChar(fragment[s - 1])) --s;
        static const char* const kKeywords[] = {"return", "if", "else", "while", "for", "throw", "case", "new", "delete", "const", "auto", "not", "and", "or",
                                                "in", "is", "def", "elif", "class", "struct", "using", "typename", "co_return", "yield", "lambda"};
        const std::string word = fragment.substr(s);
        return (s == 0 || !isWordChar(fragment[s - 1])) && std::any_of(std::begin(kKeywords), std::end(kKeywords), [&](const char* k) { return word == k; });
    }
    if (!isWordChar(a) && a != ')' && a != ']' && a != '"' && a != '\'') return false;
    static const char* const kOperators[] = {"==", "!=", "<=", ">=", "&&", "||", "+=", "-=", "*=", "/=", "= ", "? "};
    return std::any_of(std::begin(kOperators), std::end(kOperators), [&](const char* op) { return piece.starts_with(op); });
}

/// Whether the `'` at `at` begins a character or string literal: not a digit separator (`1'000`) nor a lifetime (`<'a>`), which would hide the braces after it.
bool opensLiteral(std::string_view line, std::size_t at)
{
    std::size_t token = at;
    while (token > 0 && (isWordChar(line[token - 1]) || line[token - 1] == '\'')) --token;
    if (token < at && std::isdigit(static_cast<unsigned char>(line[token]))) return false;
    return line.find('\'', at + 1) != std::string_view::npos;
}

/// How much one line of C-like code changes the brace depth: braces in literals and comments do not count. `comment` carries an open block comment on.
int braceChange(std::string_view line, bool& comment)
{
    int change = 0;
    char quote = 0;
    for (std::size_t k = 0; k < line.size(); ++k) {
        const char ch = line[k];
        const char next = k + 1 < line.size() ? line[k + 1] : '\0';
        if (comment) { if (ch == '*' && next == '/') { comment = false; ++k; } continue; }
        if (quote) { if (ch == '\\') ++k; else if (ch == quote) quote = 0; continue; }
        if (ch == '"' || (ch == '\'' && opensLiteral(line, k))) quote = ch;
        else if (ch == '/' && next == '/') break;
        else if (ch == '/' && next == '*') { comment = true; ++k; }
        else if (ch == '{') ++change;
        else if (ch == '}') --change;
    }
    return change;
}

}  // namespace

std::string joinContinuation(std::string_view partialView, const std::string& reply)
{
    const std::string partial(partialView);
    std::vector<std::string> c;
    {
        std::istringstream in(reply);
        for (std::string l; std::getline(in, l);) { if (!l.empty() && l.back() == '\r') l.pop_back(); c.push_back(std::move(l)); }
    }
    const bool replyEndsLine = !reply.empty() && reply.back() == '\n';
    // The block being written: its header, where that stands and the first line of its body. None when the last block is closed.
    std::string openHeader, openFirst;
    std::size_t openAt = 0;
    for (std::size_t at = partial.size(); at != std::string::npos && at > 0;) {
        const auto h = partial.rfind("=== ", at - 1);
        if (h == std::string::npos) break;
        if ((h == 0 || partial[h - 1] == '\n') && (partial.compare(h, 9, "=== FILE:") == 0 || partial.compare(h, 9, "=== EDIT:") == 0)) {
            const auto eol = partial.find('\n', h);
            if (eol == std::string::npos || partial.find("\n=== END ", h) != std::string::npos) break;   // cut inside the header, or the block is closed
            openAt = h;
            openHeader = rtrimmed(partial.substr(h, eol - h));
            std::size_t b = eol + 1;
            while (b < partial.size() && partial.compare(b, 3, "```") == 0) b = partial.find('\n', b) == std::string::npos ? partial.size() : partial.find('\n', b) + 1;
            const auto e = partial.find('\n', b);
            if (e != std::string::npos) openFirst = rtrimmed(partial.substr(b, e - b));
            break;
        }
        at = h;
    }

    // 1. What is not content at the start: fences, a bare `===` (seen from the 35B), a repeated header. A reply that is a block of its own is not a continuation:
    //    read requests (the worker gave up on the block), or the same block begun again from its first line (it restarted the file: the blocks before it stand).
    const auto restFrom = [&](std::size_t line) {
        std::string rest;
        for (std::size_t i = line; i < c.size(); ++i) rest += c[i] + (i + 1 < c.size() || replyEndsLine ? "\n" : "");
        return rest;
    };
    std::size_t first = 0;
    for (; first < c.size(); ++first) {
        const std::string t = rtrimmed(c[first]);
        if (t.starts_with("```") || t == "===" || (first == 0 && t.empty())) continue;
        if (t.starts_with("=== READ:")) return reply;
        if (t.starts_with("=== FILE:") || t.starts_with("=== EDIT:")) {
            std::size_t next = first + 1;
            while (next < c.size() && c[next].starts_with("```")) ++next;
            if (t == openHeader && !openFirst.empty() && next < c.size() && rtrimmed(c[next]) == openFirst && ltrimmed(openFirst).size() >= 4) return partial.substr(0, openAt) + restFrom(first);
            // A different block that is not a SEARCH of the tail (T0 write-engine, 2026-11-18: a FILE cut at `if (val < 0`, continued by a SYMBOL edit of
            // evaluate, which was glued onto the cut line): the open block ends at its last complete line, and the new block follows it, whole.
            // A SEARCH counts as a continuation only when it matches the open block's last lines (35B, 2026-11-18: after a loop rollback, an EDIT of the
            // file's enum was glued, header dropped, onto the cut FILE).
            const auto searchesTail = [&] {
                if (!(next < c.size() && c[next].starts_with("<<<<<<< SEARCH"))) return false;
                std::vector<std::string> search;
                for (std::size_t i = next + 1; i < c.size() && !c[i].starts_with("======="); ++i) search.push_back(ltrimmed(rtrimmed(c[i])));
                auto tail = completeLines(partial);
                if (const auto nl = partial.rfind('\n'); nl + 1 < partial.size()) tail.push_back(partial.substr(nl == std::string::npos ? 0 : nl + 1));
                if (search.empty() || search.size() > tail.size()) return false;
                for (std::size_t k = 0; k < search.size(); ++k) if (ltrimmed(rtrimmed(tail[tail.size() - search.size() + k])) != search[k]) return false;
                return true;
            };
            const auto nl = partial.rfind('\n');
            const std::string whole = nl == std::string::npos ? std::string{} : partial.substr(0, nl + 1);
            if (openHeader.empty()) {   // cut between two blocks: the next one follows; only a header it had begun is written again
                const std::string cut = partial.substr(whole.size());
                return (cut.empty() || t.starts_with(cut) ? whole : partial + "\n") + restFrom(first);
            }
            if (t != openHeader && !searchesTail())
                return whole + (openHeader.starts_with("=== FILE:") ? "=== END FILE ===\n" : "=== END EDIT ===\n") + restFrom(first);
            continue;
        }
        break;
    }
    std::size_t last = c.size();
    bool strippedEnd = false;
    while (last > first && (trimmed(c[last - 1]).empty() || c[last - 1].starts_with("```"))) { --last; strippedEnd = true; }
    std::vector<std::string> body(c.begin() + static_cast<std::ptrdiff_t>(first), c.begin() + static_cast<std::ptrdiff_t>(last));
    const bool endsLine = replyEndsLine || strippedEnd;   // a continuation cut off again keeps its unfinished last line for the next join
    const auto joinLines = [&](const std::vector<std::string>& v, std::size_t from) {
        std::string s;
        for (std::size_t i = from; i < v.size(); ++i) s += v[i] + "\n";
        if (!endsLine && !s.empty()) s.pop_back();
        return s;
    };

    const auto nl = partial.rfind('\n');
    const std::string base = nl == std::string::npos ? std::string{} : partial.substr(0, nl + 1);
    const std::string fragment = nl == std::string::npos ? partial : partial.substr(nl + 1);
    std::vector<std::string> baseLines = completeLines(base);

    // 2. The rest written as a SEARCH/REPLACE of the block's own tail (seen from the 35B: SEARCH the last lines, REPLACE them completed): spliced in place.
    if (!body.empty() && body[0].starts_with("<<<<<<< SEARCH")) {
        std::size_t i = 1;
        std::vector<std::string> search, replace;
        for (; i < body.size() && !body[i].starts_with("======="); ++i) search.push_back(ltrimmed(rtrimmed(body[i])));   // indentation may be lost (35B: the cut line)
        for (++i; i < body.size() && !body[i].starts_with(">>>>>>> REPLACE") && !body[i].starts_with("=== END EDIT"); ++i) replace.push_back(body[i]);
        std::vector<std::string> tail = baseLines;
        if (!fragment.empty()) tail.push_back(fragment);
        bool matches = !search.empty() && search.size() <= tail.size();
        for (std::size_t k = 0; matches && k < search.size(); ++k) matches = ltrimmed(rtrimmed(tail[tail.size() - search.size() + k])) == search[k];
        if (matches) {
            std::size_t after = i < body.size() ? i + 1 : i;
            if (after < body.size() && body[after].starts_with("=== END EDIT") && openHeader.starts_with("=== FILE:")) ++after;   // closes the edit, not the file
            tail.resize(tail.size() - search.size());
            std::string out;
            for (const auto& l : tail) out += l + "\n";
            for (const auto& l : replace) out += l + "\n";
            return out + joinLines(body, after);
        }
    }

    // 3. Lines of the block written again at the start (it began a few lines before the cut): dropped.
    std::size_t skip = 0;
    for (std::size_t k = std::min({body.size(), baseLines.size(), std::size_t{20}}); k > 0 && skip == 0; --k) {
        bool same = true, substantial = false;
        for (std::size_t j = 0; j < k && same; ++j) {
            same = rtrimmed(body[j]) == rtrimmed(baseLines[baseLines.size() - k + j]);
            substantial = substantial || ltrimmed(rtrimmed(body[j])).size() >= 4;
        }
        if (same && substantial) skip = k;
    }

    // 4. The cut line: written again in full (as asked), or continued from the cut.
    if (fragment.empty()) return base + joinLines(body, skip);
    if (skip < body.size()) {
        const std::string& line = body[skip];
        const std::string fragTrim = ltrimmed(fragment), fragIndent = fragment.substr(0, fragment.size() - fragTrim.size());
        if (!rtrimmed(fragTrim).empty() && line.starts_with(fragIndent) && ltrimmed(line).starts_with(rtrimmed(fragTrim)) && line.size() > fragment.size() &&
            line.find_first_not_of(" \t") == fragIndent.size())
            return base + joinLines(body, skip);
    }
    std::string piece = trimOverlap(partial, joinLines(body, skip), 8);
    if (lostSpace(fragment, piece)) piece.insert(0, " ");
    return partial + piece;
}

std::string continuationPrompt(std::string_view partialView, std::size_t tailChars)
{
    const std::string partial(partialView);
    const auto nl = partial.rfind('\n');
    const std::string base = nl == std::string::npos ? std::string{} : partial.substr(0, nl + 1);
    const std::string fragment = nl == std::string::npos ? partial : partial.substr(nl + 1);
    std::string tail = base.size() > tailChars ? base.substr(base.size() - tailChars) : base;
    if (base.size() > tailChars) if (const auto cut = tail.find('\n'); cut != std::string::npos) tail.erase(0, cut + 1);   // whole lines only
    std::string p = "Your reply was cut off at the token limit. It ended with these complete lines:\n```\n" + tail + "```\n";
    if (!trimmed(fragment).empty())
        p += "and then the unfinished line `" + trimmed(fragment) + "`.\nContinue from the start of that unfinished line: write it again in full, then the rest";
    else
        p += "Continue with the line that follows them, then the rest";
    return p + " of the block, and finish it. Only the remaining lines: no header, no fence, nothing already written, no explanation.";
}

std::string completeCutFileFor(std::string_view path, std::string_view cutView, const std::string& previous)
{
    const bool python = defaultLanguages().detect(path, cutView) == "python";
    const auto lines = completeLines(cutView);
    // 1. Back to the end of its last complete top-level definition: braces back at depth 0 on a closing line, or a declaration or directive at depth 0
    //    (C-like); before the last definition, at any indentation, which may be unfinished (Python).
    std::size_t keepLines = 0;
    if (python) {
        keepLines = lines.size();
        for (std::size_t i = lines.size(); i-- > 0;) {
            const std::string l = trimmed(lines[i]);
            if (l.starts_with("def ") || l.starts_with("async def ") || l.starts_with("class ")) { keepLines = i; break; }
        }
        while (keepLines > 0 && trimmed(lines[keepLines - 1]).starts_with("@")) --keepLines;
    } else {
        int depth = 0;
        bool comment = false;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const int before = depth;
            depth += braceChange(lines[i], comment);
            const std::string t = trimmed(lines[i]);
            if (depth == 0 && ((before > 0 && !t.empty()) || (before == 0 && (t.ends_with(";") || t.starts_with("#"))))) keepLines = i + 1;
        }
    }
    std::string out;
    for (std::size_t i = 0; i < keepLines; ++i) out += lines[i] + "\n";
    // 2. The functions of the previous revision after the last one the cut text reached (by name), in their order: the cut ended inside the same scope, so
    //    a class's remaining methods (Python) land in the class. C-like: top-level ones only (the cut is back at depth 0).
    std::vector<std::string> have;
    for (const auto& r : foldRegionsFor(path, out, true)) have.push_back(r.name);
    const auto prev = completeLines(previous);
    const auto regions = foldRegionsFor(path, previous, true);
    std::size_t from = 0;
    for (std::size_t i = 0; i < regions.size(); ++i) if (std::ranges::find(have, regions[i].name) != have.end()) from = i + 1;
    // A function of a class or namespace the kept text does not have is taken with the outermost such holder, so it does not land outside it.
    const auto kept = foldScopes(defaultLanguages().outline(path, out, OutlineDetail::foldTargets), out);
    const auto holders = foldScopes(defaultLanguages().outline(path, previous, OutlineDetail::foldTargets), previous);
    int takenTo = 0;   // the last line taken with a holder
    for (std::size_t i = from; i < regions.size(); ++i) {
        const auto& r = regions[i];
        if (r.name.empty() || r.first < 1 || static_cast<std::size_t>(r.bodyTo) > prev.size() || r.first <= takenTo) continue;
        const auto holder = std::ranges::find_if(holders, [&](const FoldScope& s) {   // preorder: the first found is the outermost
            return s.kind != "function" && s.first < r.first && s.last >= r.bodyTo && static_cast<std::size_t>(s.last) <= prev.size() &&
                   std::ranges::none_of(kept, [&](const FoldScope& k) { return k.name == s.name; });
        });
        if (holder != holders.end()) {
            out += "\n";
            for (int line = holder->first; line <= holder->last; ++line) out += prev[static_cast<std::size_t>(line) - 1] + "\n";
            takenTo = holder->last;
            continue;
        }
        const std::string& sig = prev[static_cast<std::size_t>(r.first) - 1];
        if (sig.empty() || (!python && std::isspace(static_cast<unsigned char>(sig[0]))) || std::ranges::find(have, r.name) != have.end()) continue;
        out += "\n";
        for (int i = r.first; i <= r.bodyTo; ++i) out += prev[static_cast<std::size_t>(i) - 1] + "\n";
        have.push_back(r.name);
    }
    return out;
}

bool cutOffInsideEdit(std::string_view reply)
{
    const auto open = reply.rfind("=== EDIT:");
    if (open == std::string_view::npos) return false;
    return reply.find("=== END EDIT", open) == std::string_view::npos;
}

bool endsInsideBlock(std::string_view path, std::string_view text)
{
    if (defaultLanguages().detect(path, text) == "python") return false;
    int depth = 0;
    bool comment = false;
    for (std::size_t at = 0; at < text.size();) {   // an unfinished last line counts too
        const auto end = std::min(text.find('\n', at), text.size());
        depth += braceChange(text.substr(at, end - at), comment);
        at = end + 1;
    }
    return depth > 0;
}

std::string finishRolledBackFile(std::string_view kept, std::string_view next,
    const std::function<const std::string&(const std::string&)>& previousText)
{
    auto start = kept.rfind("\n=== FILE:");
    start = start == kept.npos ? (kept.starts_with("=== FILE:") ? 0 : kept.npos) : start + 1;
    if (start == kept.npos || kept.find("=== END FILE", start) != kept.npos) return {};
    const auto headerEnd = kept.find('\n', start);
    if (headerEnd == kept.npos) return {};
    const auto header = detail::trimReplyField(kept.substr(start, headerEnd - start));
    if (!header.ends_with("===")) return {};
    const auto path = detail::trimReplyField(header.substr(9, header.size() - 12));
    if (path.empty() || path.contains(" UNTIL ") || path.contains(" BYTES ")) return {};

    for (const auto raw : scan::splitViews(next)) {
        const auto first = detail::trimReplyField(raw);
        if (first.empty() || first.starts_with("```")) continue;
        if (!first.starts_with("=== ") || first.starts_with("=== END") || first == header) return {};
        auto body = kept.substr(headerEnd + 1);
        if (body.starts_with("```")) {
            const auto end = body.find('\n');
            body = end == body.npos ? std::string_view{} : body.substr(end + 1);
        }
        const auto completed = completeCutFileFor(path, body, previousText(std::string(path)));
        std::string framed(kept.substr(0, start));
        framed += "=== FILE: " + std::string(path) + " BYTES " + std::to_string(completed.size()) + " ===\n";
        framed += completed;
        if (!completed.empty() && !completed.ends_with('\n')) framed += '\n';
        framed += "=== END FILE ===\n";
        framed += next;
        return framed;
    }
    return {};
}

}  // namespace sub0canvas

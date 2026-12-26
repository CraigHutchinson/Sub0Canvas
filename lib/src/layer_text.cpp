// Layers as text (docs/LAYERED_DOCUMENT.md): the issues layer parsed from a gate's verdict, and any layer rendered for a model to read.
#include "sub0canvas/doc_layers.hpp"

#include "hash.hpp"
#include "scan.hpp"
#include "sub0canvas/outline.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <format>
#include <limits>
#include <optional>
#include <regex>

namespace sub0canvas {

namespace {

using scan::splitLines;
using hashing::hashView;

std::string lower(std::string_view s) { return scan::asciiLower(s); }

/// Parses a non-negative base-10 integer without UB on overflow; returns 0 when invalid or out of range.
int parseNonNegInt(std::string_view text)
{
    int value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || end != text.data() + text.size() || value < 0) return 0;
    return value;
}

/// The layer's read keyword: "issues" is read as `ISSUE`.
std::string readKeyword(const std::string& layer)
{
    std::string keyword = layer.size() > 1 && layer.back() == 's' ? layer.substr(0, layer.size() - 1) : layer;
    for (char& c : keyword) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return keyword;
}

/// Numbered lines `from..to` of `text` (clamped), at most `maxLines`.
std::string numbered(const std::string& text, int from, int to, int maxLines = 80)
{
    const auto lines = splitLines(text);
    from = std::max(1, from);
    to = std::min(static_cast<int>(lines.size()), to);
    std::string out;
    for (int k = from; k <= to && k < from + maxLines; ++k) {
        out += std::format("{:4}| ", k) + lines[static_cast<std::size_t>(k) - 1] + "\n";
    }
    return out;
}

/// How an anchor reads in a summary: "term() (lines 40-52)", "src/a.cpp:12", or that its block is gone.
std::string place(const Anchor& a, const BlockIndex& index)
{
    if (!a.blockId.empty() && !index.unplaced(a.blockId)) {
        if (const Block* b = index.resolve(a.blockId)) return std::string(index.leafName(b->id)) + "() (lines " + std::to_string(b->first) + "-" + std::to_string(b->last) + ")";
        return "a function that no longer exists";
    }
    if (!a.path.empty() && a.line > 0) return a.path + ":" + std::to_string(a.line);
    return {};
}

}  // namespace

// ---- the issues layer ---------------------------------------------------------------------------------------------------------------------------------

namespace {

/// The tokens of an expression under test: identifiers, and the operator characters a parser names in its literals.
std::set<std::string> probeTokens(const std::string& expr)
{
    std::set<std::string> probe;
    for (std::size_t i = 0; i < expr.size();) {
        if (std::isalpha(static_cast<unsigned char>(expr[i])) || expr[i] == '_') {
            std::size_t j = i;
            while (j < expr.size() && (std::isalnum(static_cast<unsigned char>(expr[j])) || expr[j] == '_')) ++j;
            probe.insert(expr.substr(i, j - i));
            i = j;
        } else {
            if (std::string_view{"%^!+-*/<>=&|,"}.contains(expr[i])) probe.insert(std::string(1, expr[i]));
            ++i;
        }
    }
    return probe;
}

/// The suspects of a failing test: the block named like a word of the test's name (3 points), plus for each identifier of the expression under test
/// 1/k points to each of the k blocks whose literals hold it (a rare token says more). An operator character counts only when ONE block holds it: `+`
/// in `expr()` and `unary()` says nothing about which is wrong, and a wrong pointer costs more than none (tier 0, bugs-10). Every block at the top
/// score, in file order, at most three; no evidence, no suspect.
std::vector<Anchor> suspects(const std::string& testName, const std::string& expr, const BlockIndex& index, const std::vector<const Block*>& blocks, const std::vector<std::set<std::string>>& literals)
{
    std::map<std::string, double> score;
    std::string words = testName;
    for (char& c : words) if (!std::isalnum(static_cast<unsigned char>(c))) c = ' ';
    std::string_view ws(words);
    for (std::string_view w = scan::nextToken(ws); !w.empty(); w = scan::nextToken(ws))
        for (const Block* b : blocks) if (lower(index.leafName(b->id)) == lower(w)) score[b->id] += 3.0;
    for (const auto& t : probeTokens(expr)) {
        std::vector<const Block*> holders;
        for (std::size_t k = 0; k < blocks.size(); ++k) if (literals[k].count(t)) holders.push_back(blocks[k]);
        const bool word = std::isalpha(static_cast<unsigned char>(t[0])) || t[0] == '_';
        if (!word && holders.size() != 1) continue;
        for (const Block* b : holders) score[b->id] += 1.0 / static_cast<double>(holders.size());
    }
    double top = 0;
    for (const auto& [id, v] : score) top = std::max(top, v);
    std::vector<Anchor> out;
    if (top <= 0) return out;
    for (const Block* b : blocks)
        if (score.count(b->id) && score[b->id] >= top - 1e-9 && out.size() < 3) out.push_back({b->id, std::string{b->path}, b->first, Anchor::Confidence::suspect});
    return out;
}

}  // namespace

namespace {

/// GCC and clang underline a range under the source line: `      |     ~~~^~~` (a caret alone marks a point). When `raw` is such a line and its markers cover
/// the anchor's column, the anchor becomes the range they span (end just past the last marker). Only the first occurrence of a diagnostic is widened.
void widenByUnderline(Anchor& a, const std::string& raw)
{
    const auto bar = raw.find('|');
    if (bar == std::string::npos || a.column <= 0 || a.endColumn > 0 || raw.find_first_not_of(' ') != bar) return;
    const std::size_t text = bar + 2;   // the source text starts after "| "
    const auto first = raw.find_first_of("^~", text);
    const auto last = raw.find_last_of("^~");
    if (first == std::string::npos || raw.find_first_not_of("^~ ", first) != std::string::npos || raw.find('^', text) == std::string::npos) return;
    const int from = static_cast<int>(first - text) + 1, to = static_cast<int>(last - text) + 2;
    if (to - from > 1 && a.column >= from && a.column < to) { a.endLine = a.line; a.endColumn = to; }
}

}  // namespace

std::vector<LayerItem> parseIssues(const std::string& verdict, const BlockIndex& index, const std::map<std::string, std::string>& sources)
{
    static const std::regex diag(R"(([\w./+-]+\.[A-Za-z]+):(\d+):(?:(\d+)(?:-(\d+))?:)? ?(?:(fatal error|error|warning|note): )?(.*))");
    static const std::regex quoted(R"re("((?:[^"\\]|\\.)*)"|'((?:[^'\\]|\\.)*)')re");
    std::vector<LayerItem> items;
    std::map<std::size_t, std::string> testNames;   // item index -> the failing test's name
    std::map<std::string, std::size_t> byKey;      // a diagnostic's message without numbers -> its item
    std::optional<std::size_t> current;            // the item later context lines belong to (an index: the vector grows)
    std::string clean = verdict;                   // a Windows runner's output carries carriage returns, even inside a line (`test_modulo\r: ...`)
    std::erase(clean, '\r');
    for (const std::string& raw : splitLines(clean)) {
        const auto lead = raw.find_first_not_of(' ');
        const std::string line = lead == std::string::npos ? std::string{} : raw.substr(lead);
        if (line.empty() || line.starts_with("GATE ")) { current.reset(); continue; }
        if (line.starts_with("FAIL ")) {
            // A failing test: `FAIL 6 - modulo: CHECK_NEAR failed: ev("10%3") is 3.33 but 1 is 1`, or a runner's `FAIL name: error`.
            std::string rest = line.substr(5);
            if (const auto dash = rest.find(" - "); dash != std::string::npos && dash < 8 && std::isdigit(static_cast<unsigned char>(rest[0]))) rest = rest.substr(dash + 3);
            const auto colon = rest.find(": ");
            const std::string name = rest.substr(0, colon), message = colon == std::string::npos ? std::string{} : rest.substr(colon + 2);
            testNames[items.size()] = name;
            current = items.size();
            items.push_back({"issues", 0, "test", "test " + name + (message.empty() ? "" : ": " + message), line, {}, "issues/test/" + name});
            continue;
        }
        std::smatch m;
        if (std::regex_search(line, m, diag) && !line.contains(" | ") && !line.starts_with("location:") && !line.starts_with("the test expected")) {
            const std::string kindWord = m[5].str(), message = m[6].str();
            if (kindWord == "note") { if (current) items[*current].detail += "\n" + line; continue; }
            const std::string path = m[1].str();
            const int at = parseNonNegInt(m[2].str());
            const std::string kind = kindWord == "warning" && !message.contains("-Werror") ? "warning" : "error";
            Anchor a{"", path, at, Anchor::Confidence::exact};
            if (m[3].matched) {   // `path:line:col:`, or `path:line:col-endcol:` where the compiler names the range
                a.column = parseNonNegInt(m[3].str());
                if (m[4].matched) {
                    const int endCol = parseNonNegInt(m[4].str());
                    if (endCol > a.column && endCol < std::numeric_limits<int>::max()) { a.endLine = at; a.endColumn = endCol + 1; }
                }
            }
            if (const Block* blk = index.at(path, at)) a.blockId = blk->id;
            std::string key = kind + "|";
            for (const char c : message) if (!std::isdigit(static_cast<unsigned char>(c))) key += c;
            if (const auto seen = byKey.find(key); seen != byKey.end()) {
                LayerItem& it = items[seen->second];
                const bool same = std::any_of(it.anchors.begin(), it.anchors.end(), [&](const Anchor& x) { return x.path == path && x.line == at && x.column == a.column; });
                if (!same) it.anchors.push_back(a);
                current.reset();   // the context of a repeat is not added: the first occurrence carries it
                continue;
            }
            byKey[key] = items.size();
            current = items.size();
            const std::string hash = std::format("{:016x}", hashView(key));   // the fixed hash: std::hash<std::string> differs between libstdc++ and libc++
            items.push_back({"issues", 0, kind, kind + " " + path + ":" + std::to_string(at) + ": " + message, line, {a}, "issues/" + kind + "/" + hash});
            continue;
        }
        if (current && raw.size() > 1 && raw[0] == ' ') {   // a context line (the source line, the caret, expected/actual)
            items[*current].detail += "\n" + raw;
            if (!items[*current].anchors.empty()) widenByUnderline(items[*current].anchors.front(), raw);
        }
        else current.reset();
    }
    // Failing tests are localised once their context is in: the expression is the quoted text of the message, plus the quoted text of the test's own
    // function in the given sources (a runner such as Python's unittest reports `test_modulo: 30.0 != 1`, never the expression; the line it names is
    // usually a shared assertion helper, so the function is found by name).
    const auto blocks = index.all();
    std::vector<std::set<std::string>> literals;   // each block's string literals, read back from the text: only a failing test needs them
    if (!testNames.empty()) {
        literals.reserve(blocks.size());
        for (std::size_t k = 0; k < blocks.size();) {   // `all()` lists a file's blocks together, in file order
            const std::string path{blocks[k]->path};
            auto here = index.literals(path);
            for (std::size_t j = 0; j < here.size() && k < blocks.size(); ++j, ++k) literals.push_back(std::move(here[j]));
        }
    }
    for (const auto& [i, name] : testNames) {
        LayerItem& it = items[i];
        std::string expr;
        const std::string& d = it.detail;
        for (std::sregex_iterator q(d.begin(), d.end(), quoted), end; q != end; ++q) expr += (*q)[1].str() + (*q)[2].str() + " ";
        // Unittest-style runners qualify the test name independently of the source provider.
        const auto separator = name.find_last_of(":.");
        const auto testLeaf = std::string_view(name).substr(separator == name.npos ? 0 : separator + 1);
        for (const auto& [path, text] : sources) {
            const auto srcLines = splitLines(text);
            for (const auto& r : foldRegionsFor(path, text, true)) {
                if (r.localName() != testLeaf) continue;
                for (int k = r.first; k <= std::max(r.first, r.bodyTo) && k <= static_cast<int>(srcLines.size()); ++k) {
                    const std::string& src = srcLines[static_cast<std::size_t>(k) - 1];
                    for (std::sregex_iterator q(src.begin(), src.end(), quoted), end; q != end; ++q) expr += (*q)[1].str() + (*q)[2].str() + " ";
                }
            }
        }
        it.anchors = suspects(name, expr, index, blocks, literals);
    }
    for (std::size_t i = 0; i < items.size(); ++i) items[i].number = static_cast<int>(i) + 1;
    return items;
}


std::string layerSummary(const std::vector<LayerItem>& items, const BlockIndex& index, std::size_t lineChars)
{
    if (items.empty()) return {};
    const std::string layer = items.front().layer, noun = layer.size() > 1 && layer.back() == 's' ? layer.substr(0, layer.size() - 1) : layer;
    const std::string keyword = readKeyword(layer);
    std::string s = std::to_string(items.size()) + " " + (items.size() == 1 ? noun : layer) + " (`=== READ: " + keyword + " n ===` shows one in full with its code):\n";
    for (const auto& it : items) {
        std::string where;
        if (it.anchors.size() == 1) where = place(it.anchors[0], index);
        else if (it.anchors.size() > 1) {
            std::set<std::string> names;
            std::string list;
            for (const auto& a : it.anchors) {
                const std::string p = place(a, index);
                const std::string shortName = p.substr(0, p.find(" ("));
                if (names.insert(shortName).second && names.size() <= 4) list += (list.empty() ? "" : ", ") + shortName;
            }
            where = std::to_string(it.anchors.size()) + " places: " + list + (names.size() > 4 ? ", ..." : "");
        }
        const std::string tail = where.empty() ? std::string{} : (it.anchors.front().confidence == Anchor::Confidence::suspect ? " - likely in " : " - in ") + where;
        std::string head = " " + std::to_string(it.number) + ". " + it.title;
        const std::size_t room = lineChars > tail.size() + 20 ? lineChars - tail.size() : 20;
        if (head.size() > room) head = scan::excerpt(head, room - 3);
        s += head + tail + "\n";
    }
    return s;
}

namespace {

/// `layerDetail`, with the blocks an earlier item of the same message already showed (`blocksShown`, updated) named instead of repeated.
std::string detailOf(const LayerItem& item, const BlockIndex& index, const std::map<std::string, std::string>& files, std::set<std::string>& blocksShown)
{
    std::string s = "=== " + readKeyword(item.layer) + " " + std::to_string(item.number) + " (" + item.kind + ") ===\n" + item.detail + "\n";
    if (item.anchors.size() > 1) s += "It occurs at " + std::to_string(item.anchors.size()) + " places: the same fix applies at each.\n";
    int shown = 0;
    std::set<std::string> mine;   // this item's blocks, each once
    for (const auto& a : item.anchors) {
        const auto file = files.find(a.path);
        if (!a.blockId.empty() && !index.unplaced(a.blockId)) {
            const Block* b = index.resolve(a.blockId);
            if (!b) { s += "(it was found in a function that no longer exists: the issue may be stale)\n"; continue; }
            if (!mine.insert(b->id).second) continue;
            const std::string name(index.leafName(b->id));
            const std::string lines = "(lines " + std::to_string(b->first) + "-" + std::to_string(b->last) + ")";
            if (!blocksShown.insert(b->id).second) {
                s += std::string{a.confidence == Anchor::Confidence::suspect ? "Likely in " : "In "} + name + "() " + lines + ", shown above.\n";
                continue;
            }
            if (shown++ >= 3) { s += "... and in " + name + "() " + lines + "\n"; continue; }
            const auto f = files.find(std::string{b->path});
            s += std::string{a.confidence == Anchor::Confidence::suspect ? "Likely in " : "In "} + std::string{b->path} + ", " + name + "(), now at lines " + std::to_string(b->first) + "-" + std::to_string(b->last) + ":\n" +
                 (f == files.end() ? std::string{} : numbered(f->second, b->first, b->last));
        } else if (a.line > 0 && file != files.end()) {
            if (shown++ >= 3) { s += "... and at " + a.path + ":" + std::to_string(a.line) + "\n"; continue; }
            s += "At " + a.path + ":" + std::to_string(a.line) + (a.blockId.empty() ? " (outside any function):\n" : ":\n") + numbered(file->second, a.line - 3, a.line + 3);
        }
    }
    return s;
}

}  // namespace

std::string layerDetail(const LayerItem& item, const BlockIndex& index, const std::map<std::string, std::string>& files)
{
    std::set<std::string> blocksShown;
    return detailOf(item, index, files, blocksShown);
}

std::string layerInline(const std::vector<LayerItem>& items, const BlockIndex& index, const std::map<std::string, std::string>& files, std::size_t count, std::size_t maxChars)
{
    if (items.empty() || count == 0) return {};
    std::set<std::string> blocksShown;
    std::string body;
    std::size_t shown = 0;
    for (const auto& it : items) {
        if (shown >= count) break;
        std::set<std::string> trial = blocksShown;
        std::string d = detailOf(it, index, files, trial);
        if (shown > 0 && body.size() + d.size() > maxChars) break;   // the first is always shown: a verdict with no code at all helps least
        body += d;
        blocksShown = std::move(trial);
        ++shown;
    }
    std::string s = shown == items.size() ? std::string{"In full:\n"} : "The first " + std::to_string(shown) + " in full:\n";
    s += body;
    if (shown < items.size()) {
        const std::string rest = std::to_string(shown + 1) + (shown + 1 < items.size() ? "-" + std::to_string(items.size()) : std::string{});
        s += "The rest (" + rest + ") are listed above: `=== READ: " + readKeyword(items.front().layer) + " n ===` shows one in full.\n";
    }
    return s;
}

std::string layerFocus(const std::vector<LayerItem>& items, const BlockIndex& index)
{
    std::string s;
    for (const auto& it : items)
        for (const auto& a : it.anchors) {
            if (!a.blockId.empty() && !index.unplaced(a.blockId)) { if (const Block* b = index.resolve(a.blockId)) s += std::string{b->path} + ":" + std::to_string(b->first) + "\n"; }
            else if (a.line > 0) s += a.path + ":" + std::to_string(a.line) + "\n";
        }
    return s;
}

std::vector<int> parseIssueReads(const std::string& reply)
{
    std::vector<int> out;
    for (std::size_t pos = 0; (pos = reply.find("=== READ:", pos)) != std::string::npos;) {
        const auto eol = reply.find('\n', pos);
        std::string head = reply.substr(pos + 9, (eol == std::string::npos ? reply.size() : eol) - pos - 9);
        pos += 9;
        if (const auto close = head.rfind("==="); close != std::string::npos) head.erase(close);
        std::string_view in(head);
        const std::string_view word = scan::nextToken(in);
        if (word != "ISSUE" && word != "ISSUES") continue;
        for (std::string_view tok = scan::nextToken(in); !tok.empty(); tok = scan::nextToken(in)) {
            std::string cleaned(tok);
            for (char& c : cleaned) if (c == ',' || c == '#') c = ' ';
            std::string_view ns(cleaned);
            for (std::string_view num = scan::nextToken(ns); !num.empty(); num = scan::nextToken(ns))
                if (const int v = parseNonNegInt(num); v > 0) out.push_back(v);
        }
    }
    return out;
}

}  // namespace sub0canvas

#include "sub0canvas/blocks.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "outline_targets.hpp"
#include "scan.hpp"
#include "content_signs.hpp"
#include "treesitter_engine.hpp"

namespace sub0canvas {

namespace {

using scan::splitViews;
using View = std::string_view;

/// The first column that is not a blank or a tab; `npos` when the line is blank.
std::size_t firstNonBlank(View line)
{
    std::size_t k = 0;
    while (k < line.size() && (line[k] == ' ' || line[k] == '\t')) ++k;
    return k == line.size() ? View::npos : k;
}

/// Net brace change of a line, ignoring string and character literals and // comments (block comments are blanked beforehand, `blankBlockComments`).
int braceDelta(View line, bool& opensHere)
{
    int d = 0;
    char quote = 0;
    opensHere = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quote) { if (c == '\\') ++i; else if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'' || c == '`') { quote = c; continue; }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
        if (c == '#' && i == firstNonBlank(line)) break;   // a preprocessor line
        if (c == '{') { ++d; opensHere = true; }
        else if (c == '}') --d;
    }
    return d;
}

/// `text` with every `/* ... */` comment (across lines too) blanked to spaces, so a brace, a keyword or a signature inside one never counts (R-BLK-5). String and
/// character literals and `//` comments are read as `braceDelta` reads them (a comment opener inside one is not an opener); every offset is kept, so the
/// views of `lines` (into `text`) map onto the result by offset. The caller runs this only for a text that contains "/*" at all: a text without one is scanned as it is.
std::string blankBlockComments(View text, const std::vector<View>& lines)
{
    std::string buf(text);
    bool inComment = false;
    for (const View ln : lines) {
        char* line = buf.data() + (ln.data() - text.data());
        const std::size_t n = ln.size();
        char quote = 0;
        for (std::size_t i = 0; i < n; ++i) {
            if (inComment) {
                const bool closes = line[i] == '*' && i + 1 < n && line[i + 1] == '/';
                line[i] = ' ';
                if (closes) { line[++i] = ' '; inComment = false; }
                continue;
            }
            const char c = line[i];
            if (quote) { if (c == '\\') ++i; else if (c == quote) quote = 0; continue; }
            if (c == '"' || c == '\'' || c == '`') { quote = c; continue; }
            if (c == '/' && i + 1 < n && line[i + 1] == '/') break;
            if (c == '#' && i == firstNonBlank(View(line, n))) break;   // a preprocessor line
            if (c == '/' && i + 1 < n && line[i + 1] == '*') { line[i] = line[i + 1] = ' '; ++i; inComment = true; }
        }
    }
    return buf;
}

bool functionLike(View line)
{
    // A signature: has '(' before its '{', and is not a control statement (those live inside a function body that is folded as a whole).
    const auto brace = line.find('{');
    const auto paren = line.find('(');
    if (paren == View::npos || (brace != View::npos && brace < paren)) return false;
    const auto first = firstNonBlank(line);
    const View t = line.substr(first == View::npos ? 0 : first);
    for (const View kw : {View("if"), View("for"), View("while"), View("switch"), View("catch"), View("else"), View("return")})
        if (t.starts_with(kw) && (t.size() == kw.size() || !(std::isalnum(static_cast<unsigned char>(t[kw.size()])) || t[kw.size()] == '_'))) return false;
    return true;
}

bool identChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }
bool nameChar(char c) { return identChar(c) || c == ':' || c == '~'; }   // what `nameBefore` reads: identifiers and their `Class::` qualifiers

/// The text of `s[0, end)` read backwards as a name (`nameChar`), skipping spaces before `end` first.
View nameEndingAt(View s, std::size_t end)
{
    while (end > 0 && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    std::size_t b = end;
    while (b > 0 && nameChar(s[b - 1])) --b;
    return s.substr(b, end - b);
}

/// The trailing identifier of `s` (`export const handler` -> `handler`).
View lastIdent(View s)
{
    std::size_t e = s.size();
    while (e > 0 && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    std::size_t b = e;
    while (b > 0 && identChar(s[b - 1])) --b;
    return s.substr(b, e - b);
}

/// Go: `func (p *Parser) Term(` and `func Map[T any](` (a receiver, a type-parameter list). Gives `Parser::Term` and `Map`; "" when `line` is neither.
std::string goName(View line)
{
    const auto first = firstNonBlank(line);
    if (first == View::npos || line.compare(first, 5, "func ") != 0) return {};
    std::size_t i = first + 5;
    while (i < line.size() && line[i] == ' ') ++i;
    std::string receiver;
    if (i < line.size() && line[i] == '(') {
        const auto close = line.find(')', i);
        if (close == View::npos) return {};
        View r = line.substr(i + 1, close - i - 1);
        if (const auto br = r.find('['); br != View::npos) r = r.substr(0, br);   // `Stack[T]` -> `Stack`
        receiver = std::string(lastIdent(r));
        i = close + 1;
        while (i < line.size() && line[i] == ' ') ++i;
    }
    const std::size_t b = i;
    while (i < line.size() && identChar(line[i])) ++i;
    if (i == b) return {};
    const View name = line.substr(b, i - b);
    if (i < line.size() && line[i] == '[') {   // type parameters: `[T any, U comparable]`
        int depth = 0;
        for (; i < line.size(); ++i) { if (line[i] == '[') ++depth; else if (line[i] == ']' && --depth == 0) { ++i; break; } }
    }
    if (i >= line.size() || line[i] != '(') return {};
    return receiver.empty() ? std::string(name) : receiver + "::" + std::string(name);
}

/// The position of the '(' that opens the parameter list: the first one outside `<...>` type arguments (`fn parse<T>(`, `std::function<void(int)> make(`), or the
/// first '(' when angle brackets do not balance. `operator<` and a comparison are not type arguments.
std::size_t parameterParen(View line)
{
    int angle = 0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '(' && angle == 0) return i;
        if (c == '<') {
            std::size_t p = i;
            while (p > 0 && std::isspace(static_cast<unsigned char>(line[p - 1]))) --p;
            const bool afterOperator = p >= 8 && line.compare(p - 8, 8, "operator") == 0;   // the name read back from `p` ends in `operator`
            if (p > 0 && (identChar(line[p - 1]) || line[p - 1] == '>') && !afterOperator) ++angle;
        }
        else if (c == '>' && angle > 0 && (i == 0 || line[i - 1] != '-')) --angle;
    }
    return line.find('(');
}

/// The name of a function bound to a variable, property or field: `const add = (a, b) => {`, `let f = function (a) {`, `run: function (a) {`,
/// `handler: Handler = async (req) => {` give `add`, `f`, `run`, `handler`. `head` is the text before the parameter list.
View assignedName(View head)
{
    std::size_t eq = View::npos;
    for (std::size_t i = 0; i < head.size(); ++i)
        if (head[i] == '=' && (i + 1 >= head.size() || (head[i + 1] != '=' && head[i + 1] != '>')) && (i == 0 || View("!<>=").find(head[i - 1]) == View::npos)) { eq = i; break; }
    View lhs = head.substr(0, eq);   // npos: the whole head, an object property or a label
    if (eq == View::npos && lhs.find(':') == View::npos) return {};
    for (std::size_t i = 0; i < lhs.size(); ++i)   // a type annotation: `handler: Handler`
        if (lhs[i] == ':' && !(i + 1 < lhs.size() && lhs[i + 1] == ':') && !(i > 0 && lhs[i - 1] == ':')) { lhs = lhs.substr(0, i); break; }
    return lastIdent(lhs);
}

/// The name of the function a signature line declares, as the source qualifies it. Reads what `nameBefore` reads and, where that gives nothing usable, the
/// declaration forms it could not: Go receivers and type parameters, generic parameter lists, operators, and functions bound to a name.
std::string signatureName(View line)
{
    if (std::string go = goName(line); !go.empty()) return go;
    const std::size_t paren = parameterParen(line);
    if (paren == View::npos) return {};
    std::size_t nameEnd = paren;   // before a type-argument list: `parse<T>(` reads `parse`
    while (nameEnd > 0 && std::isspace(static_cast<unsigned char>(line[nameEnd - 1]))) --nameEnd;
    if (nameEnd > 0 && line[nameEnd - 1] == '>') {
        int angle = 0;
        std::size_t k = nameEnd;
        while (k > 0) {
            --k;
            if (line[k] == '>' && !(k > 0 && line[k - 1] == '-')) ++angle;
            else if (line[k] == '<' && --angle == 0) break;
        }
        if (angle == 0 && k > 0 && identChar(line[k - 1])) nameEnd = k;
    }
    const View id = nameEndingAt(line, nameEnd);
    if (id.empty()) {   // `bool operator<(`: the symbol before the '(' belongs to an `operator` keyword
        std::size_t e = paren;
        while (e > 0 && std::isspace(static_cast<unsigned char>(line[e - 1]))) --e;
        std::size_t b = e;
        while (b > 0 && View("+-*/%^&|~!=<>,[]").find(line[b - 1]) != View::npos) --b;
        if (b < e) {
            const View before = nameEndingAt(line, b);
            if (before.size() >= 8 && before.compare(before.size() - 8, 8, "operator") == 0) {
                std::string symbol(line.substr(b, e - b));
                symbol.erase(std::remove_if(symbol.begin(), symbol.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)); }), symbol.end());
                return std::string(before) + symbol;
            }
        }
    }
    if (id.empty() || id == "function" || id == "async" || (id.ends_with(':') && !id.ends_with("::"))) {   // `onClose: (` is a property, not a name `onClose:`
        if (const View named = assignedName(line.substr(0, paren)); !named.empty()) return std::string(named);
    }
    return std::string(id);
}

/// Whether a line is a whole definition: a parameter list, what a language writes between it and the body (qualifiers, a return type, `throws`, an arrow), then
/// a brace pair, empty or not, that ends the line (a `;` or `,` and a `//` comment may follow). What the body holds never decides it. An operator between the
/// list and the body (`make() || {}`) or a brace glued to a name (`y_{}`) is an expression, not a body. A constructor initialiser (`: base(x)`) is not read.
bool definesOnOneLine(View line)
{
    const auto first = firstNonBlank(line);
    if (first == View::npos || line[first] == ':' || line[first] == ',') return false;   // the continuation of an initialiser list
    // The body: the last brace pair outside all brackets, and where the code ends.
    std::size_t bodyOpen = View::npos, bodyClose = View::npos, open = View::npos, end = line.size();
    int brackets = 0, braces = 0;
    char quote = 0;
    for (std::size_t i = 0; i < end; ++i) {
        const char c = line[i];
        if (quote) { if (c == '\\') ++i; else if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'' || c == '`') quote = c;
        else if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') end = i;
        else if (c == '(' || c == '[') ++brackets;
        else if (c == ')' || c == ']') --brackets;
        else if (c == '{') { if (braces++ == 0 && brackets == 0) open = i; }
        else if (c == '}') { if (--braces == 0 && brackets == 0) { bodyOpen = open; bodyClose = i; } }
    }
    if (brackets != 0 || braces != 0 || bodyOpen == View::npos || bodyOpen == 0 || View(" \t)}>").find(line[bodyOpen - 1]) == View::npos) return false;
    for (std::size_t i = bodyClose + 1; i < end; ++i)
        if (line[i] != ';' && line[i] != ',' && !std::isspace(static_cast<unsigned char>(line[i]))) return false;
    // The parameter list, and the header between it and the body.
    std::size_t i = parameterParen(line);
    if (i >= bodyOpen) return false;
    int depth = 0;
    for (quote = 0; i < bodyOpen; ++i) {
        const char c = line[i];
        if (quote) { if (c == '\\') ++i; else if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'' || c == '`') quote = c;
        else if (c == '(') ++depth;
        else if (c == ')' && --depth == 0) break;
    }
    if (i >= bodyOpen) return false;
    View tail = line.substr(i + 1, bodyOpen - i - 1);
    const auto start = firstNonBlank(tail);
    if (start == View::npos) return true;
    tail.remove_prefix(start);
    if (View(",.)>").find(tail.front()) != View::npos) return false;
    int angle = 0;   // only between `<>` does a comma belong to one header, not to two entries of a line
    depth = 0;
    for (std::size_t k = 0; k < tail.size(); ++k) {
        const char c = tail[k], next = k + 1 < tail.size() ? tail[k + 1] : '\0';
        if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') --depth;
        else if (depth != 0) continue;
        else if (c == ':' && next == ':') ++k;
        else if (c == ':') {   // `: member(` or `: member{` is an initialiser list; `: void` is a return type
            const auto name = tail.find_first_not_of(" \t", k + 1);
            std::size_t e = name;
            while (e < tail.size() && nameChar(tail[e])) ++e;
            if (e > name && e < tail.size() && (tail[e] == '(' || tail[e] == '{')) return false;
        }
        else if (View("?+/%!;^~\"'`").find(c) != View::npos || ((c == '=' || c == '-') && next != '>') || (c == '|' && next == '|')) return false;
        else if (c == '=' && firstNonBlank(tail.substr(k + 2)) != View::npos) return false;   // the body follows an arrow
        else if (c == '=' || c == '-') ++k;   // `=>`, `->`
        else if (c == '<') ++angle;
        else if (c == '>') --angle;
        else if (c == ',' && angle <= 0) return false;
    }
    return depth == 0;
}

/// One function-like block as the heuristics find it, before it becomes a node.
struct Found { int sig, bodyFrom, bodyTo; std::string qualified; int spanFirst = 0; };

OutlineNode toNode(Found&& f, const std::vector<View>& lines)
{
    OutlineNode n;
    n.kind = "function";
    const auto colon = f.qualified.rfind(':');
    n.name = colon == std::string::npos ? f.qualified : f.qualified.substr(colon + 1);
    n.first = f.spanFirst > 0 ? f.spanFirst : f.sig;
    n.last = std::max(f.sig, f.bodyTo);
    n.nameLine = f.sig;
    n.bodyFrom = f.bodyFrom;
    n.bodyTo = f.bodyTo;
    n.closer = f.bodyTo;
    n.signature = scan::collapse(lines[static_cast<std::size_t>(f.sig) - 1]);
    n.qualifiedName = std::move(f.qualified);
    return n;
}

View trim(View line)
{
    const auto first = line.find_first_not_of(" \t\r");
    if (first == line.npos) return {};
    return line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
}

OutlineNode targetOf(View kind, View name, std::string qualified, int first, int last, View signature)
{
    return {std::string(kind), std::string(name), std::move(qualified), first, last, first, 0, 0, scan::collapse(signature), {}};
}

struct Header { View kind, name; };

Header namedHeader(View text)
{
    const auto word = text.find_first_of(" \t");
    const auto kind = text.substr(0, word);
    if (word == text.npos) return {};
    if (kind != "class" && kind != "struct" && kind != "namespace" && kind != "enum" && kind != "interface")
        return {};
    auto rest = trim(text.substr(word));
    if (kind == "enum" && (rest.starts_with("class ") || rest.starts_with("struct ")))
        rest = trim(rest.substr(rest.find(' ')));
    std::size_t end = 0;
    while (end < rest.size() && identChar(rest[end])) ++end;
    return end == 0 ? Header{} : Header{kind, rest.substr(0, end)};
}

bool inBlock(const std::vector<OutlineNode>& blocks, std::size_t& next, int line)
{
    while (next < blocks.size() && blocks[next].last < line) ++next;
    return next < blocks.size() && blocks[next].first <= line;
}

void braceTargets(Outline& outline, const std::vector<View>& raw, const std::vector<View>& lines)
{
    struct Frame {
        int depth;
        std::size_t target;
    };
    std::vector<OutlineNode> targets;
    detail::leadingTargets(targets, raw, detail::kCFamilyLeading);
    std::vector<Frame> stack;
    int depth = 0;
    std::size_t block = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const int number = static_cast<int>(i) + 1;
        bool opens = false;
        const int delta = braceDelta(lines[i], opens);
        const auto line = trim(lines[i].substr(0, lines[i].find("//")));
        if (!inBlock(outline.nodes, block, number) && !line.empty()) {
            const bool braceBelow = line == "{" && i > 0;
            const auto heading = braceBelow ? trim(lines[i - 1]) : line;
            const auto header = namedHeader(heading);
            if (!header.name.empty() && opens && delta >= 0) {
                const auto qualified = stack.empty() ? std::string(header.name)
                    : targets[stack.back().target].qualifiedName + "::" + std::string(header.name);
                const int first = braceBelow ? number - 1 : number;
                targets.push_back(targetOf(header.kind, header.name, qualified, first, delta == 0 ? number : 0, heading));
                if (delta > 0) stack.push_back({depth, targets.size() - 1});
            } else if (line.ends_with(';') && !opens && delta == 0 && !line.starts_with('#')) {
                std::string name;
                if (functionLike(line)) name = signatureName(line);
                else if (!stack.empty() && depth == stack.back().depth + 1 &&
                         (targets[stack.back().target].kind == "class" || targets[stack.back().target].kind == "struct")) {
                    const auto head = line.substr(0, line.find_first_of("=[;"));
                    const auto candidate = lastIdent(head);
                    if (candidate.size() < trim(head).size()) name = candidate;
                }
                if (!name.empty()) {
                    const auto qualified = stack.empty() ? name : targets[stack.back().target].qualifiedName + "::" + name;
                    targets.push_back(targetOf("declaration", name, qualified, number, number, line));
                }
            }
        }
        depth += delta;
        while (!stack.empty() && stack.back().depth >= depth) {
            auto& target = targets[stack.back().target];
            target.last = target.closer = number;
            stack.pop_back();
        }
    }
    outline.partial = outline.partial || !stack.empty();
    if (detail::mergeOutlineTargets(outline, std::move(targets))) outline.partial = true;
}

class BracesProvider final : public OutlineProvider
{
public:
    [[nodiscard]] std::string name() const override { return "braces@5"; }
    [[nodiscard]] bool legacy() const override { return true; }
    [[nodiscard]] Outline outline(std::string_view text) const override { return outline(text, OutlineDetail::blocks); }

    [[nodiscard]] Outline outline(std::string_view text, OutlineDetail detail) const override
    {
        const auto raw = splitViews(text);
        // A text with no "/*" has no block comment to blank: it is scanned as it is, with no copy (the cost of R-BLK-5 is paid by the texts that have one).
        std::string blanked;
        std::vector<View> blankedLines;
        if (text.find("/*") != View::npos) {
            blanked = blankBlockComments(text, raw);
            blankedLines.reserve(raw.size());
            for (const View l : raw) blankedLines.emplace_back(blanked.data() + (l.data() - text.data()), l.size());
        }
        const auto& lines = blankedLines.empty() ? raw : blankedLines;
        Outline out;
        out.provider = name();
        int depth = 0;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            bool opens = false;
            const int d = braceDelta(lines[i], opens);
            // Allman style: the signature is on the line before a lone '{'.
            const auto firstNb = firstNonBlank(lines[i]);
            const bool loneBrace = firstNb != View::npos && lines[i][firstNb] == '{' && firstNonBlank(lines[i].substr(firstNb + 1)) == View::npos;
            const bool allman = loneBrace && i > 0 && lines[i - 1].find('(') != View::npos && lines[i - 1].find('{') == View::npos && lines[i - 1].find(';') == View::npos && functionLike(lines[i - 1]);
            if (opens && d > 0 && (allman || functionLike(lines[i]))) {
                const int start = depth;
                const std::size_t sig = allman ? i - 1 : i;
                int dd = depth + d;
                std::size_t j = i;
                while (dd > start && j + 1 < lines.size()) { ++j; bool o2 = false; dd += braceDelta(lines[j], o2); }
                if (dd <= start) out.nodes.push_back(toNode({static_cast<int>(sig) + 1, static_cast<int>(i) + 2, static_cast<int>(j) + 1, signatureName(lines[sig])}, raw));   // the closing line stays visible
                else out.partial = true;
                depth = dd;
                i = j;
                continue;
            }
            if (opens && d == 0) {   // braces opened and closed on this line: a function written on one line, or the body alone under its signature
                const bool oneLine = functionLike(lines[i]) && ((lines[i].find('}') != View::npos && lines[i].find(';') != View::npos && lines[i].find('{') < lines[i].rfind('}')) || definesOnOneLine(lines[i]));
                const bool bodyAlone = !oneLine && firstNb != View::npos && lines[i][firstNb] == '{' && i > 0 && lines[i - 1].find_first_of("{;") == View::npos && functionLike(lines[i - 1])
                    && definesOnOneLine(std::string(lines[i - 1]) + " " + std::string(lines[i].substr(firstNb)));
                if (oneLine || bodyAlone) {
                    const std::size_t sig = bodyAlone ? i - 1 : i;
                    out.nodes.push_back(toNode({static_cast<int>(sig) + 1, static_cast<int>(i) + 1, static_cast<int>(i) + 1, signatureName(lines[sig])}, raw));   // nothing to fold
                }
            }
            depth += d;
        }
        if (detail == OutlineDetail::foldTargets) braceTargets(out, raw, lines);
        return out;
    }
};

struct BuiltinExtension { View extension, language; };

// The hint only; content signs may overrule it (docs/BLOCK_DISCOVERY.md 4.2). `.h` starts as C++: C++ headers do not parse as C, and the C++ grammar
// reads C declarations. Matching is case-sensitive, so `.C` and `.H` are listed.
constexpr BuiltinExtension kBuiltinExtensions[] = {
    {".py", "python"}, {".cmake", "cmake"}, {".md", "markdown"}, {".markdown", "markdown"}, {".c", "c"},
    {".cc", "cpp"}, {".cpp", "cpp"}, {".cxx", "cpp"}, {".c++", "cpp"}, {".cp", "cpp"}, {".C", "cpp"},
    {".h", "cpp"}, {".hh", "cpp"}, {".hpp", "cpp"}, {".hxx", "cpp"}, {".h++", "cpp"}, {".H", "cpp"},
    {".inl", "cpp"}, {".ipp", "cpp"}, {".tpp", "cpp"}, {".tcc", "cpp"}, {".txx", "cpp"},
    {".ixx", "cpp"}, {".cppm", "cpp"}, {".ccm", "cpp"}, {".cxxm", "cpp"}, {".c++m", "cpp"}, {".mpp", "cpp"},
    {".ino", "cpp"}, {".cu", "cuda"}, {".cuh", "cuda"},
    {".cs", "csharp"}, {".java", "java"}, {".js", "javascript"}, {".mjs", "javascript"}, {".cjs", "javascript"}, {".jsx", "javascript"},
    {".ts", "typescript"}, {".tsx", "typescript"}, {".go", "go"}, {".rs", "rust"}, {".m", "objective-c"}, {".mm", "objective-c"},
    {".swift", "swift"}, {".kt", "kotlin"},
    {".html", "html"}, {".htm", "html"}, {".xhtml", "html"}, {".css", "css"}, {".json", "json"}, {".xml", "xml"},
};

constexpr View kBraceLanguages[] = {"csharp", "java", "typescript", "go", "rust", "objective-c", "swift", "kotlin"};

struct BuiltinAlias { View hint, extension; };

// Hints that are not their own extension: media types, `type` words and the long names fences use.
constexpr BuiltinAlias kBuiltinAliases[] = {
    {"javascript", ".js"}, {"module", ".js"}, {"node", ".js"}, {"text/javascript", ".js"}, {"application/javascript", ".js"},
    {"importmap", ".json"}, {"speculationrules", ".json"}, {"application/json", ".json"}, {"application/ld+json", ".json"}, {"jsonc", ".json"},
    {"text/css", ".css"}, {"text/html", ".html"}, {"text/template", ".html"}, {"python", ".py"}, {"python3", ".py"}, {"c++", ".cpp"},
    {"cuda", ".cu"}, {"csharp", ".cs"}, {"c#", ".cs"}, {"typescript", ".ts"}, {"rust", ".rs"}, {"golang", ".go"}, {"kotlin", ".kt"},
    {"objective-c", ".m"}, {"markdown", ".md"},
};

struct BuiltinSign { View extension, language, pattern; };

// In priority order within an extension. The C++ signs are syntax C does not have; `extern "C"` is deliberately not one.
#define SUB0CANVAS_CPP_SIGNS(extension) \
    {extension, "cpp", "namespace $id {|::"}, {extension, "cpp", "namespace {"}, \
    {extension, "cpp", "template < typename|class|>|int|bool|auto|unsigned|size_t|std"}, \
    {extension, "cpp", "class $id {|:|final"}, {extension, "cpp", "class $id $id {|:|final"}, \
    {extension, "cpp", "struct $id : public|protected|private|virtual"}, {extension, "cpp", "static_cast|reinterpret_cast|const_cast|dynamic_cast <"}, \
    {extension, "cpp", "$id :: $id|~"}, {extension, "cpp", "{|;|} public|private|protected :"}, \
    {extension, "cpp", "using namespace $id"}, {extension, "cpp", "=|return new $id (|[|{|;|::|<"}, \
    {extension, "cpp", "# include < algorithm|array|atomic|chrono|cstddef|cstdint|cstdio|cstdlib|cstring|functional|iostream|map|memory|mutex|optional|" \
                       "set|span|string|string_view|thread|tuple|type_traits|unordered_map|unordered_set|utility|variant|vector >"}

#define SUB0CANVAS_C_KEYWORD_NAMES "new|class|delete|template|namespace|this|typename|private|public|protected"
#define SUB0CANVAS_C_TYPES "int|char|void|long|short|float|double|unsigned|size_t"

constexpr BuiltinSign kBuiltinSigns[] = {
    {".h", "objective-c", "^ @ interface|protocol|implementation|class"},
    SUB0CANVAS_CPP_SIGNS(".h"),
    {".h", "c", SUB0CANVAS_C_TYPES " " SUB0CANVAS_C_KEYWORD_NAMES " ;|,|)|=|["},
    {".h", "c", SUB0CANVAS_C_TYPES " * " SUB0CANVAS_C_KEYWORD_NAMES " ;|,|)|=|["},
    SUB0CANVAS_CPP_SIGNS(".c"),
    SUB0CANVAS_CPP_SIGNS(""),   // a file with no extension, when it also has an include or `#pragma once`
};

#undef SUB0CANVAS_C_TYPES
#undef SUB0CANVAS_C_KEYWORD_NAMES
#undef SUB0CANVAS_CPP_SIGNS

/// A file with no hint, judged by its head: markup and JSON by their opening, C++ by an include or `#pragma once` plus a C++ sign.
std::string sniff(View text)
{
    // An editor's mode line, as extensionless C++ library headers write it.
    const View firstLine = text.substr(0, text.find('\n'));
    if (firstLine.contains("-*- C++ -*-") || firstLine.contains("-*- mode: c++")) return "cpp";
    auto from = text.find_first_not_of(" \t\r\n");
    while (from != View::npos && text.substr(from).starts_with("<!--")) {
        const auto end = text.find("-->", from + 4);
        from = end == View::npos ? View::npos : text.find_first_not_of(" \t\r\n", end + 3);
    }
    if (from == View::npos) return {};
    const View head = text.substr(from, 64);
    const auto opens = [&](View word) {
        return head.size() >= word.size() &&
               std::ranges::equal(head.substr(0, word.size()), word, {}, [](unsigned char c) { return std::tolower(c); });
    };
    if (opens("<!doctype html") || opens("<html")) return "html";
    if (opens("<?xml")) return "xml";
    if (head.front() == '{' || head.front() == '[') {
        const auto next = head.find_first_not_of("{[ \t\r\n", 1);
        if (next != View::npos && head[next] == '"') return "json";
    }
    return {};
}

bool preprocessed(View text)
{
    static const detail::Sign include = detail::parseSign("^ # include|pragma");
    return detail::firstSign(text, {&include}) == 0;
}

const OutlineProvider* builtinProvider(View language)
{
    if (language == "python") return &detail::treeSitterPythonProvider();
    if (language == "cmake") return &detail::treeSitterCMakeProvider();
    if (language == "c") return &detail::treeSitterCProvider();
    if (language == "cpp" || language == "cuda") return &detail::treeSitterCppProvider();   // a CUDA kernel launch is damage inside a body only
    if (language == "javascript") return &detail::treeSitterJavaScriptProvider();
    if (language == "html") return &detail::treeSitterHtmlProvider();
    if (language == "css") return &detail::treeSitterCssProvider();
    if (language == "json") return &detail::treeSitterJsonProvider();
    if (language == "markdown") return &detail::treeSitterMarkdownProvider();
    if (std::ranges::contains(kBraceLanguages, language)) return &bracesProvider();
    return nullptr;
}

bool endsWith(std::string_view s, std::string_view suffix) { return s.size() > suffix.size() && s.substr(s.size() - suffix.size()) == suffix; }

std::string lastComponent(const std::string& s) { return s.substr(s.find_last_of('/') == std::string::npos ? 0 : s.find_last_of('/') + 1); }

/// The interpreter a `#!` line names: `#!/usr/bin/env python3` and `#!/usr/bin/python` both give "python".
std::string interpreterOf(std::string_view shebang)
{
    std::string_view rest = shebang.substr(2);
    std::size_t pos = 0;
    const auto next = [&] {
        while (pos < rest.size() && std::isspace(static_cast<unsigned char>(rest[pos]))) ++pos;
        const auto b = pos;
        while (pos < rest.size() && !std::isspace(static_cast<unsigned char>(rest[pos]))) ++pos;
        return std::string(rest.substr(b, pos - b));
    };
    std::string word = lastComponent(next());
    if (word == "env") word = lastComponent(next());
    while (!word.empty() && (std::isdigit(static_cast<unsigned char>(word.back())) || word.back() == '.')) word.pop_back();   // python3.12 -> python
    return word;
}

}  // namespace

// ---- the registry -------------------------------------------------------------------------------------------------------------------------------------

void Languages::add(std::string language, std::shared_ptr<const OutlineProvider> provider, int priority)
{
    entries_.push_back({std::move(language), std::move(provider), priority});
}

void Languages::detects(const std::string& language, std::vector<std::string> extensions, std::vector<std::string> filenames, std::vector<std::string> interpreters)
{
    detects_.push_back({language, std::move(extensions), std::move(filenames), std::move(interpreters)});
}

void Languages::sign(std::string extension, std::string language, std::string_view pattern)
{
    signs_.push_back({std::move(extension), std::move(language), std::string(pattern)});
}

std::string Languages::detect(std::string_view path, std::string_view text) const
{
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    const auto slash = path.find_last_of("/\\");
    const std::string_view file = slash == std::string_view::npos ? path : path.substr(slash + 1);
    for (const auto& d : detects_)
        if (std::ranges::find(d.filenames, file) != d.filenames.end()) return d.language;
    if (builtins_ && file == "CMakeLists.txt") return "cmake";

    const auto dot = file.rfind('.');
    const std::string_view extension = dot != View::npos && dot > 0 ? file.substr(dot) : std::string_view{};
    std::string hint;
    for (const auto& d : detects_) {
        if (std::ranges::any_of(d.extensions, [&](const std::string& e) { return endsWith(file, e); })) {
            hint = d.language;
            break;
        }
    }
    if (hint.empty() && builtins_ && !extension.empty())
        for (const auto& ext : kBuiltinExtensions)
            if (ext.extension == extension) {
                hint = ext.language;
                break;
            }
    if (hint.empty() && text.starts_with("#!")) {
        const std::string word = interpreterOf(text.substr(0, text.find('\n')));
        if (builtins_ && word == "python") return word;
        if (builtins_ && word == "node") return "javascript";
        for (const auto& d : detects_)
            if (std::ranges::find(d.interpreters, word) != d.interpreters.end()) return d.language;
        return {};
    }
    if (text.empty()) return hint;
    if (hint.empty()) {
        if (auto sniffed = sniff(text); builtins_ && !sniffed.empty()) return sniffed;
        // Prose and logs can quote `a::b`, so only an extensionless file that reads as preprocessed source is searched.
        if (!extension.empty() || file.starts_with('.') || !preprocessed(text)) return {};
    }

    // The content decides: this registry's signs for the extension first, then the built-in ones, in one pass over the text.
    std::vector<detail::Sign> parsed;
    std::vector<View> languages;
    for (const auto& s : signs_)
        if (s.extension == extension) {
            parsed.push_back(detail::parseSign(s.pattern));
            languages.push_back(s.language);
        }
    std::vector<const detail::Sign*> signs;
    for (const auto& s : parsed) signs.push_back(&s);
    if (builtins_) {
        static const auto builtin = [] {
            std::array<detail::Sign, std::size(kBuiltinSigns)> out;
            for (std::size_t i = 0; i < out.size(); ++i) out[i] = detail::parseSign(kBuiltinSigns[i].pattern);
            return out;
        }();
        for (std::size_t i = 0; i < builtin.size(); ++i)
            if (kBuiltinSigns[i].extension == extension) {
                signs.push_back(&builtin[i]);
                languages.push_back(kBuiltinSigns[i].language);
            }
    }
    const auto found = detail::firstSign(text, signs);
    return found < signs.size() ? std::string(languages[found]) : hint;
}

void Languages::alias(std::string hint, std::string extension) { aliases_.emplace_back(std::move(hint), std::move(extension)); }

std::string Languages::detectRegion(std::string_view hint, std::string_view body) const
{
    // The first word, without a fence's `{.name}` dressing or a media type's parameters.
    const auto from = hint.find_first_not_of(" \t{.");
    hint = from == View::npos ? View{} : hint.substr(from);
    std::string word(hint.substr(0, hint.find_first_of(" \t,;}")));
    for (char& c : word) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    std::string extension;
    for (const auto& [name, to] : aliases_)
        if (name == word) extension = to;
    if (extension.empty() && builtins_)
        for (const auto& alias : kBuiltinAliases)
            if (alias.hint == word) {
                extension = alias.extension;
                break;
            }
    if (extension.empty() && !word.empty()) {
        if (word.contains('/')) return word.ends_with("+json") ? "json" : word.contains("template") ? "html" : std::string{};
        extension = "." + word;
    }
    std::string language = detect("region" + extension, body);
    // JSON written where script is expected is JSON, when the whole of it reads as JSON: opening like it is not enough.
    const auto first = body.find_first_not_of(" \t\r\n");
    if (language == "javascript" && first != View::npos && (body[first] == '{' || body[first] == '['))
        if (const auto* json = provider("json"); json && !json->outline(body).partial) return "json";
    return language;
}

namespace {

/// From a region's lines (1-based) to the lines of the text that holds it.
void mapLines(OutlineNode& node, const std::vector<int>& lineOf)
{
    const auto map = [&](int& line) {
        if (line > 0) line = lineOf[std::min(static_cast<std::size_t>(line), lineOf.size()) - 1];
    };
    for (int* line : {&node.first, &node.last, &node.nameLine, &node.bodyFrom, &node.bodyTo, &node.closer}) map(*line);
    for (auto& child : node.children) mapLines(child, lineOf);
}

/// Under the deepest node that holds it whole, in line order; a node that would overlap a sibling is left out.
void place(std::vector<OutlineNode>& siblings, OutlineNode node)
{
    const auto at = std::ranges::find_if(siblings, [&](const OutlineNode& s) { return s.last >= node.first; });
    if (at != siblings.end() && at->first <= node.first && at->last >= node.last) return place(at->children, std::move(node));
    if (at != siblings.end() && at->first <= node.last) return;
    siblings.insert(at, std::move(node));
}

constexpr int kEmbeddingDepth = 3;   ///< a page in a fence in a page: further nesting is left as text

}  // namespace

void Languages::readEmbedded(Outline& outline, std::string_view text, OutlineDetail detail, int depth) const
{
    if (depth >= kEmbeddingDepth || outline.embedded.empty()) return;
    const auto start = [](const EmbeddedRegion& r) { return r.ranges.empty() ? 0 : r.ranges.front().from; };
    std::ranges::sort(outline.embedded, {}, start);
    std::size_t counted = 0;
    int line = 1;
    std::set<std::string> readers;
    std::string body;
    std::vector<int> lineOf;
    for (auto& region : outline.embedded) {
        // The region's text, and the source line each of its lines starts on. Ranges that are out of order or past the end drop the region.
        body.clear();
        lineOf.clear();
        std::size_t at = counted;
        int atLine = line;
        bool usable = !region.ranges.empty(), opensLine = true;
        for (const auto& range : region.ranges) {
            if (range.from < at || range.to < range.from || range.to > text.size()) {
                usable = false;
                break;
            }
            atLine += static_cast<int>(std::ranges::count(text.substr(at, range.from - at), '\n'));
            for (const char c : text.substr(range.from, range.to - range.from)) {
                if (opensLine) lineOf.push_back(atLine);
                opensLine = c == '\n';
                if (opensLine) ++atLine;
                body += c;
            }
            at = range.to;
        }
        if (!usable || body.empty()) continue;
        counted = at;
        line = atLine;
        region.language = detectRegion(region.hint, body);
        const OutlineProvider* p = provider(region.language);
        if (!p || (!region.identities && detail == OutlineDetail::blocks)) continue;
        Outline inner = p->outline(body, detail);
        region.provider = inner.provider;
        if (region.identities) readers.insert(inner.provider);
        inner.support = p->legacy() ? OutlineSupport::legacy : OutlineSupport::tree;
        readEmbedded(inner, body, detail, depth + 1);
        outline.partial = outline.partial || inner.partial;
        outline.support = std::max(outline.support, inner.support);
        for (auto& node : inner.nodes) {
            mapLines(node, lineOf);
            place(outline.nodes, std::move(node));
        }
    }
    // The readers of the regions that carry identities are part of what produced this outline: a change in one is a change of provider (4.6).
    for (const auto& reader : readers) outline.provider += "+" + reader;
}

const OutlineProvider* Languages::provider(std::string_view language) const
{
    const Entry* best = nullptr;
    for (const auto& e : entries_)
        if (e.language == language && (!best || e.priority > best->priority)) best = &e;
    if (builtins_ && (!best || best->priority <= 0))
        if (const auto* builtin = builtinProvider(language)) return builtin;
    return best ? best->provider.get() : nullptr;
}

Outline Languages::outline(std::string_view path, std::string_view text, OutlineDetail detail) const
{
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    const std::string language = detect(path, text);
    const OutlineProvider* p = provider(language);
    if (!p) return {language, {}, {}, false, false, OutlineSupport::none, {}};
    Outline o = p->outline(text, detail);
    o.language = language;
    o.support = p->legacy() ? OutlineSupport::legacy : OutlineSupport::tree;
    readEmbedded(o, text, detail, 0);
    return o;
}

const OutlineProvider& bracesProvider() { static const BracesProvider p; return p; }

const Languages& defaultLanguages()
{
    static const Languages languages = [] {
        Languages l;
        l.builtins_ = true;
        return l;
    }();
    return languages;
}

}  // namespace sub0canvas

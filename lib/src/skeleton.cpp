#include "sub0canvas/skeleton.hpp"
#include "sub0canvas/outline.hpp"

#include "scan.hpp"

#include <cctype>
#include <string>
#include <vector>

namespace sub0canvas {

using scan::nameBefore;
using scan::splitLines;

namespace {

/// The parameter names of a C++ signature (`double f(const std::string& s, int n = 2)` -> s, n): the last identifier of each top-level parameter, with
/// defaults dropped. A parameter with no name, `void`, or a declarator this cannot read contributes nothing.
std::vector<std::string> parameterNames(const std::string& signature)
{
    std::vector<std::string> names;
    const auto open = signature.find('(');
    if (open == std::string::npos) return names;
    int depth = 0;
    std::string cur;
    std::vector<std::string> params;
    for (std::size_t i = open + 1; i < signature.size(); ++i) {
        const char c = signature[i];
        if (c == '(' || c == '<' || c == '[' || c == '{') ++depth;
        else if (c == '>' || c == ']' || c == '}') --depth;
        else if (c == ')') { if (depth == 0) break; --depth; }
        if (c == ',' && depth == 0) { params.push_back(cur); cur.clear(); continue; }
        cur.push_back(c);
    }
    params.push_back(cur);
    for (std::string p : params) {
        if (const auto eq = p.find('='); eq != std::string::npos) p.erase(eq);
        while (!p.empty() && std::isspace(static_cast<unsigned char>(p.back()))) p.pop_back();
        std::size_t e = p.size(), b = e;
        while (b > 0 && (std::isalnum(static_cast<unsigned char>(p[b - 1])) || p[b - 1] == '_')) --b;
        const std::string name = p.substr(b, e - b);
        // a name is preceded by a type: something must come before it, and it must not itself be a type keyword standing alone
        const bool hasType = p.find_first_not_of(" \t") < b;
        static const char* const notNames[] = {"void", "int", "double", "float", "bool", "char", "long", "short", "unsigned", "auto", "const", "size_t"};
        bool keyword = false;
        for (const char* k : notNames) if (name == k) keyword = true;
        if (!name.empty() && hasType && !keyword && !std::isdigit(static_cast<unsigned char>(name[0]))) names.push_back(name);
    }
    return names;
}

}  // namespace

Skeleton expandSkeleton(const std::string& declared, const std::string& path)
{
    Skeleton out;
    const auto language = defaultLanguages().detect(path, declared);
    const bool python = language == "python";
    // A page's inline script is script: the placeholder must not bring a C++ include above the doctype (Squad smoke rung S1).
    const bool script = language == "javascript" || language == "typescript" || language == "tsx" || language == "html";
    const bool cpp = language == "cpp" || language == "cuda" || path.ends_with(".mm") || language.empty();
    const auto lines = splitLines(declared);
    struct Decl { std::size_t line; std::string indent, signature, name; };
    std::vector<Decl> decls;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto first = lines[i].find_first_not_of(" \t");
        if (first == std::string::npos || lines[i].compare(first, 2, "@@") != 0) continue;
        Decl d;
        d.line = i;
        d.indent = lines[i].substr(0, first);
        d.signature = lines[i].substr(first + 2);
        d.signature.erase(0, d.signature.find_first_not_of(" \t"));
        while (!d.signature.empty() && (std::isspace(static_cast<unsigned char>(d.signature.back())) || d.signature.back() == '{' || d.signature.back() == ';' || (python && d.signature.back() == ':'))) d.signature.pop_back();
        d.name = nameBefore(d.signature);
        // A member defined outside its class keeps its class (`Parser::parse`): a file may hold `Parser::evaluate` and a free `evaluate` (catalogue row 71).
        if (python || script) { if (const auto c = d.name.rfind(':'); c != std::string::npos) d.name = d.name.substr(c + 1); }
        if (d.name.empty()) { out.error = "line " + std::to_string(i + 1) + " is not a function signature (`@@ " + scan::excerpt(d.signature, 60) + "`): write `@@` then the signature with its parameter list, on one line"; return out; }
        for (const auto& e : decls) if (e.name == d.name && e.indent == d.indent) { out.error = "the function `" + d.name + "` is declared twice (lines " + std::to_string(e.line + 1) + " and " + std::to_string(i + 1) + ")"; return out; }
        decls.push_back(std::move(d));
    }
    if (!decls.empty() && !python && !script && !cpp) {
        out.error = "a skeleton has no placeholder for " + language + ": write the file with FILE, its functions complete";
        return out;
    }
    // C++ file-scope functions get prototypes ahead of the first of them, so sections can call each other whatever their order.
    std::string prototypes;
    std::size_t protoAt = lines.size();
    if (cpp)
        for (const auto& d : decls) {
            if (!d.indent.empty() || nameBefore(d.signature).contains(':') || d.name == "main") continue;
            if (protoAt == lines.size()) protoAt = d.line;
            prototypes += d.signature + ";\n";
        }
    bool needStdexcept = cpp && !decls.empty() && !declared.contains("<stdexcept>");
    std::size_t lastInclude = lines.size();
    if (needStdexcept) for (std::size_t i = 0; i < lines.size(); ++i) if (lines[i].starts_with("#include")) lastInclude = i;
    if (needStdexcept && lastInclude == lines.size()) { out.text += "#include <stdexcept>\n"; needStdexcept = false; }
    std::size_t next = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i == protoAt && !prototypes.empty()) out.text += prototypes + "\n";
        if (next < decls.size() && decls[next].line == i) {
            const Decl& d = decls[next++];
            if (python) out.text += d.indent + d.signature + ":\n" + d.indent + "    raise NotImplementedError(\"not implemented: " + d.name + "\")\n";
            else if (script) out.text += d.indent + d.signature + " {\n" + d.indent + "    throw new Error('not implemented: " + d.name + "');\n" + d.indent + "}\n";
            else {
                // The placeholder is clean under the strictest warnings: every named parameter is used once, and it leaves by throwing on every path.
                out.text += d.indent + d.signature + "\n" + d.indent + "{\n";
                for (const auto& p : parameterNames(d.signature)) out.text += d.indent + "    (void)" + p + ";\n";
                out.text += d.indent + "    throw std::logic_error(\"not implemented: " + d.name + "\");\n" + d.indent + "}\n";
            }
            out.sections.push_back({d.name, d.signature});
            continue;
        }
        out.text += lines[i] + "\n";
        if (needStdexcept && i == lastInclude) out.text += "#include <stdexcept>\n";
    }
    return out;
}

}  // namespace sub0canvas

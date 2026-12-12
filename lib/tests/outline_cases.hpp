#pragma once
// Sample texts and outline checks shared by test_blocks (what a provider returns) and test_folding (what views make of it).
#include "sub0canvas/blocks.hpp"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace outline_cases {

using namespace sub0canvas;

/// Texts of several languages, small enough to be cut at every length.
inline const std::vector<std::pair<std::string, std::string>>& samples()
{
    static const std::vector<std::pair<std::string, std::string>> s = {
        {"a.cpp", "#include <x>\nnamespace n {\nint f(int a)\n{\n    if (a) { return 1; }\n    return 2;\n}\nstruct S { int g() { return 3; } };\nvoid h() { }\n}\n"},
        {"a.py", "import os\n\n\ndef f(a):\n    return a\n\n\nclass P:\n    def g(self):\n        x = 1\n        return x\n\n    async def h(self):\n        pass\n"},
        {"a.rs", "use std::fmt;\nfn first(x: &'a str) -> &'a str {\n    x\n}\nfn parse<T>(s: &str) -> T {\n    s.parse().unwrap()\n}\n"},
        {"a.go", "package p\n\nfunc (p *Parser) Term() float64 {\n\treturn 1\n}\n\nfunc Free(a int) int {\n\treturn a\n}\n"},
        {"a.js", "const add = (a, b) => {\n  return a + b;\n};\nfunction id(x) {\n  return x;\n}\n"},
        {"a.ts", "function id<T>(x: T): T {\n  return x;\n}\nclass C {\n  m(a: number) {\n    return a;\n  }\n}\n"},
        {"a.cpp", "/* { not a block */\nint f() {\n    return 1;\n}\nint g() {\n    return 2;\n}\n"},
    };
    return s;
}

/// The invariants every outline must hold (R-BLK-3): spans inside the file, a node inside its parent, siblings in order and disjoint, the name line inside the span.
inline void checkNesting(const std::vector<OutlineNode>& nodes, int lo, int hi, int lines, bool& ok)
{
    int previousEnd = lo - 1;
    for (const auto& n : nodes) {
        if (n.first < 1 || n.last < n.first || n.last > std::max(lines, 1) || n.first < lo || n.last > hi || n.first <= previousEnd) ok = false;
        if (n.nameLine < n.first || n.nameLine > n.last) ok = false;
        if (n.bodyFrom != 0 && (n.bodyFrom < n.first || n.bodyTo > n.last || n.bodyTo < n.bodyFrom)) ok = false;
        checkNesting(n.children, n.first, n.last, lines, ok);
        previousEnd = n.last;
    }
}

inline int lineCount(const std::string& text)
{
    int n = 0;
    for (std::size_t i = 0; i < text.size(); ++i) if (text[i] == '\n' || (i + 1 == text.size())) ++n;
    return n;
}

inline bool wellFormed(const Outline& o, const std::string& text)
{
    bool ok = true;
    checkNesting(o.nodes, 1, std::max(lineCount(text), 1), lineCount(text), ok);
    return ok;
}

/// The names of the nodes of one file, in order.
inline std::vector<std::string> namesOf(const std::string& path, const std::string& text)
{
    std::vector<std::string> names;
    for (const auto& n : defaultLanguages().outline(path, text).nodes) names.push_back(n.name);
    return names;
}

}  // namespace outline_cases

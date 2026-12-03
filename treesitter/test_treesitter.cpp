// The optional tree-sitter provider (docs/BLOCK_DISCOVERY.md section 7): spans on valid Python, and recovery from half-written text.
#include "sub0platform/testing/check.hpp"
#include "sub0canvas/treesitter.hpp"

#include <string>
#include <vector>

using namespace sub0canvas;

namespace {

/// "name first-nameLine-bodyFrom-last" for each node, a node's children in braces.
std::string shape(const std::vector<OutlineNode>& nodes)
{
    std::string out;
    for (const auto& n : nodes) {
        out += n.qualifiedName + " " + std::to_string(n.first) + "-" + std::to_string(n.nameLine) + "-" + std::to_string(n.bodyFrom) + "-" + std::to_string(n.last);
        if (!n.children.empty()) out += " {" + shape(n.children) + "}";
        out += ";";
    }
    return out;
}

const std::string kModule = R"py(import os

@cache
def first(a,
          b):
    return a

class Engine:
    def start(self):
        def inner():
            pass
        return inner

    def stop(self):
        text = """
def phantom():
"""
        return text

def last():
    return 1
)py";

const std::string kShape = "first 3-4-6-6;start 9-9-10-12;stop 14-14-15-18;last 20-20-21-21;";

std::string replaced(std::string text, const std::string& from, const std::string& to)
{
    text.replace(text.find(from), from.size(), to);
    return text;
}

}  // namespace

int main()
{
    const auto provider = treeSitterPythonProvider();
    CHECK_EQ(provider->name(), std::string("treesitter-python@1"));

    {   // valid text: decorators, a signature over two lines, a nested function inside its owner, a def inside a string
        const Outline o = provider->outline(kModule);
        CHECK(!o.partial);
        CHECK_EQ(shape(o.nodes), kShape);
        CHECK_EQ(shape(provider->outline(kModule, OutlineDetail::foldTargets).nodes),
                 std::string("first 3-4-6-6;Engine 8-8-0-18 {start 9-9-10-12;stop 14-14-15-18;};last 20-20-21-21;"));
        std::string crlf;
        for (const char c : kModule) crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
        CHECK_EQ(shape(provider->outline(crlf).nodes), kShape);
    }
    // half-written text: every other function keeps its span, and the outline says it is partial
    for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{
             {"        return inner", "        return inner ("},
             {"        return inner", "        x = \"\"\""},
             {"        return inner", "        result = call(first, [second,"},
             {"        return inner", "        if ready"},
             {"        return inner", "        name = \"abc"}}) {
        // (the string loses its `def`: in damaged text the recovery cuts on the text of a line, so one inside a string can be read as a declaration)
        const Outline o = provider->outline(replaced(replaced(kModule, "def phantom():", "phantom"), from, to));
        CHECK(o.partial);
        CHECK_EQ(shape(o.nodes), kShape);
    }
    {   // the declaration being typed keeps its block, and one declaration never takes a whole damaged file
        const Outline typing = provider->outline("def f(a, b\n    return a\n\ndef g():\n    return 1\n");
        CHECK(typing.partial);
        CHECK_EQ(shape(typing.nodes), std::string("f 1-1-2-2;g 4-4-5-5;"));
        const Outline inside = provider->outline("class A:\n    def m(self): x = (\nCONST = 1\n");
        CHECK(shape(inside.nodes).starts_with("m 2-2-"));
        const Outline guarded = provider->outline("def a():\n    return 1\nif X:\n    def b():\n        pass\n    def c(:\n        pass\n");
        CHECK_EQ(shape(guarded.nodes), std::string("a 1-1-2-2;b 4-4-5-5;c 6-6-7-7;"));
    }
    {   // total: no text, an unfinished declaration, deep nesting
        CHECK(provider->outline("").nodes.empty());
        CHECK(provider->outline("def (\n").partial);
        std::string deep;
        for (int i = 0; i < 300; ++i) deep += std::string(static_cast<std::size_t>(i), ' ') + "def f():\n";
        CHECK(provider->outline(deep).nodes.size() <= 1);
        CHECK(!provider->outline("x = " + std::string(20000, '(') + std::string(20000, ')') + "\n").partial);
    }
    {   // a caller chooses it through the registry
        Languages languages;
        languages.detects("python", {".py"});
        languages.add("python", provider, 1);
        CHECK_EQ(languages.outline("a.py", kModule).provider, std::string("treesitter-python@1"));
    }
    return finish();
}

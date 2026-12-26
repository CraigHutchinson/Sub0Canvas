// The `blocks` module on its own (docs/REQUIREMENTS.md, R-BLK): every provider is total, deterministic and returns well-formed nesting, the language is
// detected from the path, filename and first line, and region markers nest over the outline.
#include "sub0platform/testing/check.hpp"
#include "sub0canvas/blocks.hpp"
#include "sub0canvas/markers.hpp"
#include "outline_cases.hpp"
#include "scan.hpp"
#include "text_chunk.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <print>
#include <ranges>
#include <string>
#include <vector>

using namespace sub0canvas;
using namespace outline_cases;

int main()
{
    {   // F2: structural targets and function identity use the same outline provider and distinct projections.
        const auto& languages = defaultLanguages();
        const std::string cpp = "// License\n#include <array>\nnamespace demo {\nclass Engine\n{\npublic:\n"
                                "    void start();\n    int run() { return 1; }\nprivate:\n"
                                "    int count;\n};\nenum class Mode {\n    live,\n};\n}\n";
        const auto blocks = languages.outline("engine.cpp", cpp);
        const auto folds = languages.outline("engine.cpp", cpp, OutlineDetail::foldTargets);
        CHECK(blocks.nodes.size() == 1 && blocks.nodes.front().qualifiedName == "demo::Engine::run");   // qualified by its namespace and class
        CHECK(wellFormed(folds, cpp));
        CHECK_EQ(folds.nodes.size(), std::size_t{3});
        if (folds.nodes.size() == 3) {
            CHECK(folds.nodes[0].kind == "boilerplate" && folds.nodes[0].name == "#header");
            CHECK(folds.nodes[1].name == "#includes");
            const auto& ns = folds.nodes[2];
            CHECK(ns.kind == "namespace" && ns.name == "demo" && ns.last == 15);
            CHECK_EQ(ns.children.size(), std::size_t{2});
            if (ns.children.size() == 2) {
                const auto& engine = ns.children[0];
                CHECK(engine.kind == "class" && engine.qualifiedName == "demo::Engine" && engine.first == 4 && engine.last == 11);
                CHECK(ns.children[1].kind == "enum" && ns.children[1].name == "Mode");
                CHECK_EQ(engine.children.size(), std::size_t{2});
                if (engine.children.size() == 2) {
                    const auto& publicMembers = engine.children[0];
                    const auto& privateMembers = engine.children[1];
                    CHECK(publicMembers.kind == "access" && publicMembers.name == "public" && publicMembers.last == 8);
                    CHECK(publicMembers.children.size() == 2 && publicMembers.children[0].kind == "declaration"
                          && publicMembers.children[0].name == "start" && publicMembers.children[1].qualifiedName == "demo::Engine::run");
                    CHECK(privateMembers.kind == "access" && privateMembers.children.size() == 1
                          && privateMembers.children.front().name == "count");
                }
            }
        }

        const std::string python = "# Copyright\nimport sys\n\nclass Engine:\n    class State:\n        pass\n"
                                   "    def run(self):\n        return 1\n\ndef start():\n    return Engine()\n";
        const auto py = languages.outline("engine.py", python, OutlineDetail::foldTargets);
        CHECK(wellFormed(py, python));
        CHECK_EQ(py.nodes.size(), std::size_t{4});
        if (py.nodes.size() == 4) {
            const auto& cls = py.nodes[2];
            CHECK(cls.kind == "class" && cls.name == "Engine" && cls.last == 8);
            CHECK(cls.children.size() == 2 && cls.children[0].qualifiedName == "Engine.State"
                  && cls.children[1].qualifiedName == "Engine.run" && py.nodes[3].name == "start");
        }
        const std::string quoted = "note = \"\"\"\nclass Fake:\n    pass\n\"\"\"\nclass Real:\n    pass\n";
        const auto literal = languages.outline("engine.py", quoted, OutlineDetail::foldTargets);
        // The module name holding the string is listed; nothing written inside the string is.
        CHECK(literal.nodes.size() == 2 && literal.nodes.front().name == "note" && literal.nodes.back().name == "Real");
        const std::string nested = "namespace demo {\n// #region engine\nint run() { return 1; }\n// #endregion\n}\n";
        const auto combined = nestInMarkerRegions(languages.outline("engine.cpp", nested, OutlineDetail::foldTargets), nested, "engine.cpp");
        CHECK(wellFormed(combined, nested) && !combined.partial);
        CHECK(combined.nodes.size() == 1 && combined.nodes[0].kind == "namespace");
        if (!combined.nodes.empty()) {
            const auto& children = combined.nodes[0].children;
            CHECK(children.size() == 1 && children[0].kind == "region" && children[0].name == "engine");
            if (!children.empty()) CHECK(children[0].children.size() == 1 && children[0].children[0].name == "run");
        }


    }
    {   // R-BLK-8: the language comes from the filename, the extension, then the first line; a hidden file called `.py` is not Python.
        const Languages& l = defaultLanguages();
        CHECK_EQ(l.detect("calc/engine.py"), std::string("python"));
        CHECK_EQ(l.detect("tools/run", "#!/usr/bin/env python3"), std::string("python"));
        CHECK_EQ(l.detect("tools/run", "#!/usr/bin/python3.12"), std::string("python"));
        CHECK_EQ(l.detect("tools/run", "#!/bin/sh"), std::string("bash"));
        CHECK_EQ(l.detect("tools/run", "#!/usr/bin/env ruby"), std::string(""));
        CHECK_EQ(l.detect("tools/run", "#!/usr/bin/env -S python3 -u"), std::string("python"));
        CHECK_EQ(l.detect("tools/run", "#!/usr/bin/env LANG=C node"), std::string("javascript"));
        CHECK_EQ(l.detect("src/a.cpp"), std::string("cpp"));
        CHECK_EQ(l.detect(".py"), std::string(""));
        CHECK_EQ(l.detect("tools/.py"), std::string(""));
        CHECK_EQ(l.detect("lib/example.rs"), std::string("rust"));
        CHECK_EQ(l.detect("ui/example.ts"), std::string("typescript"));
        CHECK_EQ(l.detect("cmd/example.go"), std::string("go"));
        const auto prose = l.outline("guide.md", "# Start ###\nbody\n~~~markdown\n# Example\n~~~\n## Next\nbody\n");
        CHECK(prose.language == "markdown" && prose.provider == "treesitter-markdown@2" && prose.nodes.size() == 2);
        const auto nested = defaultLanguages().outline("a.md", "# Guide\nIntro.\n## Details\nContent.\n", OutlineDetail::foldTargets);
        CHECK_EQ(nested.provider, std::string("treesitter-markdown@2"));
        CHECK_EQ(nested.nodes.size(), std::size_t{1});
        if (!nested.nodes.empty()) {
            CHECK_EQ(nested.nodes.front().last, 4);
            CHECK_EQ(nested.nodes.front().children.size(), std::size_t{1});
        }
        const auto identities = defaultLanguages().outline("a.md", "# Guide\nIntro.\n## Details\nContent.\n");
        CHECK_EQ(identities.nodes.size(), std::size_t{2});
        CHECK_EQ(identities.nodes.front().last, 2);
        CHECK(prose.nodes[0].name == "Start" && prose.nodes[0].first == 1 && prose.nodes[0].last == 5);
        CHECK(prose.nodes[1].name == "Next" && prose.nodes[1].first == 6 && prose.nodes[1].last == 7);
        CHECK(l.provider("python") != nullptr && l.provider("python")->name() == "treesitter-python@4");
        CHECK(l.provider("") == nullptr);
        // the registry is data: a language added by a client wins by priority, and a filename beats an extension
        Languages mine;
        mine.detects("cmake", {".cmake"}, {"CMakeLists.txt"});
        mine.detects("text", {".txt"});
        CHECK_EQ(mine.detect("a/CMakeLists.txt"), std::string("cmake"));
        CHECK_EQ(mine.detect("a/b.txt"), std::string("text"));
        CHECK(mine.provider("cmake") == nullptr);                // no provider: nothing, not a crash
        CHECK(mine.outline("a.cmake", "function(x)\nendfunction()\n").nodes.empty());
        // an extensionless script is outlined by its interpreter's provider
        CHECK_EQ(namesOf("tools/run", "#!/usr/bin/env python3\ndef a():\n    x = 1\n    return x\n"), std::vector<std::string>{"a"});
    }
    {   // R-BLK-8: the path is a hint and the content decides (block discovery spec section 3).
        const Languages& l = defaultLanguages();
        struct Case { const char* path; const char* text; const char* language; };
        const Case cases[] = {
            {"a.c", "int f(void) { return 0; }\n", "c"},
            {"a.c", "class Engine {\npublic:\n  void run();\n};\n", "cpp"},
            {"a.c", "namespace io { int x; }\n", "cpp"},
            {"a.c", "void f() { std::sort(a, b); }\n", "cpp"},
            {"a.c", "#include <vector>\n", "cpp"},
            {"a.c", "struct D : public B { int x; };\n", "cpp"},
            {"a.c", "/* class Engine { */\n// std::vector\nconst char* s = \"a::b\";\nint n = 1'000;\n", "c"},
            {"a.c", "#ifdef __cplusplus\nextern \"C\" {\n#endif\nint f(void);\n#ifdef __cplusplus\n}\n#endif\n", "c"},
            {"a.c", "[[gnu::unused]] static int x;\nvoid f(void) { __asm__(\"nop\" :: \"r\"(x)); }\n", "c"},
            {"a.h", "int f(void);\n", "cpp"},
            {"a.h", "#ifdef __cplusplus\nextern \"C\" {\n#endif\nint f(void);\n#ifdef __cplusplus\n}\n#endif\n", "cpp"},
            {"a.h", "struct node { struct node *next; int class; };\n", "c"},
            {"a.h", "void* operator new(unsigned long);\nclass A {};\n", "cpp"},
            {"a.h", "#import <Foundation/Foundation.h>\n@interface Foo : NSObject\n@end\n", "objective-c"},
            {"a.cpp", "int new_(int x);\n", "cpp"},
            {"a.cu", "__global__ void k() {}\n", "cuda"},
            {"a.inc", "<?php echo A::b; ?>\n", ""},
            {"include/vector", "// -*- C++ -*-\n", "cpp"},
            {"include/thing", "#pragma once\nnamespace a { }\n", "cpp"},
            {"NOTES", "Call Foo::bar to start.\n", ""},
            {"page", "<!-- c -->\n<!DOCTYPE html>\n<html></html>\n", "html"},
            {"data", "{\"a\": 1}\n", "json"},
            {"tools/go", "#!/usr/bin/env node\nconsole.log(1)\n", "javascript"},
        };
        for (const auto& c : cases) {
            const auto got = l.detect(c.path, c.text);
            if (got != c.language) std::println(stderr, "detect {} [{}] -> {}", c.path, c.text, got);
            CHECK_EQ(got, std::string(c.language));
        }
        // Signs are data: a registry adds its own, and they are tried first.
        Languages mine;
        mine.detects("c", {".c"});
        mine.sign(".c", "unity", "TEST_CASE (");
        CHECK_EQ(mine.detect("t.c", "TEST_CASE(adds) {}\n"), std::string("unity"));
        CHECK_EQ(mine.detect("t.c", "int x; /* TEST_CASE( */\n"), std::string("c"));
        // R-BLK-15: how well each file is read is said, apart from damage and from an empty outline.
        CHECK(l.outline("x.java", "class A {}\n").support == OutlineSupport::tree);
        CHECK(l.outline("x.zig", "fn a() void {}\n").support == OutlineSupport::none);
        CHECK(l.outline("x.zig", "fn a() void {\n}\n").nodes.empty());
        CHECK(l.outline("x.py", "").support == OutlineSupport::tree);
        CHECK(l.outline("x.cpp", "").support == OutlineSupport::tree);
    }
    {   // One file, several languages (4.8): each region is read as what it holds, at the page's own lines.
        const Languages& l = defaultLanguages();
        const std::string page = "<!DOCTYPE html>\n"                                  // 1
                                 "<html>\n"                                           // 2
                                 "<head>\n"                                           // 3
                                 "<style>\n"                                          // 4
                                 "  .counter { color: red; }\n"                       // 5
                                 "</style>\n"                                         // 6
                                 "<script type=\"application/ld+json\">\n"            // 7
                                 "{ \"name\": \"x\" }\n"                               // 8
                                 "</script>\n"                                        // 9
                                 "</head>\n"                                          // 10
                                 "<body>\n"                                           // 11
                                 "<div id=\"app\">\n"                                   // 12
                                 "<script>\n"                                         // 13
                                 "  function render() {\n"                            // 14
                                 "    return 1;\n"                                    // 15
                                 "  }\n"                                              // 16
                                 "</script>\n"                                        // 17
                                 "</div>\n"                                           // 18
                                 "</body>\n"                                          // 19
                                 "</html>\n";                                         // 20
        const auto o = l.outline("index.html", page);
        CHECK(o.language == "html" && o.support == OutlineSupport::tree && !o.partial && wellFormed(o, page));
        CHECK_EQ(o.embedded.size(), std::size_t{3});
        if (o.embedded.size() == 3)
            CHECK(o.embedded[0].language == "css" && o.embedded[1].language == "json" && o.embedded[2].language == "javascript");
        std::vector<std::string> seen;
        const auto walk = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
            for (const auto& n : nodes) {
                seen.push_back(n.name + "@" + std::to_string(n.first));
                self(self, n.children);
            }
        };
        walk(walk, o.nodes);
        CHECK_EQ(seen, (std::vector<std::string>{"head@3", "style@4", ".counter@5", "script@7", "body@11", "app@12", "script@13", "render@14"}));
        // JSON where script is expected is JSON only when the whole of it reads as JSON.
        CHECK_EQ(l.detectRegion("javascript", "[1, 2]"), std::string("json"));
        CHECK_EQ(l.detectRegion("javascript", "[1, 2].forEach(f)"), std::string("javascript"));
        CHECK_EQ(l.detectRegion("text/x-unknown", "a"), std::string(""));
        CHECK_EQ(l.detectRegion("c", "class A {};"), std::string("cpp"));   // a fence marked c holding C++
        CHECK_EQ(l.detectRegion("", "#!/usr/bin/env python3\n"), std::string("python"));

        // Markdown: fenced code folds in its own language, also inside a quote, and never moves an identity block.
        const std::string doc = "# Guide\n"            // 1
                                "\n"                    // 2
                                "> ```py\n"             // 3
                                "> def a():\n"          // 4
                                ">     return 1\n"      // 5
                                "> ```\n"               // 6
                                "```c\n"                // 7
                                "class A {\n"           // 8
                                "  void f() {\n"        // 9
                                "  }\n"                 // 10
                                "};\n"                  // 11
                                "```\n";                // 12
        const auto blocks = l.outline("a.md", doc);
        CHECK(blocks.nodes.size() == 1 && blocks.nodes[0].children.empty() && blocks.provider == "treesitter-markdown@2");
        const auto folds = l.outline("a.md", doc, OutlineDetail::foldTargets);
        CHECK(wellFormed(folds, doc) && folds.embedded.size() == 2);
        if (folds.embedded.size() == 2) CHECK(folds.embedded[0].language == "python" && folds.embedded[1].language == "cpp");
        seen.clear();
        walk(walk, folds.nodes);
        CHECK(std::ranges::contains(seen, "a@4") && std::ranges::contains(seen, "A@8") && std::ranges::contains(seen, "f@9"));
    }
    {   // A format the library has never heard of plugs in the same way: it only says where its regions are and what it calls them.
        struct Notebook final : OutlineProvider
        {
            std::string name() const override { return "notebook@1"; }
            Outline outline(std::string_view text) const override
            {
                Outline out;
                out.provider = name();
                for (auto at = text.find("%% "); at != text.npos; at = text.find("%% ", at + 3)) {
                    const auto eol = text.find('\n', at);
                    const auto next = text.find("%% ", eol);
                    out.embedded.push_back({{{eol + 1, next == text.npos ? text.size() : next}}, std::string(text.substr(at + 3, eol - at - 3)), true, {}, {}});
                }
                return out;
            }
        };
        Languages mine = defaultLanguages();
        mine.detects("notebook", {".nb"});
        mine.add("notebook", std::make_shared<Notebook>(), 1);
        const auto o = mine.outline("a.nb", "%% py\ndef a():\n    return 1\n%% cpp\nint f() {\n    return 2;\n}\n");
        CHECK(o.provider == "notebook@1+treesitter-cpp@2+treesitter-python@4");
        CHECK(o.nodes.size() == 2 && o.nodes[0].name == "a" && o.nodes[0].first == 2 && o.nodes[1].name == "f" && o.nodes[1].first == 5);
    }
    {   // The registry (block discovery spec S17, S18, S64, S65).
        struct Named final : OutlineProvider
        {
            explicit Named(std::string n) : n(std::move(n)) {}
            std::string name() const override { return n; }
            Outline outline(std::string_view) const override { return {{}, n, {}}; }
            std::string n;
        };
        Languages mine = defaultLanguages();
        mine.detects("notes", {".nt"});
        mine.add("notes", std::make_shared<Named>("first@1"), 1);
        mine.add("notes", std::make_shared<Named>("tied@1"), 1);
        CHECK(mine.outline("a.nt", "x").provider == "first@1");
        mine.add("notes", std::make_shared<Named>("higher@1"), 2);
        CHECK(mine.outline("a.nt", "x").provider == "higher@1");
        // A built-in is used when no added entry is above 0.
        const std::string builtin = defaultLanguages().outline("a.py", "x = 1\n").provider;
        mine.add("python", std::make_shared<Named>("quiet@1"), 0);
        CHECK(mine.outline("a.py", "x = 1\n").provider == builtin);
        mine.add("python", std::make_shared<Named>("loud@1"), 1);
        CHECK(mine.outline("a.py", "x = 1\n").provider == "loud@1");
        // An alias says what a region's hint stands for.
        CHECK(mine.detectRegion("snake", "").empty());
        mine.alias("snake", ".py");
        CHECK(mine.detectRegion("snake", "") == "python");
        // A byte order mark is not part of the text, and a sign of more than eight items never matches.
        CHECK(defaultLanguages().detect("tool", "\xef\xbb\xbf#!/usr/bin/env python3\n") == "python");
        CHECK(defaultLanguages().outline("a.py", "\xef\xbb\xbf" "def f():\n    return 1\n").nodes.size() == 1);
        mine.sign(".nt", "eight", "a b c d e f g h");
        mine.sign(".nt", "nine", "i j k l m n o p q");
        CHECK(mine.detect("a.nt", "a b c d e f g h\n") == "eight");
        CHECK(mine.detect("a.nt", "i j k l m n o p q\n") == "notes");
    }
    {   // R-BLK-1: total and deterministic on every prefix of every sample and on noise; R-BLK-3: well-formed nesting.
        std::uint32_t seed = 12345;
        const auto next = [&] { seed = seed * 1664525u + 1013904223u; return seed >> 16; };
        const std::string alphabet = "{}()\"'`/*#\\ \n\tdef;:<>=a1";
        bool ok = true, again = true;
        for (const auto& [path, text] : samples())
            for (std::size_t n = 0; n <= text.size(); ++n) {
                const std::string cut = text.substr(0, n);
                const Outline o = defaultLanguages().outline(path, cut);
                ok = ok && wellFormed(o, cut) && wellFormed(defaultLanguages().outline(path, cut, OutlineDetail::foldTargets), cut);
                again = again && o.nodes.size() == defaultLanguages().outline(path, cut).nodes.size();
            }
        for (int round = 0; round < 300; ++round) {
            std::string noise;
            for (std::uint32_t k = next() % 120; k > 0; --k) noise += alphabet[next() % alphabet.size()];
            for (const char* path : {"x.cpp", "x.py", "x.rs", "x.go", "x.js", "x.c", "x.h", "x.html", "x.md", "x.css", "x.json", "x.ts", "x.tsx", "x.java",
                                     "x.cs", "x.kt", "x.swift", "x.m"}) ok = ok && wellFormed(defaultLanguages().outline(path, noise), noise);
        }
        CHECK(ok);
        CHECK(again);
        CHECK(defaultLanguages().outline("a.cpp", "").nodes.empty());
        CHECK(defaultLanguages().outline("a.py", "\n\n").nodes.empty());
    }
    {   // R-BLK-5: a brace inside a block comment never opens a block; the functions after it are still found.
        CHECK_EQ(namesOf("a.cpp", "/* { not a block */\nint f() {\n    return 1;\n}\nint g() {\n    return 2;\n}\n"), (std::vector<std::string>{"f", "g"}));
        CHECK_EQ(namesOf("a.cpp", "/*\n * a { across\n * lines\n */\nint f() {\n    return 1;\n}\n"), std::vector<std::string>{"f"});
        CHECK_EQ(namesOf("a.cpp", "int f() { /* } */\n    return 1;\n}\n"), std::vector<std::string>{"f"});   // a closing brace in a trailing comment
        CHECK_EQ(namesOf("a.cpp", "const char* s = \"/*\";\nint f() {\n    return 1;\n}\n"), std::vector<std::string>{"f"});   // a comment opener inside a string
        // a `{` inside a comment in a function body used to leave the function open to the end of the file, so it and every later function vanished
        CHECK_EQ(namesOf("a.cpp", "int f() {\n    /* { */\n    return 1;\n}\nint g() {\n    return 2;\n}\n"), (std::vector<std::string>{"f", "g"}));
        CHECK_EQ(namesOf("a.cpp", "int f() {\n    /*\n     * unbalanced {\n     */\n    return 1;\n}\nint g() {\n    return 2;\n}\n"), (std::vector<std::string>{"f", "g"}));
        CHECK_EQ(namesOf("a.cpp", "/* int fake() { */\nint f() {\n    return 1;\n}\n"), std::vector<std::string>{"f"});   // a signature inside a comment is not one
    }
    {   // R-BLK-4: a node that carries an identity has a name. Line scanners once gave empty names; each of these now names every function.
        CHECK_EQ(namesOf("a.rs", "fn parse<T>(s: &str) -> T {\n    s.parse().unwrap()\n}\n"), std::vector<std::string>{"parse"});
        CHECK_EQ(namesOf("a.ts", "function id<T>(x: T): T {\n  return x;\n}\n"), std::vector<std::string>{"id"});
        CHECK_EQ(namesOf("a.js", "const add = (a, b) => {\n  return a + b;\n};\n"), std::vector<std::string>{"add"});
        CHECK_EQ(namesOf("a.go", "func (p *Parser) Term() float64 {\n\treturn 1\n}\n"), std::vector<std::string>{"Term"});
        // more shapes of the same faults: modifiers and wrappers, function expressions, typed bindings, Go generics; C++ operators unchanged
        CHECK_EQ(namesOf("a.rs", "pub async fn load<T: Into<String>>(s: T) -> Vec<T> {\n    todo!()\n}\n"), std::vector<std::string>{"load"});
        CHECK_EQ(namesOf("a.ts", "export const handler: Handler = async (req, res) => {\n  return 1;\n};\n"), std::vector<std::string>{"handler"});
        CHECK_EQ(namesOf("a.js", "let f = function (a) {\n  return a;\n};\n"), std::vector<std::string>{"f"});
        CHECK_EQ(namesOf("a.go", "func Map[T any](xs []T) []T {\n\treturn xs\n}\n"), std::vector<std::string>{"Map"});
        CHECK_EQ(namesOf("a.go", "func (s Stack[T]) Push(x T) {\n\ts.items = append(s.items, x)\n}\n"), std::vector<std::string>{"Push"});
        const auto goQ = defaultLanguages().outline("a.go", "func (p *Parser) Term() float64 {\n\treturn 1\n}\nfunc Term() int {\n\treturn 2\n}\n");
        CHECK_EQ(goQ.nodes.size(), static_cast<std::size_t>(2));   // the method and the free function of one name stay two addressable blocks
        if (goQ.nodes.size() == 2) CHECK(goQ.nodes[0].qualifiedName == "Parser.Term" && goQ.nodes[1].qualifiedName == "Term");
        CHECK_EQ(namesOf("a.cpp", "bool operator<(const A& a, const A& b) {\n    return true;\n}\ntemplate <class T>\nT id(T x) {\n    return x;\n}\n"), (std::vector<std::string>{"operator<", "id"}));   // named, not left empty
    }
    {   // region-markers-nest: `// #region <id>` ... `// #endregion` are `region` nodes, nested as written, each function in its innermost one
        const std::string js = "// #region app\n"
                               "// #region app.core\n"
                               "function clamp(v) {\n  return v;\n}\n"
                               "function lerp(a) {\n  return a;\n}\n"
                               "// #endregion\n"
                               "// #region app.games\n"
                               "  // #region app.games.racer\n"
                               "function drive() {\n  return 1;\n}\n"
                               "  // #endregion\n"
                               "// #endregion app.games\n"
                               "// #endregion\n"
                               "function after() {\n  return 2;\n}\n";
        const Outline plain = defaultLanguages().outline("a.js", js);
        const Outline o = nestInMarkerRegions(plain, js);
        bool ok = true;
        checkNesting(o.nodes, 1, lineCount(js), lineCount(js), ok);
        CHECK(ok);
        CHECK(!o.markerPartial);
        CHECK_EQ(o.nodes.size(), static_cast<std::size_t>(2));
        if (o.nodes.size() == 2) {
            const OutlineNode& app = o.nodes[0];
            CHECK(app.kind == "region" && app.name == "app" && app.children.size() == 2 && o.nodes[1].name == "after");
            if (app.children.size() == 2) {
                CHECK(app.children[0].name == "app.core" && app.children[0].children.size() == 2 && app.children[0].children[1].name == "lerp");
                const OutlineNode& games = app.children[1];
                CHECK(games.name == "app.games" && games.children.size() == 1 && games.children[0].name == "app.games.racer");
                CHECK(games.children.size() == 1 && games.children[0].children.size() == 1 && games.children[0].children[0].name == "drive");
            }
        }
        // The provider's own outline is unchanged: regions are asked for. A marker left open, or one that closes nothing, is reported and makes no node.
        CHECK(plain.nodes.size() == 4 && plain.nodes[0].name == "clamp");
        const std::string open = "// #region lost\nfunction f() {\n  return 1;\n}\n";
        const Outline left = nestInMarkerRegions(defaultLanguages().outline("a.js", open), open);
        CHECK(left.markerPartial && left.nodes.size() == 1 && left.nodes[0].name == "f");
        const std::string stray = "// #endregion\n";
        CHECK(nestInMarkerRegions(defaultLanguages().outline("a.js", stray), stray).markerPartial);
    }
    {   // the marker reader holds up (docs/FOLDING.md section 2)
        const auto names = [](const Outline& o) {
            std::string all;
            const auto walk = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
                for (const OutlineNode& n : nodes) {
                    if (n.kind != "region") continue;
                    all += "[" + n.name + "]";
                    self(self, n.children);
                }
            };
            walk(walk, o.nodes);
            return all;
        };
        const auto read = [](const std::string& path, const std::string& text) { return nestInMarkerRegions(defaultLanguages().outline(path, text), text, path); };
        // region-unnamed-marker-keeps-pairing, region-endregion-name-mismatch-partial, region-duplicate-name-reported, region-nesting-dotted-agrees-with-position
        const Outline unnamed = read("a.js", "// #region app\n// #region\nx = 1;\n// #endregion\ny = 2;\n// #endregion\n");
        CHECK(unnamed.markerPartial && unnamed.nodes.size() == 1 && unnamed.nodes[0].last == 6);
        CHECK(read("a.js", "// #region a\n// #endregion b\n").markerPartial);
        CHECK(read("a.js", "// #region a\n// #endregion\n// #region a\n// #endregion\n").markerPartial);
        CHECK(read("a.js", "// #region app\n// #endregion\n// #region app.core\n// #endregion\n").markerPartial);
        CHECK(!read("a.js", "// #region app.core\n// #endregion app.core\n// #region app.games\n// #endregion\n").markerPartial);
        // region-name-first-word-rest-description
        CHECK_EQ(names(read("a.js", "// #region app.core\tloop and timers\n// #endregion\n")), std::string{"[app.core]"});
        // region-markers-per-comment-style
        CHECK_EQ(names(read("a.ts", "//#region a\n//#endregion\n/* #region b */\n/* #endregion */\n")), std::string{"[a][b]"});
        CHECK_EQ(names(read("a.py", "# region a\nx = 1\n# endregion\n#region b\n#endregion\n")), std::string{"[a][b]"});
        CHECK_EQ(names(read("a.cs", "#region a\n#endregion\n")), std::string{"[a]"});
        CHECK_EQ(names(read("a.cpp", "#pragma region a\n#pragma endregion\n")), std::string{"[a]"});
        CHECK_EQ(names(read("a.html", "<!-- #region a -->\n<p>don't</p>\n<!-- #endregion -->\n")), std::string{"[a]"});
        CHECK_EQ(names(read("a.md", "# region of the brain\n")), std::string{});
        // region-marker-in-comment-or-string-ignored
        CHECK_EQ(names(read("a.js", "/*\n// #region c\n// #endregion\n*/\nconst s = `\n// #region t\n// #endregion\n`;\n")), std::string{});
    }
    {   // R-BLK-12: what carries identity is a document's policy; with none, the outline is the provider's own.
        const auto& l = defaultLanguages();
        const auto names = [](const Outline& o) {
            std::string out;
            const auto walk = [&](auto&& self, const std::vector<OutlineNode>& nodes) -> void {
                for (const auto& n : nodes) { out += n.kind + " " + n.qualifiedName + ";"; self(self, n.children); }
            };
            walk(walk, o.nodes);
            return out;
        };
        const std::pair<std::string, std::string> files[] = {
            {"a.py", "class C:\n    def m(self):\n        return 1\n\ndef f():\n    return 2\n"},
            {"a.cpp", "namespace n {\nstruct S {\n    int get() { return 1; }\n};\nint f() { return 2; }\n}\n"},
            {"a.ts", "class C {\n    m() { return 1; }\n}\nfunction f() { return 2; }\n"},
            {"a.go", "package p\n\ntype T struct {\n    x int\n}\n\nfunc (t T) M() int { return t.x }\n"},
            {"a.java", "class C {\n    int m() {\n        return 1;\n    }\n}\n"},
            {"a.rs", "mod m {\n    fn f() -> i32 { 1 }\n}\n"},
            {"CMakeLists.txt", "function(f)\n  message(x)\nendfunction()\n"},
            {"a.sh", "f() {\n  echo\n}\n"},
            {"a.ps1", "class C {\n    [int] M() { return 1 }\n}\nfunction f { 1 }\n"},
            {"a.html", "<main id=\"app\">\n<script>\nfunction f() { return 1; }\n</script>\n<style>\n.a { color: red; }\n</style>\n</main>\n"},
            {"a.css", "@media screen {\n  .a { color: red; }\n}\n"},
            {"a.md", "# One\n\ntext\n\n## Two\n"},
            {"a.json", "{\n  \"jobs\": {\n    \"build\": {\n      \"x\": 1\n    }\n  }\n}\n"},
        };
        for (const auto& [path, text] : files) {
            const auto language = l.detect(path, text);
            const auto plain = l.outline(path, text);
            CHECK_EQ(names(l.identityOutline(path, text, {})), names(plain));
            IdentityPolicy same;
            same.kinds[language] = l.identityKinds(language, {});
            CHECK(l.validate(same).has_value());
            CHECK_EQ(names(l.identityOutline(path, text, same)), names(plain));
            if (path == "a.html") continue;   // its regions are other languages
            const auto kinds = l.identityKinds(language, {});
            const auto walk = [&](auto&& self, const std::vector<OutlineNode>& nodes) -> void {
                for (const auto& n : nodes) { CHECK(std::ranges::find(kinds, n.kind) != kinds.end()); self(self, n.children); }
            };
            walk(walk, plain.nodes);
        }
        CHECK_EQ(names(l.identityOutline("a.py", files[0].second, {{{"python", {"class", "function"}}}})), std::string("class C;function C.m;function f;"));
        CHECK_EQ(names(l.identityOutline("a.py", files[0].second, {{{"python", {"class"}}}})), std::string("class C;"));
        CHECK_EQ(names(l.identityOutline("a.py", files[0].second, {{{"python", {}}}})), std::string());
        CHECK_EQ(names(l.identityOutline("a.cpp", files[1].second, {{{"cpp", {"function", "struct"}}}})),
                 std::string("struct n::S;function n::S::get;function n::f;"));
        CHECK_EQ(names(l.identityOutline("a.json", files[12].second, {{{"json", {"property"}}}})), std::string("property jobs;property jobs/build;") );
        // A region is read under its own language's kinds.
        const auto page = names(l.identityOutline("a.html", files[9].second, {{{"html", {}}}}));
        CHECK(page.contains("function f;") && page.contains("rule .a;") && !page.contains("element"));
        CHECK(!l.validate({{{"python", {"fuction"}}}}).has_value());
        CHECK(!l.validate({{{"cobol", {}}}}).has_value());
        CHECK(l.validate({{{"python", {}}, {"yaml", {"property"}}}}).has_value());
    }
    {   // Pass 1 regressions: block comment backslash, chunk::end wraparound, BOM syntaxErrorCount.
        std::string inside;
        scan::trackMultiline("/* comment \\*/", false, false, inside);
        CHECK(inside.empty());
        CHECK_EQ(chunk::end("hello", 2, std::string_view::npos), std::size_t{5});
        CHECK_EQ(chunk::end("hello", 99, 10), std::size_t{5});
        const auto cppErrors = syntaxErrorCount("ok.cpp", "\xEF\xBB\xBFint f() { return 1; }\n");
        CHECK(cppErrors.has_value() && *cppErrors == 0);
        const auto jsonErrors = syntaxErrorCount("ok.json", "\xEF\xBB\xBF{\"a\": 1}\n");
        CHECK(jsonErrors.has_value() && *jsonErrors == 0);
    }
    return finish();
}

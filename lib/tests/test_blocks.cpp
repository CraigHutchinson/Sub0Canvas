// The `blocks` module on its own (docs/REQUIREMENTS.md, R-BLK): every provider is total, deterministic and returns well-formed nesting, the language is
// detected from the path, filename and first line, and region markers nest over the outline.
#include "sub0platform/testing/check.hpp"
#include "sub0canvas/blocks.hpp"
#include "sub0canvas/markers.hpp"
#include "outline_cases.hpp"

#include <cstdint>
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
        CHECK(literal.nodes.size() == 1 && literal.nodes.front().name == "Real");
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
        CHECK_EQ(l.detect("tools/run", "#!/bin/sh"), std::string(""));
        CHECK_EQ(l.detect("src/a.cpp"), std::string("cpp"));
        CHECK_EQ(l.detect(".py"), std::string(""));
        CHECK_EQ(l.detect("tools/.py"), std::string(""));
        CHECK_EQ(l.detect("lib/example.rs"), std::string("rust"));
        CHECK_EQ(l.detect("ui/example.ts"), std::string("typescript"));
        CHECK_EQ(l.detect("cmd/example.go"), std::string("go"));
        const auto prose = l.outline("guide.md", "# Start ###\nbody\n~~~markdown\n# Example\n~~~\n## Next\nbody\n");
        CHECK(prose.language == "markdown" && prose.provider == "markdown@1" && prose.nodes.size() == 2);
        const auto nested = defaultLanguages().outline("a.md", "# Guide\nIntro.\n## Details\nContent.\n", OutlineDetail::foldTargets);
        CHECK_EQ(nested.provider, std::string("markdown@2"));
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
        CHECK(l.provider("python") != nullptr && l.provider("python")->name() == "treesitter-python@3");
        CHECK(l.provider("")->name() == "braces@5");
        // the registry is data: a language added by a client wins by priority, and a filename beats an extension
        Languages mine;
        mine.detects("cmake", {".cmake"}, {"CMakeLists.txt"});
        mine.detects("text", {".txt"});
        CHECK_EQ(mine.detect("a/CMakeLists.txt"), std::string("cmake"));
        CHECK_EQ(mine.detect("a/b.txt"), std::string("text"));
        CHECK(mine.provider("cmake") == nullptr);                // no provider and no fallback: nothing, not a crash
        CHECK(mine.outline("a.cmake", "function(x)\nendfunction()\n").nodes.empty());
        // an extensionless script is outlined by its interpreter's provider
        CHECK_EQ(namesOf("tools/run", "#!/usr/bin/env python3\ndef a():\n    x = 1\n    return x\n"), std::vector<std::string>{"a"});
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
            for (const char* path : {"x.cpp", "x.py", "x.rs", "x.go", "x.js"}) ok = ok && wellFormed(defaultLanguages().outline(path, noise), noise);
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
    {   // R-BLK-4: a node that carries an identity has a name. The faults of BLOCK_DISCOVERY.md section 2 gave empty names; each of these now names every function.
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
        if (goQ.nodes.size() == 2) CHECK(goQ.nodes[0].qualifiedName == "Parser::Term" && goQ.nodes[1].qualifiedName == "Term");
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
    return finish();
}

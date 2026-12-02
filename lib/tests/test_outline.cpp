// Block discovery behind the provider seam (docs/BLOCK_DISCOVERY.md section 2.1; docs/REQUIREMENTS.md, R-BLK): every provider is total,
// deterministic and returns well-formed nesting; the language is detected from the path, filename and first line; folding is a policy over the outline, so the
// outline never depends on the view asked for; and the faults of BLOCK_DISCOVERY.md section 2 are pinned one by one (each case written first and seen failing).
#include "sub0platform/testing/check.hpp"
#include "sub0canvas/blocks.hpp"
#include "sub0canvas/doc_layers.hpp"
#include "sub0canvas/outline.hpp"

#include <cstdint>
#include <print>
#include <ranges>
#include <string>
#include <vector>

using namespace sub0canvas;

namespace {

/// Texts of several languages, small enough to be cut at every length.
const std::vector<std::pair<std::string, std::string>>& samples()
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
void checkNesting(const std::vector<OutlineNode>& nodes, int lo, int hi, int lines, bool& ok)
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

int lineCount(const std::string& text)
{
    int n = 0;
    for (std::size_t i = 0; i < text.size(); ++i) if (text[i] == '\n' || (i + 1 == text.size())) ++n;
    return n;
}

bool wellFormed(const Outline& o, const std::string& text)
{
    bool ok = true;
    checkNesting(o.nodes, 1, std::max(lineCount(text), 1), lineCount(text), ok);
    return ok;
}

/// The names of the nodes of one file, in order.
std::vector<std::string> namesOf(const std::string& path, const std::string& text)
{
    std::vector<std::string> names;
    for (const auto& n : defaultLanguages().outline(path, text).nodes) names.push_back(n.name);
    return names;
}

}  // namespace

int main()
{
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
        CHECK(prose.nodes[0].name == "Start" && prose.nodes[0].first == 1 && prose.nodes[0].last == 5);
        CHECK(prose.nodes[1].name == "Next" && prose.nodes[1].first == 6 && prose.nodes[1].last == 7);
        CHECK(l.provider("python") != nullptr && l.provider("python")->name() == "indent@2");
        CHECK(l.provider("")->name() == "braces@4");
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
    {   // The seam changes nothing today: foldRegions over the providers equals the regions of the outline for the path, whatever the view (R-BLK-11, R-BLK-12).
        for (const auto& [path, text] : samples()) {
            const bool py = isPythonPath(path);
            for (const bool all : {false, true}) {
                const auto a = foldRegions(text, py, all), b = foldRegionsFor(path, text, all);
                CHECK_EQ(a.size(), b.size());
                for (const auto& [x, y] : std::views::zip(a, b))
                    CHECK(x.first == y.first && x.bodyFrom == y.bodyFrom && x.bodyTo == y.bodyTo && x.name == y.name);
            }
            const Outline once = defaultLanguages().outline(path, text), twice = defaultLanguages().outline(path, text);
            CHECK(once.nodes.size() == twice.nodes.size() && once.provider == twice.provider);
            // a view asked for (a budget, focus lines, open symbols) never moves a block
            (void)foldedView(text, py, {1, 3}, 40);
            (void)sectionView(text, py, {"f"});
            CHECK_EQ(defaultLanguages().outline(path, text).nodes.size(), once.nodes.size());
        }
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
                ok = ok && wellFormed(o, cut);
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
    {   // R-BLK-6: decorators are inside the span of their block; the signature line stays the name line, so views and SYMBOL edits address it as before.
        const std::string py = "class P:\n    @staticmethod\n    @other(1)\n    def term(x):\n        a = 1\n        return a\n\n    def plain(self):\n        a = 1\n        return a\n\n@top\nasync def last(y):\n    a = 1\n    return a\n";
        const auto out = defaultLanguages().outline("a.py", py);
        CHECK_EQ(out.nodes.size(), static_cast<std::size_t>(3));
        if (out.nodes.size() == 3) {
            CHECK(out.nodes[0].first == 2 && out.nodes[0].nameLine == 4 && out.nodes[0].last == 6 && out.nodes[0].name == "term");
            CHECK(out.nodes[1].first == 8 && out.nodes[1].nameLine == 8 && out.nodes[1].name == "plain");   // no decorator: unchanged
            CHECK(out.nodes[2].first == 12 && out.nodes[2].nameLine == 13 && out.nodes[2].name == "last");
        }
        const auto regions = foldRegionsFor("a.py", py, true);
        CHECK_EQ(regions.size(), static_cast<std::size_t>(3));
        if (regions.size() == 3) CHECK(regions[0].first == 4 && regions[0].spanFirst == 2 && regions[1].spanFirst == 8);   // the view's signature line is unchanged
        BlockIndex index;
        index.update("a.py", py);
        const Block* onDecorator = index.at("a.py", 3);
        CHECK(onDecorator != nullptr && onDecorator->name == "term");   // a line of the decorator belongs to the block
        if (onDecorator) CHECK(onDecorator->first == 2 && onDecorator->signature == "def term(x):");
    }
    {   // R-BLK-3, R-BLK-11: a definition is a block whatever its body holds. A function on one line used to need a `;` on that line, so an empty body
        // (`function none() {}`) was no block at all: not listed, not addressable by name, no identity.
        const auto one = [](const std::string& path, const std::string& line, const std::string& name) {
            const auto names = namesOf(path, line + "\n");
            if (names != std::vector<std::string>{name}) std::println("one-line definition not found as `{}`: {}: {}", name, path, line);
            return names == std::vector<std::string>{name};
        };
        CHECK(one("a.js", "export function none() {}", "none"));
        CHECK(one("a.js", "export function pack() { return ''; }", "pack"));
        CHECK(one("a.js", "export function bare() { return '' }", "bare"));        // no semicolon in the body
        CHECK(one("a.js", "function spaced() { }   // nothing yet", "spaced"));
        CHECK(one("a.js", "const noop = () => {}", "noop"));
        CHECK(one("a.js", "  close() {},", "close"));                             // a method of an object literal
        CHECK(one("a.js", "  onClose: () => {},", "onClose"));                    // a property bound to an arrow
        CHECK(one("a.rs", "fn empty() -> HashMap<u8, u8> {}", "empty"));
        CHECK(one("a.ts", "export function typed(a: number = 1): void {}", "typed"));
        CHECK(one("a.cpp", "void f() {}", "f"));
        CHECK(one("a.cpp", "void Parser::reset() const noexcept {}", "reset"));
        CHECK(one("a.cpp", "Parser::Parser(int n) {}", "Parser"));
        CHECK(one("a.cpp", "auto make() -> std::vector<int> { }", "make"));
        CHECK(one("a.rs", "pub fn none<T>(x: T) -> Option<T> {}", "none"));
        CHECK(one("a.go", "func None() {}", "None"));
        CHECK(one("a.go", "func (p *Parser) Reset() {}", "Reset"));
        CHECK(one("a.java", "public void close() throws IOException {}", "close"));
        CHECK(one("a.py", "def f(): pass", "f"));
        CHECK(one("a.py", "def g(): ...", "g"));
        // the brace on a line of its own, opened and closed there
        CHECK_EQ(namesOf("a.cpp", "void f()\n{}\nvoid g()\n{ }\n"), (std::vector<std::string>{"f", "g"}));
        CHECK_EQ(namesOf("a.cpp", "int one()\n{ return 1; }\n"), std::vector<std::string>{"one"});

        // lines that end in braces but define nothing
        for (const char* line : {"foo(a, {})", "const o = make() || {}", "const o = make() ?? {}", "const o = make() ? a : {}", "#define NOOP() {}",
                                 "    : Base(x) {}", "    , other_(y) {}", "    x_(), y_{}", "// void c() {}", "/* void d() {} */", "const s = \"f() {}\"",
                                 "if (x) {}", "while (next()) {}", "for (;;) {}", "    value(Type{}", "foo().bar {}", "run(), {}",
                                 "  now: () => 0, stop: () => {},", "setup(a), teardown {}"}) {
            const auto names = namesOf("a.cpp", std::string(line) + "\n");
            if (!names.empty()) std::println("not a definition, reported as `{}`: {}", names.front(), line);
            CHECK(names.empty());
        }
        CHECK(namesOf("a.cpp", "Parser::Parser()\n    : n_(0)\n{}\n").empty());   // not named after the member initialiser
        // Provisional (docs/DECISIONS.md section 9): a one-line constructor with a member initialiser list and no `;` is not yet a block. The recorded
        // producer output holds one (test_golden_replay), so finding it waits for the re-capture.
        CHECK(namesOf("a.cpp", "    Parser(const std::string& s, bool d) : s_(s), d_{d} {}\n").empty());
        CHECK(namesOf("a.cpp", "    Handle(Handle&& o) noexcept : h_(o.release()) {}\n").empty());
        CHECK(one("a.cpp", "auto name() const -> std::string {}", "name"));

        // The list of definitions (`all`) has them; the editor's folds do not: there is nothing to hide.
        const std::string js = "export function none() {}\nexport function pack() { return ''; }\n";
        const auto all = foldRegions(js, false, true);
        CHECK_EQ(all.size(), static_cast<std::size_t>(2));
        if (all.size() == 2) CHECK(all[0].name == "none" && all[0].first == 1 && all[0].bodyFrom == 1 && all[0].bodyTo == 1 && all[1].first == 2);
        CHECK(foldRegions(js, false).empty());
        CHECK(foldRegions("void f()\n{}\n", false).empty());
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
        CHECK(!o.partial);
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
        CHECK(left.partial && left.nodes.size() == 1 && left.nodes[0].name == "f");
        const std::string stray = "// #endregion\n";
        CHECK(nestInMarkerRegions(defaultLanguages().outline("a.js", stray), stray).partial);
    }
    {   // region-fold-full-file: the whole file, each region outside the open set one line, a function of a folded region openable by name, numbers unmoved
        const std::string page = "const top = 1;\n"                                   // 1
                                 "// #region app.core\n"                                // 2
                                 "function startLoop() {\n  tick();\n}\n"                 // 3-5
                                 "function stopLoop() {\n  halt();\n}\n"                  // 6-8
                                 "// #endregion\n"                                      // 9
                                 "// #region app.games.racer\n"                         // 10
                                 "function drive() {\n  go();\n}\n"                       // 11-13
                                 "// #endregion\n";                                     // 14
        const std::string racer = regionView("a.js", page, {"app.games.racer"});
        CHECK(racer.find("   1| const top = 1;") != std::string::npos);
        CHECK(racer.find("(8 lines folded: 2-9; region app.core: startLoop, stopLoop)") != std::string::npos);
        CHECK(racer.find("tick();") == std::string::npos);
        CHECK(racer.find("  12|   go();") != std::string::npos);
        const std::string both = regionView("a.js", page, {"app.games.racer", "startLoop"});
        CHECK(both.find("   4|   tick();") != std::string::npos);
        CHECK(both.find("   7|   halt();") != std::string::npos);   // a one-line body is never folded (R-VIEW-2)
        CHECK(regionView("a.js", page, {"app.core"}).find("halt();") != std::string::npos);
    }
    {   // the marker reader and the region view hold up (docs/FOLDING.md section 2)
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
        CHECK(unnamed.partial && unnamed.nodes.size() == 1 && unnamed.nodes[0].last == 6);
        CHECK(read("a.js", "// #region a\n// #endregion b\n").partial);
        CHECK(read("a.js", "// #region a\n// #endregion\n// #region a\n// #endregion\n").partial);
        CHECK(read("a.js", "// #region app\n// #endregion\n// #region app.core\n// #endregion\n").partial);
        CHECK(!read("a.js", "// #region app.core\n// #endregion app.core\n// #region app.games\n// #endregion\n").partial);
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
        // region-view-opens-qualified-name, region-view-never-folds-short-bodies, region-view-reports-partial, region-view-crlf-rows
        const std::string two = "// #region a\r\nfunction go() {\r\n  one();\r\n  two();\r\n  three();\r\n}\r\n// #endregion\r\n// #region b\r\nfunction go() {\r\n  4();\r\n  5();\r\n  6();\r\n}\r\n// #endregion\r\n// #region e\r\n// #endregion\r\n";
        const std::string inA = regionView("a.js", two, {"a/go"});
        CHECK(inA.find("one();") != std::string::npos && inA.find("4();") == std::string::npos);
        CHECK(inA.find('\r') == std::string::npos);
        CHECK(inA.find("  15| // #region e") != std::string::npos);
        const std::string which = regionView("a.js", two, {"go"});
        CHECK(which.find("one();") == std::string::npos && which.find("'go' names more than one: a/go, b/go") != std::string::npos);
        CHECK(regionView("a.js", "// #region a\nx\ny\nz\n", {}).find("region markers") != std::string::npos);
        CHECK(inA.find("=== READ: a.js SYMBOL ") != std::string::npos);
        // region-view-python-folds-whole-body
        const std::string py = "# region a\ndef go():\n    one()\n    two()\n    three()\n# endregion\n# region b\ndef stop():\n    four()\n    five()\n    six()\n# endregion\n";
        const std::string openPy = regionView("a.py", py, {"b/stop"});
        CHECK(regionView("a.py", py, {"a"}).find("six()") == std::string::npos);
        CHECK(openPy.find("six()") != std::string::npos && openPy.find("three()") == std::string::npos);
        // region-label-capped-and-nested
        std::string many = "// #region big\n// #region big.inner\n// #endregion\n";
        for (int i = 0; i < 20; ++i) many += "function f" + std::to_string(i) + "() {}\n";
        const std::string label = regionView("a.js", many + "// #endregion\n", {});
        CHECK(label.find("region big: big.inner, f0") != std::string::npos && label.find("more") != std::string::npos && label.find("f19") == std::string::npos);
        // read-symbol-opens-region
        ReadRequest ask;
        ask.path = "a.js";
        ask.symbol = "b";
        CHECK(answerRead(ask, two, false).find("6();") != std::string::npos);
    }
    return finish();
}

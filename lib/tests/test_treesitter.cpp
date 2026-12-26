// The tree-sitter providers (docs/clean/block-discovery/): Python spans and recovery from half-written text, CMake commands, and the C-family
// conformance cases that the default C and C++ outlines must meet.
#include "sub0platform/testing/check.hpp"
#include "sub0canvas/names.hpp"
#include "sub0canvas/blocks.hpp"
#include "sub0canvas/markers.hpp"
#include "treesitter_engine.hpp"

#include <cstdint>
#include <string>
#include <vector>

extern "C" const TSLanguage* tree_sitter_c();
extern "C" const TSLanguage* tree_sitter_cpp();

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

const std::string kShape = "first 3-4-6-6;Engine.start 9-9-10-12;Engine.stop 14-14-15-18;last 20-20-21-21;";

std::string replaced(std::string text, const std::string& from, const std::string& to)
{
    text.replace(text.find(from), from.size(), to);
    return text;
}

}  // namespace

int main()
{
    const auto outline = [](std::string_view text, OutlineDetail detail = OutlineDetail::blocks) {
        return defaultLanguages().outline("fixture.py", text, detail);
    };
    CHECK_EQ(outline("").provider, std::string("treesitter-python@4"));

    {   // valid text: decorators, a signature over two lines, a nested function inside its owner, a def inside a string
        const Outline o = outline(kModule);
        CHECK(!o.partial);
        CHECK_EQ(shape(o.nodes), kShape);
        CHECK_EQ(shape(outline(kModule, OutlineDetail::foldTargets).nodes),
                 std::string("#imports 1-1-0-1;first 3-4-6-6;Engine 8-8-0-18 {Engine.start 9-9-10-12 {Engine.start.inner 10-10-0-10;};Engine.stop 14-14-15-18;};last 20-20-21-21;"));
        std::string crlf;
        for (const char c : kModule) crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
        CHECK_EQ(shape(outline(crlf).nodes), kShape);
    }
    {
        constexpr std::string_view module = R"py("""Request routes.
from imaginary import ghost
"""
from pathlib import Path

def route(path):
    return Path(path)
)py";
        CHECK_EQ(shape(outline(module).nodes), std::string("route 6-6-7-7;"));
        CHECK_EQ(shape(outline(module, OutlineDetail::foldTargets).nodes),
                 std::string("#docstring 1-1-0-3;#imports 4-4-0-4;route 6-6-7-7;"));
        constexpr std::string_view noDocstring = "f\"not a docstring\"\nfrom pathlib import Path\n";
        CHECK(outline(noDocstring, OutlineDetail::foldTargets).nodes.empty());
    }
    // half-written text: every other function keeps its span, and the outline says it is partial
    for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{
             {"        return inner", "        return inner ("},
             {"        return inner", "        x = \"\"\""},
             {"        return inner", "        result = call(first, [second,"},
             {"        return inner", "        if ready"},
             {"        return inner", "        name = \"abc"}}) {
        // (the string loses its `def`: in damaged text the recovery cuts on the text of a line, so one inside a string can be read as a declaration)
        const Outline o = outline(replaced(replaced(kModule, "def phantom():", "phantom"), from, to));
        CHECK(o.partial);
        CHECK_EQ(shape(o.nodes), kShape);
    }
    {   // S27: past 256 KiB a damaged file is not recovered piece by piece: definitions are bounded by indentation, so a signature over two lines, a decorator and a def in a string read differently
        const std::string damaged = "def f(a,\n      b):\n    return a\n\n@deco\ndef g():\n    return \"\"\"\ndef inside():\n    \"\"\"\n\ndef broken(:\n    pass\n";
        const std::string filler = "def pad():\n    return 0\n\n";
        std::string big = damaged;
        while (big.size() <= 256 * 1024) big += filler;
        const Outline small = outline(damaged), large = outline(big);
        CHECK(small.partial && large.partial);
        CHECK_EQ(shape(small.nodes), std::string("f 1-1-3-3;g 6-6-7-7;inside 8-8-9-9;broken 11-11-12-12;"));   // recovered: the signature's two lines, a def in a string kept out
        CHECK(shape(large.nodes).starts_with("f 1-1-2-3;g 5-6-7-7;broken 11-11-12-12;pad 13-13-14-14;"));   // by indentation alone
    }
    {   // the declaration being typed keeps its block, and one declaration never takes a whole damaged file
        const Outline typing = outline("def f(a, b\n    return a\n\ndef g():\n    return 1\n");
        CHECK(typing.partial);
        CHECK_EQ(shape(typing.nodes), std::string("f 1-1-2-2;g 4-4-5-5;"));
        const Outline inside = outline("class A:\n    def m(self): x = (\nCONST = 1\n");
        CHECK(shape(inside.nodes).contains("m 2-2-"));
        const Outline guarded = outline("def a():\n    return 1\nif X:\n    def b():\n        pass\n    def c(:\n        pass\n");
        CHECK_EQ(shape(guarded.nodes), std::string("a 1-1-2-2;b 4-4-5-5;c 6-6-7-7;"));
    }
    {   // Blank lines and complete decorators belong to the declaration. Names preserve UTF-8.
        const auto decorated = outline("# license\n\nfrom a import b\n\n@cache(\n    1)\n\nclass Café:\n"
                                       "    @b\n\n    def élève(\n        self):\n        return 1\n", OutlineDetail::foldTargets);
        CHECK(!decorated.partial);
        CHECK_EQ(shape(decorated.nodes), std::string("#header 1-1-0-1;#imports 3-3-0-3;Café 5-8-0-13 {Café.élève 9-11-13-13;};"));
    }
    {   // Source damage and marker damage can both be reported on the same text.
        const auto partial = markerOutline("partial.py", "# region area\ndef unfinished(\n");
        CHECK(partial.partial && partial.markerPartial);
        const auto balanced = markerOutline("partial.py", "# region area\ndef unfinished(\n# endregion\n");
        CHECK(balanced.partial && !balanced.markerPartial);
    }
    {   // total: no text, an unfinished declaration, deep nesting
        CHECK(outline("").nodes.empty());
        CHECK(outline("def (\n").partial);
        std::string deep;
        for (int i = 0; i < 300; ++i) deep += std::string(static_cast<std::size_t>(i), ' ') + "def f():\n";
        CHECK(outline(deep).nodes.size() <= 1);
        CHECK(!outline("x = " + std::string(20000, '(') + std::string(20000, ')') + "\n").partial);
    }
    {   // Both pinned C-family grammars retain definitions from both branches of a valid conditional.
        constexpr std::string_view intact =
            "#if FEATURE\nint selected(void) { return 1; }\n#else\nint selected(void) { return 2; }\n#endif\n";
        constexpr std::string_view unfinished = "int unfinished(void) {\n    return\n";
        namespace syntax = detail::syntax;
        for (const auto* grammar : {tree_sitter_c(), tree_sitter_cpp()}) {
            const auto lease = syntax::parserFor(grammar);
            TSParser* parser = lease.get();
            CHECK(parser != nullptr);
            if (parser == nullptr) continue;
            const auto valid = syntax::parse(parser, intact);
            CHECK(!syntax::damaged(valid));
            std::vector<int> starts;
            syntax::walk(valid, [&](TSNode node) {
                if (std::string_view(ts_node_type(node)) == "function_definition")
                    starts.push_back(syntax::lineOf(ts_node_start_point(node)));
            });
            CHECK((starts == std::vector<int>{2, 4}));
            CHECK(syntax::damaged(syntax::parse(parser, unfinished)));
            CHECK(!syntax::damaged(syntax::parse(parser, intact)));
        }
    }
    {   // An edit, a grammar switch and uncached large input cannot reuse the wrong tree.
        const auto& c = detail::treeSitterCProvider();
        const auto& cpp = detail::treeSitterCppProvider();
        constexpr auto detail = OutlineDetail::foldTargets;
        const std::string first = "namespace api {\nint item() { return 1; }\n}\n";
        const std::string edited = replaced(first, "item", "next");
        const auto cxx = cpp.outline(first, detail);
        const auto expected = shape(cxx.nodes);
        CHECK(!cxx.partial);
        CHECK_EQ(expected, std::string("api 1-1-0-3 {api::item 2-2-2-2;};"));
        CHECK_EQ(shape(cpp.outline(first, detail).nodes), expected);
        CHECK(shape(c.outline(first, detail).nodes) != expected);
        CHECK_EQ(shape(cpp.outline(first, detail).nodes), expected);
        CHECK_EQ(shape(cpp.outline(edited, detail).nodes), replaced(expected, "item", "next"));
        const std::string overLimit(sub0canvas::detail::syntax::RecentParses::maxInputBytes, ' ');
        CHECK_EQ(shape(cpp.outline(overLimit + edited, detail).nodes), replaced(expected, "item", "next"));
        CHECK_EQ(shape(cpp.outline(first, detail).nodes), expected);
    }
    {   // Definitions in both branches remain separate even with the same address.
        constexpr std::string_view conditional =
            "#if FEATURE\nint selected(void) { return 1; }\n#else\nint selected(void) { return 2; }\n#endif\n";
        for (const auto* provider : {&detail::treeSitterCProvider(), &detail::treeSitterCppProvider()}) {
            const auto projected = provider->outline(conditional);
            CHECK(!projected.partial);
            CHECK_EQ(shape(projected.nodes), std::string("selected 2-2-2-2;selected 4-4-4-4;"));
            const auto damaged = provider->outline("int complete(void) { return 1; }\nint unfinished(void) {\n    return\n");
            CHECK(damaged.partial);
            CHECK_EQ(shape(damaged.nodes), std::string("complete 1-1-1-1;"));
        }
    }
    {   // C++ scope nodes surround the same base blocks used for identity.
        constexpr std::string_view scoped =
            "namespace api {\nclass Engine;\nclass Engine {\npublic:\n    int start() {\n        return 1;\n    }\nprivate:\n    int state;\n};\n}\n";
        const auto& cpp = detail::treeSitterCppProvider();
        const auto blocks = cpp.outline(scoped);
        CHECK(!blocks.partial);
        CHECK_EQ(shape(blocks.nodes), std::string("api::Engine::start 5-5-6-7;"));
        const auto targets = cpp.outline(scoped, OutlineDetail::foldTargets);
        CHECK(!targets.partial);
        CHECK_EQ(shape(targets.nodes), std::string("api 1-1-0-11 {api::Engine 3-3-0-10 {api::Engine::public 4-4-0-7 {api::Engine::start 5-5-6-7;};api::Engine::private 8-8-0-9 {api::Engine::state 9-9-0-9;};};};"));
        const auto definitions = cpp.outline("template<class T>\nT Engine::convert(T input) { return input; }\n");
        CHECK(!definitions.partial);
        CHECK_EQ(shape(definitions.nodes), std::string("Engine::convert 1-2-2-2;"));
        const auto functionTry = cpp.outline("void attempt() try {\n    work();\n} catch (...) {\n    recover();\n}\n");
        CHECK(!functionTry.partial);
        CHECK_EQ(shape(functionTry.nodes), std::string("attempt 1-1-2-5;"));
        const auto constructorTry = cpp.outline("Engine::Engine() try : state(0) {\n} catch (...) {\n    recover();\n}\n");
        CHECK(!constructorTry.partial);
        CHECK_EQ(shape(constructorTry.nodes), std::string("Engine::Engine 1-1-2-4;"));
        const auto lambdas = cpp.outline("namespace api {\nconstexpr auto convert = [](int value) {\n"
                                        "    auto step = [value] { return value + 1; };\n"
                                        "    return step();\n};\n}\n");
        CHECK(!lambdas.partial);
        CHECK_EQ(shape(lambdas.nodes), std::string("api::convert 2-2-3-5 {api::convert::step 3-3-3-3;};"));
        const auto fixtureText = cpp.outline("int declaration(int n = {});\n"
                                             "const char* fixture = R\"(\nint phantom() { return 9; }\n)\";\n"
                                             "int real() { return 1; }\n");
        CHECK(!fixtureText.partial);
        CHECK_EQ(shape(fixtureText.nodes), std::string("real 5-5-5-5;"));
        CHECK(cpp.outline("int declaration(int n = {);\nint real() { return 1; }\n").partial);
        const auto anonymous = cpp.outline("struct Flags { unsigned : 1; };\n"
                                            "template<class T, class R> int visit(T R::*) { return 1; }\n"
                                            "void* allocate(unsigned n) { return operator new(n, std::nothrow); }\n");
        CHECK(!anonymous.partial);
        CHECK_EQ(shape(anonymous.nodes), std::string("visit 2-2-2-2;allocate 3-3-3-3;"));
        // An error inside a body or a field list leaves every block bounded by its own braces: the outline is complete, not partial.
        CHECK(!cpp.outline("struct Flags { unsigned : ; };\n").partial);
        const auto inBody = cpp.outline("int syntax() { return scope identifier(); }\nint next() { return 1; }\n");
        CHECK(!inBody.partial);
        CHECK_EQ(shape(inBody.nodes), std::string("syntax 1-1-1-1;next 2-2-2-2;"));
        CHECK(cpp.outline("int header(int a b) { return a; }\n").partial);

        const auto recovered = cpp.outline("int first() {\n  ready();\n\nint second() { return 2; }\nint third() { return 3; }\n");
        CHECK(recovered.partial);
        CHECK_EQ(shape(recovered.nodes), std::string("second 4-4-4-4;third 5-5-5-5;"));
        CHECK(cpp.outline(": Base(x) {}\n").nodes.empty());
        CHECK(cpp.outline(", member_(y) {}\n").nodes.empty());
        constexpr std::string_view unnamed = "before();\n[](int value) {\n    first();\n    second();\n    third();\n};\nafter();\n";
        CHECK(cpp.outline(unnamed).nodes.empty());
        const auto unnamedView = cpp.outline(unnamed, OutlineDetail::foldTargets);
        CHECK_EQ(shape(unnamedView.nodes), std::string(" 2-2-3-6;"));

    }
    {   // Constructors with member initialiser lists are named by their declaration, in every layout, and start at the declaration line.
        constexpr std::string_view constructors =
            "namespace io {\n"
            "class Reader\n"
            "{\n"
            "public:\n"
            "    Reader()\n"
            "        : m_data(nullptr)\n"
            "        , m_pos(0)\n"
            "    {\n"
            "        reset();\n"
            "    }\n"
            "    Reader(int size) :\n"
            "        m_data(nullptr),\n"
            "        m_pos(size)\n"
            "    {\n"
            "        reset();\n"
            "    }\n"
            "    Reader(int size, int pos) : m_data(nullptr),\n"
            "        m_pos(pos)\n"
            "    {\n"
            "        reset();\n"
            "    }\n"
            "    Reader(const Reader& other) : m_data(other.m_data), m_pos(other.m_pos) {}\n"
            "    class Cursor\n"
            "    {\n"
            "    public:\n"
            "        Cursor()\n"
            "            : m_at(0)\n"
            "        {\n"
            "        }\n"
            "    private:\n"
            "        int m_at;\n"
            "    };\n"
            "private:\n"
            "    const char* m_data;\n"
            "    int m_pos;\n"
            "};\n"
            "Reader::Reader(long size)\n"
            "    : m_data(nullptr)\n"
            "#if CHECKED\n"
            "    , m_pos(static_cast<int>(size))\n"
            "#else\n"
            "    , m_pos(0)\n"
            "#endif\n"
            "{\n"
            "    reset();\n"
            "}\n"
            "}\n";
        const std::string expected = "io::Reader::Reader 5-5-9-10;io::Reader::Reader 11-11-15-16;io::Reader::Reader 17-17-20-21;io::Reader::Reader 22-22-22-22;"
                                     "io::Reader::Cursor::Cursor 26-26-29-29;io::Reader::Reader 37-37-45-46;";
        const auto& cpp = detail::treeSitterCppProvider();
        const auto outline = cpp.outline(constructors);
        CHECK(!outline.partial);
        CHECK_EQ(shape(outline.nodes), expected);
        for (const auto& node : outline.nodes) CHECK_EQ(node.name, std::string(node.qualifiedName.ends_with("Cursor") ? "Cursor" : "Reader"));
        std::string crlf;
        for (const char c : constructors) crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
        CHECK_EQ(shape(cpp.outline(crlf).nodes), expected);
        const auto outOfLine = cpp.outline("Request::Request(int v) : m_x(1) {\n    go();\n}\n");
        CHECK_EQ(shape(outOfLine.nodes), std::string("Request::Request 1-1-2-3;"));
        CHECK_EQ(outOfLine.nodes.at(0).name, std::string("Request"));
    }
    {   // Declaration macros, conversion operators, destructors, template scopes and macro definitions.
        constexpr std::string_view decorated =
            "#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))\n"
            "#define DEFINE_GETTER(name) \\\n"
            "    int get_##name() const  \\\n"
            "    {                       \\\n"
            "        return m_##name;    \\\n"
            "    }\n"
            "class EXPORT_API Widget : public Base\n"
            "{\n"
            "public:\n"
            "    Widget()\n"
            "        : m_size(0)\n"
            "    {\n"
            "        reset();\n"
            "    }\n"
            "    NODISCARD const Config& config() const\n"
            "    {\n"
            "        return m_config;\n"
            "    }\n"
            "    DECLARE_SERIALIZE(Widget)\n"
            "    void run() {\n"
            "        PROFILE_SCOPE(run)\n"
            "        work();\n"
            "    }\n"
            "    ~Widget() {\n"
            "        release();\n"
            "    }\n"
            "    explicit operator bool() const {\n"
            "        return true;\n"
            "    }\n"
            "    Widget& operator=(const Widget& other) {\n"
            "        return *this;\n"
            "    }\n"
            "    bool operator==(const Widget&) const = default;\n"
            "};\n"
            "EXPORT_API void exported(int v)\n"
            "{\n"
            "    use(v);\n"
            "}\n"
            "static FORCE_INLINE int fast(int v) {\n"
            "    return v;\n"
            "}\n"
            "void STDCALL callback() {\n"
            "    notify();\n"
            "}\n"
            "template <typename T>\n"
            "T store::Box<T>::get() const {\n"
            "    return T{};\n"
            "}\n"
            "TEST(Widget, Runs) {\n"
            "    check();\n"
            "}\n";
        const auto& cpp = detail::treeSitterCppProvider();
        const auto outline = cpp.outline(decorated);
        CHECK(!outline.partial);
        CHECK_EQ(shape(outline.nodes), std::string("Widget::Widget 10-10-13-14;Widget::config 15-15-17-18;Widget::run 20-20-21-23;Widget::~Widget 24-24-25-26;"
                                                   "Widget::operator bool 27-27-28-29;Widget::operator= 30-30-31-32;exported 35-35-37-38;fast 39-39-40-41;"
                                                   "callback 42-42-43-44;store::Box::get 45-46-47-48;TEST(Widget,Runs) 49-49-50-51;"));
        const auto targets = cpp.outline(decorated, OutlineDetail::foldTargets);
        CHECK(!targets.partial);
        CHECK(shape(targets.nodes).starts_with("Widget 7-7-0-34 {Widget::public 9-9-0-33 {Widget::Widget 10-10-13-14;"));
    }
    {   // CMake commands are view targets. Definitions alone get identities.
        constexpr std::string_view cmake =
            "# cpmaddpackage(NAME Phantom)\n"
            "set(value [=[CPMAddPackage(NAME Literal)]=])\n"
            "function(configure)\n"
            "  cpmaddpackage(\n"
            "    NAME Real\n"
            "    GIT_TAG v1\n"
            "    OPTIONS \"TEST OFF\"\n"
            "  )\n"
            "endfunction()\n"
            "macro(setup)\nendmacro()\n";
        const auto& languages = defaultLanguages();
        CHECK_EQ(languages.detect("dir/CMakeLists.txt"), std::string("cmake"));
        CHECK_EQ(languages.detect("dir/dependencies.cmake"), std::string("cmake"));
        Languages custom = languages;
        custom.detects("text", {".txt"});
        CHECK_EQ(custom.detect("dir/CMakeLists.txt"), std::string("cmake"));
        custom.detects("explicit", {}, {"CMakeLists.txt"});
        CHECK_EQ(custom.detect("dir/CMakeLists.txt"), std::string("explicit"));
        const auto base = languages.outline("CMakeLists.txt", cmake);
        CHECK_EQ(base.provider, std::string("treesitter-cmake@3"));
        CHECK(!base.partial);
        CHECK_EQ(shape(base.nodes), std::string("configure 3-3-4-9;setup 10-10-11-11;"));
        const auto targets = languages.outline("dir/dependencies.cmake", cmake, OutlineDetail::foldTargets);
        CHECK_EQ(shape(targets.nodes), std::string("configure 3-3-4-9 {cpmaddpackage(Real) 4-4-5-8;};setup 10-10-11-11;"));
        const auto incomplete = languages.outline("CMakeLists.txt", "function(unfinished)\nset(x a)\n");
        CHECK(incomplete.partial && incomplete.nodes.empty());
    }
    {   // Each language read by declaration or type: the identity blocks, then what a folded view adds, and that a block never depends on the view.
        struct Case { const char *path, *provider, *text, *blocks, *targets; };
        const Case cases[] = {
            {"a.go", "treesitter-go@1",
             "package p\nimport (\n\t\"fmt\"\n)\ntype Parser struct {\n\tn int\n}\nfunc (p *Parser) Term() int {\n\treturn 1\n}\n"
             "func (s *Stack[T]) Push(v T) {}\nfunc Map[T any](a T) {\n}\n",
             "Parser.Term 8-8-9-10;Stack.Push 11-11-11-11;Map 12-12-13-13;",
             "#imports 1-1-0-4;Parser 5-5-0-7 {Parser.n 6-6-0-6;};Parser.Term 8-8-9-10;Stack.Push 11-11-11-11;Map 12-12-13-13;"},
            {"a.rs", "treesitter-rust@1",
             "use std::fmt;\nmod m {\n    impl<T> fmt::Display for S<T> where T: A, T: B {\n        #[inline]\n        fn fmt<'a>(&'a self) -> &'a str {\n"
             "            \"\"\n        }\n    }\n    trait T {\n        fn go(&self);\n    }\n}\n",
             "m::S::fmt 4-5-6-7;",
             "#imports 1-1-0-1;m 2-2-0-12 {m::S 3-3-0-8 {m::S::fmt 4-5-6-7;};m::T 9-9-0-11 {m::T::go 10-10-0-10;};};"},
            {"a.java", "treesitter-java@1",
             "package a;\nclass C {\n    private int x;\n    @Deprecated\n    C() {}\n    void run() {\n        new Object() { void inner() {} };\n    }\n"
             "    interface I {\n        void f();\n    }\n    record P(int x) { P {} }\n}\n",
             "C.C 4-5-5-5;C.run 6-6-7-8 {C.run.inner 7-7-7-7;};C.P.P 12-12-12-12;",
             "#imports 1-1-0-1;C 2-2-0-13 {C.x 3-3-0-3;C.C 4-5-5-5;C.run 6-6-7-8 {C.run.inner 7-7-7-7;};C.I 9-9-0-11 {C.I.f 10-10-0-10;};C.P.P 12-12-12-12;};"},
            {"a.cs", "treesitter-csharp@1",
             "using System;\nnamespace N.M;\nclass C {\n    public int P { get; set; }\n    C() : base() { }\n    ~C() { }\n"
             "    public static C operator +(C a, C b) => a;\n    public static implicit operator int(C c) { return 1; }\n}\n",
             "N.M.C.C 5-5-5-5;N.M.C.~C 6-6-6-6;N.M.C.operator+ 7-7-0-7;N.M.C.operator int 8-8-8-8;",
             "#imports 1-1-0-1;N.M.C 3-3-0-9 {N.M.C.P 4-4-0-4;N.M.C.C 5-5-5-5;N.M.C.~C 6-6-6-6;N.M.C.operator+ 7-7-0-7;N.M.C.operator int 8-8-8-8;};"},
            {"a.kt", "treesitter-kotlin@1",
             "package a\nclass C {\n    constructor() : this(1) {}\n    fun short() = 1\n    companion object {\n        fun make() = C()\n    }\n}\n"
             "fun String.ext() {\n}\n",
             "C.constructor 3-3-3-3;C.short 4-4-0-4;C.Companion.make 6-6-0-6;String.ext 9-9-10-10;",
             "#imports 1-1-0-1;C 2-2-0-8 {C.constructor 3-3-3-3;C.short 4-4-0-4;C.Companion 5-5-0-7 {C.Companion.make 6-6-0-6;};};String.ext 9-9-10-10;"},
            {"a.swift", "treesitter-swift@1",
             "import Foundation\nstruct S {\n    var x = 1\n    init() { }\n    deinit { }\n    func run() {\n    }\n}\nprotocol P {\n    func f()\n}\n"
             "extension S { func g() {} }\n",
             "S.init 4-4-4-4;S.deinit 5-5-5-5;S.run 6-6-7-7;S.g 12-12-12-12;",
             "#imports 1-1-0-1;S 2-2-0-8 {S.x 3-3-0-3;S.init 4-4-4-4;S.deinit 5-5-5-5;S.run 6-6-7-7;};P 9-9-0-11 {P.f 10-10-0-10;};S.g 12-12-12-12;"},
            {"a.m", "treesitter-objc@1",
             "#import <F.h>\n@interface Foo : NSObject\n- (void)bar:(int)a baz:(int)b;\n@end\n@implementation Foo\n- (void)bar:(int)a baz:(int)b {\n}\n"
             "+ (id)make { return nil; }\n@end\nstatic int helper(int a) { return a; }\n",
             "Foo.bar:baz: 6-6-7-7;Foo.make 8-8-8-8;helper 10-10-10-10;",
             "#includes 1-1-0-1;Foo 2-2-0-4 {Foo.bar:baz: 3-3-0-3;};Foo 5-5-0-9 {Foo.bar:baz: 6-6-7-7;Foo.make 8-8-8-8;};helper 10-10-10-10;"},
            {"a.ts", "treesitter-typescript@1",
             "import x from \"y\";\ninterface I {\n  f(): void;\n}\nnamespace N {\n  export function g() {}\n}\nabstract class C {\n  abstract h(): void;\n"
             "  @dec()\n  m<U>(a: U): U { return a; }\n}\n",
             "N.g 6-6-6-6;C.m 10-11-11-11;",
             "#imports 1-1-0-1;I 2-2-0-4 {I.f 3-3-0-3;};N 5-5-0-7 {N.g 6-6-6-6;};C 8-8-0-12 {C.h 9-9-0-9;C.m 10-11-11-11;};"},
            {"a.tsx", "treesitter-tsx@1", "export const App = () => {\n  return <div/>;\n};\n", "App 1-1-2-3;", "App 1-1-2-3;"},
        };
        for (const auto& c : cases) {
            const auto base = defaultLanguages().outline(c.path, c.text);
            const auto targets = defaultLanguages().outline(c.path, c.text, OutlineDetail::foldTargets);
            CHECK_EQ(base.provider, std::string(c.provider));
            CHECK(base.support == OutlineSupport::tree && !base.partial);
            CHECK_EQ(shape(base.nodes), std::string(c.blocks));
            CHECK_EQ(shape(targets.nodes), std::string(c.targets));
        }
        // A conversion operator cut off before its type once asked a missing node for a field.
        for (const char* path : {"a.cs", "a.go", "a.rs", "a.java", "a.kt", "a.swift", "a.m", "a.ts"}) {
            const std::string text = "class C { public static implicit operator\nfield event struct func (";
            for (std::size_t n = 0; n <= text.size(); ++n) (void)defaultLanguages().outline(path, text.substr(0, n), OutlineDetail::foldTargets);
        }
    }
    {   // A view never changes which blocks exist (R-BLK-11): cuts and damaged bytes of each language give the same blocks with and without fold targets.
        const auto blocksOf = [](const std::vector<OutlineNode>& nodes) {
            std::string out;
            const auto walk = [&](const auto& self, const std::vector<OutlineNode>& level) -> void {
                for (const auto& n : level) {
                    if (isFunctionKind(n.kind)) out += n.qualifiedName + " " + std::to_string(n.first) + "-" + std::to_string(n.last) + ";";
                    self(self, n.children);
                }
            };
            walk(walk, nodes);
            return out;
        };
        const std::pair<const char*, const char*> samples[] = {
            {"a.ts", "class A {\n  handler = () => {\n  };\n  @dec() m() { return 1; }\n}\n"},
            {"a.java", "class A {\n    @Override\n    public String toString() {\n        return \"\";\n    }\n}\n"},
            {"a.m", "@implementation Foo\n- (void)a:(int)x :(int)y {\n}\nint (*get(void))(int) {\n  return 0;\n}\n@end\n"},
            {"a.swift", "struct S {\n    var x = 1\n    func run() {\n    }\n}\n"},
            {"a.rs", "impl W for &mut Foo {\n    #[inline]\n    fn a() {\n    }\n}\n"},
            {"a.kt", "class C {\n    val x = 1\n    fun f() {\n    }\n}\n"},
            {"a.cs", "class C {\n    int P { get; set; }\n    void F() {\n    }\n}\n"},
            {"a.go", "type S struct {\n    n int\n}\nfunc a() {}; func b() {}\n"},
        };
        const std::string junk[] = {"\xff", "{", "}", "@", "(", "\"", "\n", " "};
        for (const auto& [path, sample] : samples) {
            const std::string text = sample;
            for (std::size_t at = 0; at <= text.size(); ++at) {
                for (const auto& added : junk) {
                    const std::string damaged = text.substr(0, at) + added + text.substr(at);
                    const auto base = blocksOf(defaultLanguages().outline(path, damaged).nodes);
                    const auto view = blocksOf(defaultLanguages().outline(path, damaged, OutlineDetail::foldTargets).nodes);
                    if (base != view) {
                        CHECK_EQ(base, view);
                        at = text.size();
                        break;
                    }
                }
            }
        }
        const auto rust = defaultLanguages().outline("a.rs", "impl W for &mut Foo {\n fn a() {}\n}\nimpl W for dyn Tr {\n fn b() {}\n}\nimpl<T> W for [T] {\n fn c() {}\n}\n");
        CHECK_EQ(shape(rust.nodes), std::string("Foo::a 2-2-2-2;Tr::b 5-5-5-5;[T]::c 8-8-8-8;"));
        const auto objc = defaultLanguages().outline("a.m", "@implementation Foo\n- (void)a:(int)x :(int)y {\n}\n@end\nint (*get(void))(int) {\n  return 0;\n}\n");
        CHECK_EQ(shape(objc.nodes), std::string("Foo.a:: 2-2-3-3;get 5-5-6-7;"));
    }
    {   // Shells have identity blocks; data files only fold, as JSON does.
        struct Case { const char *path, *provider, *text, *blocks, *targets; };
        const Case cases[] = {
            {"a.sh", "treesitter-bash@1",
             "#!/bin/bash\ngreet() {\n  if [ -n \"$1\" ]; then\n    echo hi\n  fi\n}\nfunction run {\n  while true; do break; done\n}\ncat <<X\nnot() { }\nX\n",
             "greet 2-2-3-6;run 7-7-8-9;",
             "greet 2-2-3-6 {if [ -n \"$1\" ]; then 3-3-4-5;};run 7-7-8-9;"},
            {"a.ps1", "treesitter-powershell@1",
             "function Get-Thing {\n    if ($a) {\n        1\n    }\n}\nclass Box {\n    [void] Open() {\n    }\n}\n",
             "Get-Thing 1-1-2-5;Box.Open 7-7-8-8;",
             "Get-Thing 1-1-2-5 {if ($a) 2-2-3-4;};Box 6-6-7-9 {Box.Open 7-7-8-8;};"},
            {"a.yaml", "treesitter-yaml@1",
             "name: CI\njobs:\n  build:\n    steps:\n      - name: one\n        run: |\n          echo a\n\n      - uses: x\n        with: y\n\nlast: 1\n",
             "",
             "jobs 2-2-3-10 {build 3-3-4-10 {steps 4-4-5-10 {one 5-5-6-7 {run 6-6-7-7;};};};};"},
            {"a.toml", "treesitter-toml@1", "title = \"x\"\n[package]\nname = \"a\"\nlist = [\n  1,\n]\n\n[[bin]]\nname = \"b\"\n",
             "", "package 2-2-3-6 {list 4-4-5-6;};bin 8-8-9-9;"},
            {"a.xml", "treesitter-xml@1", "<?xml version=\"1.0\"?>\n<Project>\n  <Group id=\"one\">\n    <A>1</A>\n  </Group>\n  <Item\n    name=\"two\"/>\n</Project>\n",
             "", "one 3-3-4-5;two 6-6-7-7;"},
        };
        for (const auto& c : cases) {
            const auto base = defaultLanguages().outline(c.path, c.text);
            const auto targets = defaultLanguages().outline(c.path, c.text, OutlineDetail::foldTargets);
            CHECK_EQ(base.provider, std::string(c.provider));
            CHECK(base.support == OutlineSupport::tree && !base.partial);
            CHECK_EQ(shape(base.nodes), std::string(c.blocks));
            CHECK_EQ(shape(targets.nodes), std::string(c.targets));
        }
        // The interpreter names a script with no extension, and a Markdown fence is read by its word.
        CHECK_EQ(defaultLanguages().detect("tool", "#!/usr/bin/env bash\n"), std::string("bash"));
        CHECK_EQ(defaultLanguages().detect("tool", "#!/bin/sh\n"), std::string("bash"));
        CHECK_EQ(defaultLanguages().detect("tool", "#!/usr/bin/env pwsh\n"), std::string("powershell"));
        CHECK_EQ(defaultLanguages().detectRegion("shell", "ls\n"), std::string("bash"));
        CHECK_EQ(defaultLanguages().detectRegion("yml", "a: 1\n"), std::string("yaml"));
    }
    {   // Deep nesting is read or reported, never a crash: the YAML grammar's own saved state once overran its buffer.
        std::string items, keys;
        for (int i = 0; i < 400; ++i) items += "- ";
        for (int i = 0; i < 400; ++i) keys += std::string(static_cast<std::size_t>(i), ' ') + "k:\n";
        for (const std::string& yaml : {items + "x\n", keys}) {
            (void)defaultLanguages().outline("a.yaml", yaml, OutlineDetail::foldTargets);
            (void)defaultLanguages().outline("a.md", "---\n" + yaml + "---\n\n```yaml\n" + yaml + "```\n", OutlineDetail::foldTargets);
        }
    }
    {   // From review: where a body starts, two blocks on a line, comments between sections, and names written with quotes, breaks or prefixes.
        const auto at = [](const char* path, const char* text, OutlineDetail detail = OutlineDetail::blocks) {
            return shape(defaultLanguages().outline(path, text, detail).nodes);
        };
        CHECK_EQ(at("a.ps1", "function F(\n  $a,\n  $b\n) {\n  1\n}\nfunction global:G\n{\n  1\n}\n"), std::string("F 1-1-5-6;G 7-7-9-10;"));
        CHECK_EQ(at("a.sh", "a() { echo; }; b() {\n  echo\n}\n"), std::string("a 1-1-1-1;"));
        CHECK_EQ(at("a.ps1", "function A { 1 }; function B {\n  2\n}\n"), std::string("A 1-1-1-1;"));
        CHECK_EQ(at("a.go", "func a() {}; func b() {\n}\n"), std::string("a 1-1-1-1;"));
        CHECK_EQ(at("a.toml", "[a]\nx = 1\n\n# about b\n[ \"b\" . c ]\nz = 1\n", OutlineDetail::foldTargets), std::string("a 1-1-2-2;b.c 5-5-6-6;"));
        CHECK_EQ(at("a.yaml", "a:\n  x: 1\n\n# about b\nb:\n  - name: &n first\n      continued\n    run: y\n", OutlineDetail::foldTargets),
                 std::string("a 1-1-2-2;b 5-5-6-8 {first continued 6-6-7-8;};"));
        CHECK_EQ(at("a.xml", "<r>\n  <e id=\"\">\n  </e>\n</r>\n", OutlineDetail::foldTargets), std::string("e 2-2-3-3;"));
    }
    {   // A marker written inside a string or comment that the grammar reads is text, in any language.
        struct Case { const char *path, *text; };
        const Case cases[] = {
            {"a.go", "package a\nvar s = `\n//#region no\n`\n//#region yes\nfunc f() {}\n//#endregion\n"},
            {"a.rs", "const S: &str = r#\"\n//#region no\n\"#;\n//#region yes\nfn f() {}\n//#endregion\n"},
            {"a.sh", "cat <<X\n#region no\nX\n#region yes\nf() { :; }\n#endregion\n"},
            {"a.tsx", "const s = `\n//#region no\n`;\n//#region yes\nfunction f() {}\n//#endregion\n"},
            {"a.cpp", "//#region yes\nvoid f();\n//#endregion\n/* never closed\n//#region no\n//#endregion\n"},
            {"a.cmake", "set(D \"\n#region no\n\")\n# see src/*.c\n#region yes\nset(x 1)\n#endregion\n"},
            {"a.md", "Sources are in src/*.cpp.\n\n<!-- #region yes -->\n\ntext\n\n<!-- #endregion -->\n"},
        };
        for (const auto& c : cases) {
            const auto outline = nestInMarkerRegions(defaultLanguages().outline(c.path, c.text), c.text, c.path);
            std::string regions;
            const auto list = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
                for (const auto& node : nodes) {
                    if (node.kind == "region") regions += node.name + ";";
                    self(self, node.children);
                }
            };
            list(list, outline.nodes);
            CHECK_EQ(regions, std::string("yes;"));
            CHECK(!outline.markerPartial);
        }
        {   // Section 11, grammar limits: each is a text the grammar reads as damaged, and the outline says so rather than guessing
        const auto partial = [](const char* path, const std::string& text) { return defaultLanguages().outline(path, text, OutlineDetail::blocks).partial; };
        CHECK(partial("a.kt", "class C { val x = 1 }\n"));        // a Kotlin type body needs a line break before its `}`
        CHECK(!partial("a.kt", "class C {\n    val x = 1\n}\n"));
        CHECK(partial("a.mm", "template <class T> struct S { void f() {} };\n"));   // `.mm` is read by the Objective-C grammar, which does not read C++
        CHECK(!partial("a.mm", "@interface A\n- (void)f;\n@end\n"));
        CHECK(partial("a.xml", "<" + std::string(2000, 'a') + ">\n</" + std::string(2000, 'a') + ">\n"));   // an open tag name past about 1 KB
        CHECK(!partial("a.xml", "<ab>\n</ab>\n"));
    }
    {   // S42: a marker inside a block is left to the block: it makes no region, and an unpaired one there is not a fault of the file
            const std::string text = "void f()\n{\n    //#region inside\n    g();\n    //#endregion\n    //#region never closed\n}\n";
            const auto outline = nestInMarkerRegions(defaultLanguages().outline("a.cpp", text), text, "a.cpp");
            CHECK_EQ(outline.nodes.size(), std::size_t{1});
            CHECK(outline.nodes.at(0).kind != "region" && outline.nodes.at(0).children.empty());
            CHECK(!outline.markerPartial);
        }
    }
    {   // R-BLK-14 (call-of-name-reported-over-eagerly): every written use, of any receiver, classed and placed; strings, comments and declarations are not uses.
        const auto uses = [](const char* path, const char* text, const char* name) {
            std::string out;
            for (const auto& use : usesOf(path, text, name).sites)
                out += std::to_string(use.line) + " " + std::string(useKindName(use.kind)) + (use.qualifier.empty() ? "" : " " + use.qualifier) +
                       (use.within.empty() ? "" : " @" + use.within) + ";";
            return out;
        };
        CHECK_EQ(uses("a.py", "from m import run as r\n\ndef run():\n    pass\n\ndef go(x):\n    x.run()\n    apply(run)  # run\n    return \"run\", f\"{run()}\"\n", "run"),
                 std::string("1 import;7 call x @go;8 reference @go;9 call @go;"));
        CHECK_EQ(uses("a.cpp", "using ns::run;\nint run();\nvoid f(S* s) {\n  a::run();\n  b::run();\n  s->run<int>();\n  auto p = &run;\n}\n", "run"),
                 std::string("1 import ns;4 call a @f;5 call b @f;6 call s @f;7 reference @f;"));
        CHECK_EQ(uses("a.cpp", "void f() {\n  a::run();\n  b::run();\n  x.run();\n}\n", "a::run"), std::string("2 call a @f;4 call x @f;"));
        CHECK_EQ(uses("A.java", "class A {\n  Box make(Box b) {\n    b.open();\n    return new Box();\n  }\n}\n", "Box"),
                 std::string("2 type @A.make;2 type @A.make;4 type @A.make;"));
        CHECK_EQ(uses("A.java", "class A {\n  void f(Box b) {\n    b.open();\n  }\n}\n", "open"), std::string("3 call b @A.f;"));
        CHECK_EQ(uses("a.go", "func f() {\n\tpkg.Run()\n}\n", "Run"), std::string("2 call pkg @f;"));
        CHECK_EQ(uses("a.rs", "use m::run;\nfn f(s: S) {\n    s.run();\n    m::run();\n}\n", "run"), std::string("1 import m;3 call s @f;4 call m @f;"));
        CHECK_EQ(uses("a.ts", "import { run } from 'm';\nfunction f() {\n  run();\n}\n", "run"), std::string("1 import;3 call @f;"));
        CHECK_EQ(uses("a.sh", "run() { :; }\nrun now\n", "run"), std::string("2 call;"));
        CHECK_EQ(uses("CMakeLists.txt", "function(add_thing)\nendfunction()\nADD_THING(x)\n", "add_thing"), std::string("3 call;"));
        CHECK_EQ(uses("a.html", "<p>run</p>\n<script>\n  run();\n</script>\n", "run"), std::string("3 call;"));
        // "None found" is honest: what could not be read is said, and only when the name is written there.
        {   // S22: regions nest to three levels (a fence in a fence in a fence); a fourth is left as text, and a node keeps the outer file's lines
            const auto names = [](const std::string& text) {
                std::string out;
                const auto walk = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
                    for (const auto& n : nodes) { out += n.name + " " + std::to_string(n.first) + "-" + std::to_string(n.last) + ";"; self(self, n.children); }
                };
                walk(walk, defaultLanguages().outline("a.md", text, OutlineDetail::foldTargets).nodes);
                return out;
            };
            CHECK_EQ(names("```go\nfunc A() {}\n```\n"), std::string("code 1-3;A 2-2;"));
            CHECK_EQ(names("`````md\n````md\n```go\nfunc A() {}\n```\n````\n`````\n"), std::string("code 1-7;code 2-6;code 3-5;A 4-4;"));
            CHECK_EQ(names("``````md\n`````md\n````md\n```go\nfunc A() {}\n```\n````\n`````\n``````\n"), std::string("code 1-9;code 2-8;code 3-7;code 4-6;"));
        }
        {   // R-BLK-6, attributes: a decorator or attribute line, and the doc comment lines directly above it, are inside a declaration's block span (DECISIONS.md section 9: inside by default)
            struct Case { const char *path, *text, *expect; };
            const Case cases[] = {
                {"a.cpp", "int g() { return 0; }\n\n/// Doc.\n[[nodiscard]]\nint f()\n{\n    return 1;\n}\n", "g 1-1;f 3-8;"},
                {"a.java", "class A {\n    /** Doc. */\n    @Override\n    public String toString() {\n        return \"\";\n    }\n}\n", "A 1-7;toString 2-6;"},
                {"a.cs", "class C {\n    /// Doc.\n    [Obsolete]\n    void F() {\n    }\n}\n", "C 1-6;F 2-5;"},
                {"a.kt", "class C {\n    /** Doc. */\n    @Deprecated\n    fun f() {\n    }\n}\n", "C 1-6;f 2-5;"},
                {"a.swift", "struct S {\n    /// Doc.\n    @discardableResult\n    func run() {\n    }\n}\n", "S 1-6;run 2-5;"},
                {"a.ts", "class A {\n  /** Doc. */\n  @dec()\n  m() {\n  }\n}\n", "A 1-6;m 2-5;"},
                {"a.rs", "fn z() {}\n\n/// Doc.\n#[inline]\nfn a() {\n}\n", "z 1-1;a 3-6;"},
                {"a.py", "def z():\n    pass\n\n# note\n@dec\ndef f():\n    pass\n", "z 1-2;f 4-7;"},
                {"a.cpp", "int g() { return 0; } // note\nint f()\n{\n}\n", "g 1-1;f 2-4;"},                          // a comment ending a line of code is that code's
                {"a.cpp", "int g() { return 0; }\n/* a\n   b */\nint f()\n{\n}\n", "g 1-1;f 2-6;"},                // a block comment of several lines
                {"a.cpp", "int g() { return 0; }\n// far\n\nint f()\n{\n}\n", "g 1-1;f 4-6;"},                     // a blank line cuts it off
                {"a.cpp", "int g() { return 0; }\n//#region r\nint f()\n{\n}\n//#endregion\n", "g 1-1;f 3-5;"},    // a region marker is no doc comment
                {"a.py", "def z():\n    pass\n# region r\ndef f():\n    pass\n# endregion\n", "z 1-2;f 4-5;"},
                {"a.py", "def z():\n    pass\n# far\n\ndef f():\n    pass\n", "z 1-2;f 5-6;"},
            };
            for (const auto& [path, text, expect] : cases) {
                std::string out;
                const auto walk = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
                    for (const auto& n : nodes) { out += n.name + " " + std::to_string(n.first) + "-" + std::to_string(n.last) + ";"; self(self, n.children); }
                };
                walk(walk, defaultLanguages().outline(path, text, OutlineDetail::foldTargets).nodes);
                CHECK_EQ(out, std::string(expect));
            }
        }
        {   // S73 set to outside (plan P4): the comments above a declaration leave its span, an attribute stays, and a language the setting does not name keeps them
            struct Case { const char *path, *text, *expect; };
            const Case cases[] = {
                {"a.cpp", "int g() { return 0; }\n\n/// Doc.\n[[nodiscard]]\nint f()\n{\n    return 1;\n}\n", "g 1-1;f 4-8;"},
                {"a.java", "class A {\n    /** Doc. */\n    @Override\n    public String toString() {\n        return \"\";\n    }\n}\n", "toString 3-6;"},
                {"a.cpp", "int g() { return 0; }\n/* a\n   b */\nint f()\n{\n}\n", "g 1-1;f 4-6;"},
                {"a.cpp", "/* c */ int f()\n{\n}\n", "f 1-3;"},   // a comment that shares the signature's line is not moved past
                {"a.cpp", "/* a\n   b */ int f()\n{\n}\n", "f 2-4;"},   // a block comment that ends on the signature's line leaves that line to the block
                {"a.rs", "fn z() {}\n\n/// Doc.\n/// More.\nfn a() {\n}\n", "z 1-1;a 5-6;"},
                {"a.ts", "class A {\n  /** Doc. */\n  m() {\n  }\n}\n", "m 3-4;"},
                {"a.py", "def z():\n    pass\n\n# note\n@dec\ndef f():\n    pass\n", "z 1-2;f 5-7;"},
            };
            for (const auto& [path, text, expect] : cases) {
                const std::string language(defaultLanguages().detect(path));
                IdentityPolicy outside;
                outside.docCommentsOutside.insert(language);
                std::string out;
                const auto walk = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
                    for (const auto& n : nodes) { out += n.name + " " + std::to_string(n.first) + "-" + std::to_string(n.last) + ";"; self(self, n.children); }
                };
                walk(walk, defaultLanguages().identityOutline(path, text, outside).nodes);
                CHECK_EQ(out, std::string(expect));
                IdentityPolicy other;   // another language's setting leaves this one's comments inside
                other.docCommentsOutside.insert(language == "rust" ? "go" : "rust");
                out.clear();
                walk(walk, defaultLanguages().identityOutline(path, text, other).nodes);
                std::string inside;
                const auto walkInside = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
                    for (const auto& n : nodes) { inside += n.name + " " + std::to_string(n.first) + "-" + std::to_string(n.last) + ";"; self(self, n.children); }
                };
                walkInside(walkInside, defaultLanguages().identityOutline(path, text, {}).nodes);
                CHECK_EQ(out, inside);
            }
            CHECK(!defaultLanguages().validate(IdentityPolicy{{}, {}, {"nolanguage"}}).has_value());
        }
        {   // S21: a node that would overlap a sibling is dropped (the second script starts on the line where the first ends, so neither it nor its function is placed)
            std::string out;
            const auto walk = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
                for (const auto& n : nodes) { out += n.name + " " + std::to_string(n.first) + "-" + std::to_string(n.last) + ";"; self(self, n.children); }
            };
            walk(walk, defaultLanguages().outline("a.html", "<script>function a() {\n}</script><script>function b() {\n}</script>\n", OutlineDetail::foldTargets).nodes);
            CHECK_EQ(out, std::string("script 1-2;a 1-2;"));
        }
        {   // S62: an operator applied as a symbol is not a use of `operator+`; a call that names it is
            const std::string applied = "struct W { W operator+(const W&) const { return *this; } };\nvoid g(W a, W b) { a + b; }\n";
            CHECK(usesOf("a.cpp", applied, "operator+").sites.empty());
            const std::string named = "struct W { W operator+(const W&) const { return *this; } };\nvoid g(W a, W b) { a.operator+(b); }\n";
            CHECK_EQ(usesOf("a.cpp", named, "operator+").sites.size(), std::size_t{1});
        }
        {   // S31: a property with accessor bodies is a fold target, never a block, and its accessors are none
            const std::string cs = "class C {\n    int P { get { return 1; } set { } }\n    void F() {\n    }\n}\n";
            const auto blocks = defaultLanguages().outline("a.cs", cs, OutlineDetail::blocks).nodes;
            CHECK_EQ(blocks.size(), std::size_t{1});
            CHECK(blocks.at(0).name.ends_with("F"));
            std::string targets;
            for (const auto& n : defaultLanguages().outline("a.cs", cs, OutlineDetail::foldTargets).nodes)
                for (const auto& child : n.children) targets += child.kind + "/" + child.name + ";";
            CHECK(targets.contains("declaration/P;"));
        }
        CHECK(!usesOf("a.zig", "run();\n", "run").unread.empty());
        CHECK(usesOf("a.zig", "go();\n", "run").unread.empty());
        CHECK(!usesOf("a.cpp", "void f() { run( \n", "run").unread.empty());
    }
    {   // R-BLK-13 (declared-symbols-scoped-list): functions and types with scoped names, signatures and the first line that describes them.
        const auto list = [](const char* path, const char* text) {
            std::string out;
            for (const auto& d : declarationsOf(path, text)) out += d.kind + " " + d.qualifiedName + (d.summary.empty() ? "" : " \"" + d.summary + "\"") + ";";
            return out;
        };
        CHECK_EQ(list("a.cpp", "namespace n {\n/// A box.\n/// More.\nstruct Box {\n  /** Opens it. */\n  void open() {}\n};\n}\n"),
                 std::string("struct n::Box \"A box.\";function n::Box::open \"Opens it.\";"));
        CHECK_EQ(list("a.py", "# Runs.\n@wrap\ndef run():\n    pass\n\nclass C:\n    \"\"\"Holds things.\"\"\"\n    def f(self):\n        pass\n"),
                 std::string("function run \"Runs.\";class C \"Holds things.\";function C.f;"));
        CHECK_EQ(list("a.md", "text\n\n```go\n// Go goes.\nfunc Go() {}\n```\n"), std::string("function Go \"Go goes.\";"));
        {   // S35: a heading inside a quote or a list is not a block; a fence never closed makes the outline partial
            const auto count = [](std::string_view text) {
                std::size_t n = 0;
                const auto walk = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
                    for (const auto& node : nodes) { ++n; self(self, node.children); }
                };
                walk(walk, defaultLanguages().outline("a.md", text, OutlineDetail::foldTargets).nodes);
                return n;
            };
            CHECK_EQ(count("# Real\n\ntext\n"), std::size_t{1});
            CHECK_EQ(count("# Real\n\n> # Quoted\n\n- # Listed\n\ntext\n"), std::size_t{1});
            CHECK(!defaultLanguages().outline("a.md", "# Real\n\n```go\nfunc A() {}\n```\n", OutlineDetail::foldTargets).partial);
            CHECK(defaultLanguages().outline("a.md", "# Real\n\n```go\nfunc A() {}\n", OutlineDetail::foldTargets).partial);
        }
    }
    {   // From review: names that grammars do not give as identifiers, scopes with arguments, and types that are added to rather than declared.
        const auto uses = [](const char* path, const char* text, const char* name) {
            std::string out;
            for (const auto& use : usesOf(path, text, name).sites) out += std::to_string(use.line) + ":" + std::to_string(use.column) + ";";
            return out;
        };
        CHECK_EQ(uses("CMakeLists.txt", "set(foo 1)\nif(foo)\n  list(APPEND foo x)\nendif()\n", "foo"), std::string("1:5;2:4;3:15;"));
        CHECK_EQ(uses("a.ps1", "$foo = 1\nWrite-Host \"$foo and ${foo} but not foo\"\n", "foo"), std::string("1:2;2:14;2:24;"));
        CHECK_EQ(uses("a.kt", "val s = \"$foo and ${foo()}\"\n", "foo"), std::string("1:11;1:21;"));
        CHECK_EQ(uses("a.c", "#define CALL(x) foo(x)\n#define USE do { foo(1); } while (0)\n", "foo"), std::string("1:17;2:18;"));
        CHECK_EQ(uses("a.cpp", "void f() {\n  A<int>::foo();\n}\n", "A::foo"), std::string("2:11;"));
        CHECK_EQ(uses("a.rs", "fn f() {\n    Vec::<u8>::new();\n}\n", "Vec::new"), std::string("2:16;"));
        CHECK_EQ(uses("a.cpp", "void f(A a) {\n  a.operator+(a);\n  a.~A();\n}\n", "operator+"), std::string("2:5;"));
        CHECK_EQ(uses("a.cpp", "void f(A a) {\n  a.~A();\n}\n", "~A"), std::string("2:5;"));
        CHECK_EQ(uses("a.html", "<button onclick=\"foo()\">x</button>\n<p><script>foo();</script></p>\n", "foo"), std::string("1:18;2:12;"));
        CHECK_EQ(uses("a.rs", "struct Foo;\nimpl Foo {\n}\n", "Foo"), std::string("2:6;"));
        CHECK_EQ(uses("a.swift", "extension Foo {\n}\n", "Foo"), std::string("1:11;"));
        CHECK_EQ(declarationsOf("a.rs", "struct Foo;\nimpl Foo {\n    fn f() {}\n}\n").size(), std::size_t{2});
    }
    {   // From review: JavaScript values that share a statement, and nested objects.
        const auto names = [](const char* text) { return shape(defaultLanguages().outline("a.js", text).nodes); };
        CHECK_EQ(names("const a = () => {\n  return 1;\n},\n  b = () => {\n  return 2;\n  };\n"), std::string("a 1-1-2-3;b 4-4-5-6;"));
        CHECK_EQ(names("const api = { nested: { put() {\n} } };\n"), std::string("api.nested.put 1-1-2-2;"));
    }
    {   // R-BLK-4: no language makes a nameless block, of damaged text either.
        const char* words[] = {"function ", "def ", "class ", "fn ", "func ", "namespace ", "struct ", "impl ", "if", "=>", "= ", "(", ")", "{", "}", ":", ";",
                               "a", "\n", "\n  ", "\"", "'", "<", ">", "[", "]", "::", ".", "#", "@", "-", "operator", "~", "const ", "export "};
        std::uint32_t state = 12345;
        const auto next = [&state] { return state = state * 1103515245u + 12345u, state >> 16; };
        int nameless = 0;
        for (int round = 0; round < 60; ++round) {
            std::string text;
            for (std::uint32_t i = 0, n = 20 + next() % 120; i < n; ++i) text += words[next() % std::size(words)];
            for (const char* path : {"x.py", "x.cmake", "x.c", "x.cpp", "x.js", "x.ts", "x.tsx", "x.go", "x.rs", "x.java", "x.cs", "x.kt", "x.swift", "x.m",
                                     "x.sh", "x.ps1", "x.html", "x.md"}) {
                const auto outline = defaultLanguages().outline(path, text);
                const auto count = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
                    for (const auto& node : nodes) {
                        nameless += node.name.empty();
                        self(self, node.children);
                    }
                };
                count(count, outline.nodes);
            }
        }
        CHECK_EQ(nameless, 0);
    }
    {   // The Swift grammar is cubic in unclosed comment openers that end a text with no newline: 3,000 of them took minutes before the line was closed.
        std::string openers = "func f() {}\n";
        for (int i = 0; i < 3000; ++i) openers += "/*";
        const auto outline = defaultLanguages().outline("a.swift", openers);
        CHECK(outline.nodes.size() == 1 && outline.nodes.front().name == "f" && outline.nodes.front().last == 1);
    }
    {   // Rust attribute sharing a line with a preceding item must not report wholeLines=true.
        const auto outline = defaultLanguages().outline("a.rs", "const X: i32 = 1; #[inline]\nfn foo() {}\n");
        CHECK_EQ(outline.nodes.size(), std::size_t{1});
        CHECK(outline.nodes.front().name == "foo" && !outline.nodes.front().wholeLines);
    }
    return finish();
}

// The compact, lazy block index (S1, docs/SCALE.md sections 3-4; docs/BACKBONE.md A16): ids are deterministic birth ids; a lazy index (a TextSource, no held
// text) decides exactly what the retaining one decides; a revive probe compares only the retired blocks that can reach the threshold; the per-blob analysis is
// reused. The identity RULES are checked by test_doc_layers, test_attempt_replay and test_corpus; this checks what S1 added.
#include "sub0platform/testing/check.hpp"
#include "bench/corpus.hpp"
#include "sub0canvas/doc_layers.hpp"

#include <array>
#include <format>
#include <algorithm>
#include <cstdint>
#include <map>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

using namespace sub0canvas;
using namespace sub0canvas::bench;

namespace {

/// Every text the stream ever produced, by content id: the document history a source (git) would serve, so an OLD text is available too.
struct History final : TextSource
{
    std::map<std::uint64_t, std::string> byId;
    std::size_t asked = 0;
    void add(const std::string& text) { byId.emplace(BlockIndex::textId(text), text); }
    [[nodiscard]] std::optional<std::string_view> text(std::string_view, std::uint64_t id) const override
    {
        const auto it = byId.find(id);
        if (it == byId.end()) return std::nullopt;
        return std::string_view{it->second};
    }
};

std::string describe(const EventLog& log)
{
    std::string s;
    for (const BlockEvent& e : log) s += std::to_string(e.turn) + ' ' + std::to_string(std::to_underlying(e.carry)) + ' ' + e.id + ' ' + e.path + ' ' + e.name + ' ' + e.detail + '\n';
    return s;
}

std::string blocksOf(const BlockIndex& index)
{
    std::string s;
    for (const Block* b : index.all()) s += b->id + ' ' + std::string{b->path} + ' ' + std::string{b->name} + ' ' + std::string{b->signature} + ' ' + std::to_string(b->first) + '-' + std::to_string(b->last) + '\n';
    return s;
}

struct TestOutliner final : OutlineProvider
{
    explicit TestOutliner(bool newer) : newer(newer) {}

    std::string name() const override { return newer ? "test@2" : "test@1"; }

    Outline outline(std::string_view) const override
    {
        const auto node = [](std::string name, int line) {
            return OutlineNode{"function", name, name, line, line, line, line, line, {}, {}};
        };
        return {{}, name(), {node(newer ? "Scope.first" : "first", 1),
                             newer ? node("third", 3) : node("second", 2)}};
    }

    bool newer;
};

/// Two blocks of one signature on lines 1 and 3; the newer reader finds only the second.
struct TwinOutliner final : OutlineProvider
{
    explicit TwinOutliner(bool newer) : newer(newer) {}
    std::string name() const override { return newer ? "twin@2" : "twin@1"; }
    Outline outline(std::string_view) const override
    {
        const auto node = [](int line) { return OutlineNode{"function", "dup", "dup", line, line, line, line, line, {}, {}}; };
        return {{}, name(), newer ? std::vector<OutlineNode>{node(3)} : std::vector<OutlineNode>{node(1), node(3)}};
    }
    bool newer;
};

std::shared_ptr<const Languages> twinRegistry(bool newer)
{
    auto registry = std::make_shared<Languages>();
    registry->detects("twin", {".twin"});
    registry->add("twin", std::make_shared<TwinOutliner>(newer), 0);
    return registry;
}

/// One `dup` on line 1; the newer reader finds a second on line 3 as well.
struct GrowOutliner final : OutlineProvider
{
    explicit GrowOutliner(bool newer) : newer(newer) {}
    std::string name() const override { return newer ? "grow@2" : "grow@1"; }
    Outline outline(std::string_view text) const override
    {
        const auto node = [](int line) { return OutlineNode{"function", "dup", "dup", line, line, line, line, line, {}, {}}; };
        std::vector<OutlineNode> nodes;
        if (text.starts_with("dup()")) nodes.push_back(node(1));
        if (newer && text.starts_with("dup()\nx\ndup()")) nodes.push_back(node(3));
        return {{}, name(), nodes};
    }
    bool newer;
};

std::shared_ptr<const Languages> growRegistry(bool newer)
{
    auto registry = std::make_shared<Languages>();
    registry->detects("grow", {".grow"});
    registry->add("grow", std::make_shared<GrowOutliner>(newer), 0);
    return registry;
}

/// The whole text is one block: the second word of its first line names it, a first word `class` makes it a class and any other a function.
struct SimOutliner final : OutlineProvider
{
    explicit SimOutliner(bool newer) : newer(newer) {}
    std::string name() const override { return newer ? "sim@2" : "sim@1"; }
    IdentityKinds identityKinds() const override
    {
        static constexpr std::array<std::string_view, 1> defaults{"function"}, optional{"class"};
        return {defaults, optional};
    }
    Outline outline(std::string_view text) const override
    {
        if (text.empty()) return {{}, name(), {}};
        const auto firstLine = text.substr(0, text.find('\n'));
        const auto space = firstLine.find(' ');
        const std::string kind = firstLine.starts_with("class") ? "class" : "function";
        const std::string leaf(firstLine.substr(space + 1));
        const int last = static_cast<int>(std::ranges::count(text, '\n'));
        return {{}, name(), {OutlineNode{kind, leaf, leaf, 1, last, 1, 1, last, std::string(firstLine), {}}}};
    }
    bool newer;
};

std::shared_ptr<const Languages> simRegistry(bool newer)
{
    auto registry = std::make_shared<Languages>();
    registry->detects("python", {".sim"});   // a language the policy knows, so that its kinds can be set
    registry->add("python", std::make_shared<SimOutliner>(newer), 0);
    return registry;
}

std::shared_ptr<const Languages> testRegistry(bool newer)
{
    auto registry = std::make_shared<Languages>();
    registry->detects("fixture", {".fixture"});
    registry->add("fixture", std::make_shared<TestOutliner>(newer), 0);
    return registry;
}

}  // namespace

int main()
{
    {   // R-BLK-10: a provider switch on identical bytes carries a qualified identity and holds unseen blocks.
        const std::string path = "sample.fixture";
        const std::string text = "first()\nsecond()\nthird()\n";
        const auto oldRegistry = testRegistry(false), newRegistry = testRegistry(true);
        BlockIndex index(oldRegistry);
        index.update(path, text);
        const std::string first = index.blocks(path).at(0)->id, second = index.blocks(path).at(1)->id;
        index.setLanguages(newRegistry);
        index.setTurn(2);
        index.update(path, text);
        const auto& report = index.outlinerReconciliations().at(0);
        CHECK(report.path == path && report.language == "fixture" && report.from == "test@1" && report.to == "test@2" && report.turn == 2);
        CHECK(report.carried == std::vector<std::string>{first});
        CHECK(report.added == std::vector<std::string>{index.blocks(path).at(1)->id});
        CHECK(report.unplaced == std::vector<std::string>{second});
        CHECK(index.resolve(first) && index.resolve(first)->name == "Scope.first");
        CHECK(!index.resolve(second) && index.retiredCount() == 0);
        const auto parses = index.stats().parses;
        index.update(path, text);
        CHECK(index.stats().parses == parses && index.outlinerReconciliations().size() == 1);
        index.setLanguages(oldRegistry);
        index.update(path, text);
        CHECK(index.resolve(first) && index.resolve(first)->name == "first");
        CHECK(index.resolve(second) && index.resolve(second)->name == "second");
    }
    {
        const std::string path = "sample.fixture";
        BlockIndex index(testRegistry(false));
        index.update(path, "first()\nsecond()\n");
        const std::string removed = index.blocks(path).at(1)->id;
        index.setLanguages(testRegistry(true));
        index.setTurn(2);
        index.update(path, "first()\n\nthird()\n");
        CHECK(index.outlinerReconciliations().back().unplaced.empty());
        CHECK(index.retiredCount() > 0);
        CHECK(std::ranges::any_of(index.events(), [&](const BlockEvent& e) {
            return e.id == removed && e.carry == Carry::retired && e.turn == 2;
        }));
    }
    {   // S22 (first step): when only the reader changes, blocks of one signature pair by the line of their declaration, so the block that is still found keeps its own id
        BlockIndex index(twinRegistry(false));
        index.update("a.twin", "dup()\nx\ndup()\n");
        const std::string upper = index.blocks("a.twin").at(0)->id, lower = index.blocks("a.twin").at(1)->id;
        CHECK(upper != lower);
        index.setLanguages(twinRegistry(true));
        index.setTurn(2);
        index.update("a.twin", "dup()\nx\ndup()\n");
        CHECK_EQ(index.blocks("a.twin").size(), std::size_t{1});
        CHECK_EQ(index.blocks("a.twin").at(0)->id, lower);
    }
    {   // A reader changing with an edit: a declaration still written is held for its items, and one the edit removed is retired.
        const std::string path = "sample.fixture";
        BlockIndex index(testRegistry(false));
        index.update(path, "first()\nsecond()\n");
        const std::string second = index.blocks(path).at(1)->id;
        index.setLanguages(testRegistry(true));
        index.setTurn(2);
        index.update(path, "first()\n    second()\nthird()\n");
        CHECK(index.outlinerReconciliations().back().unplaced == std::vector<std::string>{second});
        CHECK(index.unplaced(second) && !index.resolve(second));
        CHECK(!index.unplaced(index.blocks(path).at(0)->id));
        // Held only while its declaration is written: deleting the code retires it, as it does an id the identity policy holds.
        index.setTurn(3);
        index.update(path, "first()\n\nthird()\n");
        CHECK(!index.unplaced(second));
        CHECK(std::ranges::any_of(index.events(), [&](const BlockEvent& e) { return e.id == second && e.carry == Carry::retired && e.turn == 3; }));
    }
    {   // S10: an id a change of reader left unplaced comes back only in its own file, never to a block of another file with the same declaration
        BlockIndex index(testRegistry(false));
        index.update("a.fixture", "first()\nsecond()\n");
        const std::string second = index.blocks("a.fixture").at(1)->id;
        index.setLanguages(testRegistry(true));
        index.setTurn(2);
        index.update("a.fixture", "first()\nsecond()\n");
        CHECK(index.unplaced(second));
        index.setLanguages(testRegistry(false));
        index.setTurn(3);
        index.update("b.fixture", "first()\nsecond()\n");
        CHECK_EQ(index.blocks("b.fixture").size(), std::size_t{2});
        CHECK(index.blocks("b.fixture").at(1)->id != second);
        CHECK(index.unplaced(second));
        // In its own file it does come back.
        index.setTurn(4);
        index.update("a.fixture", "first()\nsecond()\n");
        CHECK(index.resolve(second) && !index.unplaced(second));
    }
    {   // S10: after a change of reader a block looks for a retired id only in its own file, so a new block does not take the id of a same-looking block that left another file
        BlockIndex index(growRegistry(false));
        index.update("a.grow", "dup()\nx\ndup()\n");
        CHECK_EQ(index.blocks("a.grow").size(), std::size_t{1});
        index.update("b.grow", "dup()\n");
        const std::string left = index.blocks("b.grow").at(0)->id;
        index.setTurn(2);
        index.update("b.grow", "x\n");
        CHECK(!index.resolve(left));
        index.setLanguages(growRegistry(true));
        index.setTurn(3);
        index.update("a.grow", "dup()\nx\ndup()\n");
        CHECK_EQ(index.blocks("a.grow").size(), std::size_t{2});
        CHECK(index.blocks("a.grow").at(1)->id != left);
        CHECK(!index.resolve(left));
    }
    {   // S10 on the similarity path: after a change of reader a block of another name looks only in its own file, whatever body a retired block of another file had
        const std::string body = "alpha beta gamma delta\nepsilon zeta eta theta\niota kappa lambda mu\nnu xi omicron pi\n";
        BlockIndex index(simRegistry(false));
        index.update("a.sim", "other\n");
        index.update("b.sim", "func f\n" + body);
        const std::string left = index.blocks("b.sim").at(0)->id;
        index.setTurn(2);
        index.update("b.sim", "");
        CHECK(!index.resolve(left));
        index.setLanguages(simRegistry(true));
        index.setTurn(3);
        index.update("a.sim", "func g\n" + body);
        CHECK_EQ(index.blocks("a.sim").size(), std::size_t{1});
        CHECK(index.blocks("a.sim").at(0)->id != left);
        CHECK(!index.resolve(left));
        // Control: with no change of reader the same body does bring the id back from another file.
        BlockIndex plain(simRegistry(false));
        plain.update("a.sim", "other\n");
        plain.update("b.sim", "func f\n" + body);
        const std::string moved = plain.blocks("b.sim").at(0)->id;
        plain.setTurn(2);
        plain.update("b.sim", "");
        plain.setTurn(3);
        plain.update("a.sim", "func g\n" + body);
        CHECK_EQ(plain.blocks("a.sim").at(0)->id, moved);
    }
    {   // S10: an id an identity policy holds is never brought back by a similar body alone, in its file or another
        const std::string body = "alpha beta gamma delta\nepsilon zeta eta theta\niota kappa lambda mu\nnu xi omicron pi\n";
        BlockIndex index(simRegistry(false));
        CHECK(index.setIdentityPolicy({{{"python", {"class", "function"}}}}).has_value());
        index.update("a.sim", "class C\n" + body);
        const std::string held = index.blocks("a.sim").at(0)->id;
        CHECK(index.setIdentityPolicy({{{"python", {"function"}}}}).has_value());
        CHECK(index.unplaced(held));
        index.setTurn(2);
        index.update("a.sim", "func g\n" + body);
        CHECK(index.blocks("a.sim").at(0)->id != held);
        index.update("b.sim", "func h\n" + body);
        CHECK(index.blocks("b.sim").at(0)->id != held);
    }
    {   // S73 (plan P4): the setting for the comments above a declaration is read, written back and counted as a change of policy
        CHECK(parseIdentityPolicy(R"({"python":{"docComments":"outside"}})").value().docCommentsOutside.contains("python"));
        CHECK(parseIdentityPolicy(R"({"python":{"docComments":"inside"}})").value().docCommentsOutside.empty());
        CHECK(!parseIdentityPolicy(R"({"python":{"docComments":"above"}})").has_value());
        const auto outside = parseIdentityPolicy(R"({"python":{"docComments":"outside"}})").value();
        const auto again = parseIdentityPolicy(identityPolicyJson(outside));
        CHECK(again.has_value() && *again == outside);
        BlockIndex index;
        const std::string text = "# note\ndef f():\n    return 1\n";
        index.update("a.py", text);
        CHECK_EQ(index.blocks("a.py").at(0)->first, 1);
        const auto id = index.blocks("a.py").at(0)->id;
        CHECK(index.setIdentityPolicy(outside).has_value());
        CHECK_EQ(index.blocks("a.py").at(0)->first, 2);
        CHECK_EQ(index.blocks("a.py").at(0)->id, id);   // the span moves, the id does not
        CHECK(!index.outlinerReconciliations().empty() && index.outlinerReconciliations().back().docCommentsTo.at("python") == "outside");
        CHECK(index.setIdentityPolicy({}).has_value());
        CHECK_EQ(index.blocks("a.py").at(0)->first, 1);
        CHECK_EQ(index.blocks("a.py").at(0)->id, id);
    }
    CorpusSpec spec;
    spec.seed = 5;
    spec.targetLines = 8'000;
    const auto corpus = generateCorpus(spec);
    CHECK(corpus.has_value());
    if (!corpus) return finish();

    // The stream, applied three ways: retaining index, retaining index again (determinism), lazy index over a history source.
    BlockIndex retaining, again, lazy;
    History history;
    lazy.setTextSource(&history);
    for (const auto& [path, text] : corpus->files) history.add(text);
    EditStream stream(*corpus, 21);
    for (const auto& [path, text] : corpus->files) { retaining.update(path, text); again.update(path, text); lazy.update(path, text); }
    std::vector<Commit> commits;
    for (int i = 0; i < 150; ++i) commits.push_back(stream.next());
    for (const Commit& c : commits) for (const FileChange& ch : c.changes) if (ch.text) history.add(*ch.text);
    history.add(std::string());
    for (const auto& [i, commit] : std::views::enumerate(commits)) {
        for (BlockIndex* x : {&retaining, &again, &lazy}) x->setTurn(static_cast<int>(i) + 1);
        for (const FileChange& ch : commit.changes)
            for (BlockIndex* x : {&retaining, &again, &lazy}) x->update(ch.path, ch.text ? *ch.text : std::string());
    }
    CHECK(retaining.events().size() > 1000);

    // A16: the same history gives the same ids (no counter, no coordination); the id is opaque but fixed in form.
    CHECK_EQ(describe(retaining.events()), describe(again.events()));
    CHECK_EQ(blocksOf(retaining), blocksOf(again));
    for (const Block* b : retaining.all()) { CHECK_EQ(b->id.size(), std::size_t{13}); CHECK(b->id[0] == 'b'); CHECK(retaining.resolve(b->id) == b); }
    {   // ids are unique among live blocks
        std::map<std::string, int> seen;
        for (const Block* b : retaining.all()) CHECK_EQ(++seen[b->id], 1);
    }
    {   // a different birth revision gives different ids; the same one gives the same
        BlockIndex a, b, c;
        a.setBirthRevision("r1");
        b.setBirthRevision("r2");
        c.setBirthRevision("r1");
        const std::string text = "int f(int x)\n{\n    return x + 1;\n}\nint g(int x)\n{\n    return x + 1;\n}\n";
        a.update("a.cpp", text);
        b.update("a.cpp", text);
        c.update("a.cpp", text);
        CHECK(blocksOf(a) != blocksOf(b));
        CHECK_EQ(blocksOf(a), blocksOf(c));
        CHECK_EQ(a.liveCount(), std::size_t{2});
    }
    {   // identical births in one file (the same signature twice) get distinct ids: the ordinal of A16
        BlockIndex x;
        x.update("a.cpp", "void run()\n{\n    go();\n}\nvoid run()\n{\n    go();\n}\n");
        const auto bs = x.blocks("a.cpp");
        CHECK_EQ(bs.size(), std::size_t{2});
        CHECK(bs.size() == 2 && bs[0]->id != bs[1]->id);
    }

    // The lazy index decides exactly what the retaining one does (it reads the old texts back instead of holding them).
    CHECK_EQ(describe(retaining.events()), describe(lazy.events()));
    CHECK_EQ(blocksOf(retaining), blocksOf(lazy));
    CHECK(lazy.stats().textFetches > 0);       // it did read texts back
    CHECK_EQ(retaining.retiredCount(), lazy.retiredCount());

    // A source that cannot supply an old text degrades, never fails: the blocks are retired, none renamed or merged on text it does not have.
    {
        History empty;
        BlockIndex blind;
        blind.setTextSource(&empty);
        blind.update("a.cpp", "int alpha(int x)\n{\n    int y = x * 2;\n    return y + x;\n}\n");
        blind.update("a.cpp", "int beta(int x)\n{\n    int y = x * 2;\n    return y + x;\n}\n");
        CHECK_EQ(blind.liveCount(), std::size_t{1});
        CHECK(blind.events().back().carry == Carry::retired || blind.events().back().carry == Carry::added);
        BlockIndex sighted;   // the same edit with the texts available is a rename
        sighted.update("a.cpp", "int alpha(int x)\n{\n    int y = x * 2;\n    return y + x;\n}\n");
        sighted.update("a.cpp", "int beta(int x)\n{\n    int y = x * 2;\n    return y + x;\n}\n");
        bool renamed = false;
        for (const BlockEvent& e : sighted.events()) renamed = renamed || e.carry == Carry::renamed;
        CHECK(renamed);
    }

    // The index holds no text: a cold build with a source reads none back (no rule needs an old text), and a lazy index is much smaller than a retaining one.
    {
        BlockIndex cold;
        History h;
        cold.setTextSource(&h);
        for (const auto& [path, text] : corpus->files) cold.update(path, text);
        CHECK_EQ(cold.stats().textFetches, std::size_t{0});
        CHECK_EQ(cold.stats().parses, corpus->files.size());
    }

    // A revive probe does not scan the retired set: retire every block of the corpus, then bring one file's blocks back in a form that is NOT the same signature
    // (so only the similarity rule can find them): the candidates compared stay a small fraction of retired x probes.
    {
        BlockIndex x;
        for (const auto& [path, text] : corpus->files) x.update(path, text);
        const std::size_t live = x.liveCount();
        History h;
        for (const auto& [path, text] : corpus->files) x.update(path, std::string());
        CHECK_EQ(x.liveCount(), std::size_t{0});
        CHECK_EQ(x.retiredCount(), live);
        const auto& [path, text] = *corpus->files.begin();
        std::string renamedText = text;
        for (std::size_t p = 0; (p = renamedText.find("(", p)) != std::string::npos; p += 2) renamedText.insert(p, "X");   // every function name gains a suffix: signatures differ
        const std::size_t before = x.stats().reviveCandidates;
        x.update(path, renamedText);
        const std::size_t compared = x.stats().reviveCandidates - before;
        CHECK(x.liveCount() > 0);
        CHECK(compared < x.liveCount() * 20);              // not liveCount x retiredCount
        CHECK(compared * 10 < x.liveCount() * live);
    }

    // The thresholds are met exactly, at the edge, by the filters in front of the rules (they may over-report, never under-report):
    //   revive: a block of 10 tokens retired, a new block holding 8 of them (Jaccard 0.8 exactly, signature different) takes its id back;
    //   merge: a block of 10 tokens retired while a new block holds 6 of them (containment 0.6 exactly) is merged into it, and with 5 it is not.
    {
        const auto body = [](const std::string& tag, int from, int to) {
            std::string s;
            for (int i = from; i < to; ++i) s += "    u" + tag + "_" + std::to_string(i) + "();\n";
            return s;
        };
        BlockIndex x;
        const int trials = 30;
        for (int k = 0; k < trials; ++k) x.update("r" + std::to_string(k) + ".cpp", "void f" + std::to_string(k) + "()\n{\n" + body(std::to_string(k), 0, 10) + "}\n");
        std::map<std::string, std::string> ids;
        for (int k = 0; k < trials; ++k) ids["r" + std::to_string(k) + ".cpp"] = x.blocks("r" + std::to_string(k) + ".cpp")[0]->id;
        for (int k = 0; k < trials; ++k) x.update("r" + std::to_string(k) + ".cpp", std::string());
        for (int k = 0; k < trials; ++k) x.update("q" + std::to_string(k) + ".cpp", "void g" + std::to_string(k) + "()\n{\n" + body(std::to_string(k), 0, 8) + "}\n");
        int revived = 0;
        for (int k = 0; k < trials; ++k) {
            const auto bs = x.blocks("q" + std::to_string(k) + ".cpp");
            revived += bs.size() == 1 && bs[0]->id == ids["r" + std::to_string(k) + ".cpp"];
        }
        CHECK_EQ(revived, trials);

        BlockIndex m;
        int merged = 0, orphaned = 0;
        for (int k = 0; k < trials; ++k) {
            const std::string t = std::to_string(k), a = "a" + t + ".cpp";
            m.update(a, "void x" + t + "()\n{\n" + body("x" + t, 0, 10) + "}\n");
            const std::string before = m.blocks(a)[0]->id;
            const int shared = k % 2 == 0 ? 6 : 5;   // 0.6 merges, 0.5 does not
            m.update(a, "void y" + t + "()\n{\n" + body("x" + t, 0, shared) + body("y" + t, 0, 10) + "}\n");
            const Block* now = m.resolve(before);
            const bool follows = now != nullptr && now->name == "y" + t;
            merged += shared == 6 && follows;
            orphaned += shared == 5 && now == nullptr;
        }
        CHECK_EQ(merged, trials / 2);
        CHECK_EQ(orphaned, trials / 2);
    }

    // A chain of merges of any length resolves to the block at its end (spec section 10).
    {
        constexpr int kLinks = 20;
        const auto body = [](int k) {
            std::string out;
            for (int line = 0; line < 4; ++line) out += std::format("    take{}_{}(from{}_{});\n", k, line, k, line);
            return out;
        };
        BlockIndex x;
        std::string grown;
        std::string first;
        for (int step = 0; step <= kLinks; ++step) {
            grown += body(step);   // the block of this step holds everything merged before it
            std::string text = std::format("int f{}()\n{{\n{}}}\n", step, grown);
            for (int later = step + 1; later <= kLinks; ++later) text += std::format("int f{}()\n{{\n{}}}\n", later, body(later));
            x.setTurn(step);
            x.update("chain.cpp", text);
            if (step == 0) first = x.blocks("chain.cpp").at(0)->id;
        }
        const Block* end = x.resolve(first);
        CHECK(end != nullptr);
        CHECK(end != nullptr && end->name == std::format("f{}", kLinks));
        CHECK(!x.unplaced(first));
    }

    // What each rule of carrying an id records, and what a body is compared by (block identity spec S5, S8 to S11, S18 to S20, S29 to S36, S41).
    {
        const auto fn = [](std::string_view signature, std::string_view body) { return std::format("{}\n{{\n{}}}\n", signature, body); };
        const std::string body = "    alpha(beta);\n    gamma(delta);\n";
        const std::string unlike = "    one(two);\n    three(four);\n";
        const auto lastOf = [](const BlockIndex& x) {
            BlockEvent last;
            for (const BlockEvent& e : x.events()) last = e;
            return last;
        };
        const auto idIn = [](const BlockIndex& x, const std::string& path) { return std::string{x.blocks(path).at(0)->id}; };
        /// Whether `after` is the block `before` was, going by the id.
        const auto carried = [&](const std::string& before, const std::string& after) {
            BlockIndex x;
            x.update("a.cpp", before);
            const std::string id = idIn(x, "a.cpp");
            x.update("a.cpp", after);
            return idIn(x, "a.cpp") == id;
        };

        BlockIndex x;
        x.update("a.cpp", fn("int f(int)", body));
        CHECK(lastOf(x).carry == Carry::added);
        const std::string id = idIn(x, "a.cpp");
        x.update("a.cpp", fn("int f(long)", body));
        CHECK(lastOf(x).carry == Carry::resigned);
        CHECK_EQ(lastOf(x).detail, std::string{"int f(int)"});
        x.update("a.cpp", fn("int g(long)", body));
        CHECK(lastOf(x).carry == Carry::renamed);
        CHECK_EQ(lastOf(x).detail, std::string{"f"});
        // A retired record stays until its id comes back, which is recorded with the file it left; the id is never another block's.
        x.update("a.cpp", "");
        x.update("b.cpp", fn("int other()", unlike));
        CHECK(idIn(x, "b.cpp") != id);
        x.update("b.cpp", fn("int other()", "    one(two);\n"));
        CHECK_EQ(x.retiredCount(), std::size_t{1});
        x.update("c.cpp", fn("int g(long)", body));
        CHECK_EQ(idIn(x, "c.cpp"), id);
        CHECK(lastOf(x).carry == Carry::revived);
        CHECK_EQ(lastOf(x).detail, std::string{"a.cpp"});
        CHECK_EQ(x.retiredCount(), std::size_t{0});

        // Compared by identifiers and numbers outside literals and `//` comments, from below the signature.
        CHECK(carried(fn("int f()", "    say(\"a b c d e f\"); // g h i j k l\n    alpha(beta);\n"),
                      fn("int h()", "    say(\"m n o p q r\"); // s t u v w x\n    alpha(beta);\n")));
        CHECK(!carried(fn("int f()", "    alpha(beta, \"same words here\");\n    gamma(delta);\n"),
                       fn("int h()", "    one(two, \"same words here\");\n    three(four);\n")));
        // Fewer than 3 tokens is never compared.
        CHECK(!carried(fn("int f()", "    alpha(beta);\n"), fn("int h()", "    alpha(beta);\n")));
        CHECK(carried(fn("int f()", "    alpha(beta, gamma);\n"), fn("int h()", "    alpha(beta, gamma);\n")));
        // A signature: runs of space collapse and a trailing brace goes, so those are no edit of it; other spacing is.
        const auto detailAfter = [&](const std::string& after) {
            BlockIndex y;
            y.update("a.cpp", fn("int f(int a)", body));
            y.update("a.cpp", after);
            return lastOf(y);
        };
        CHECK(detailAfter(fn("int    f(int a)", body)).carry == Carry::added);   // the same collapsed text: no event
        CHECK(detailAfter("int f(int a) {\n" + body + "}\n").carry != Carry::resigned);
        CHECK(detailAfter(fn("int f( int a )", body)).carry == Carry::resigned);

        // The innermost block of a line; blocks in file order, all() in path order; a name matches whole or local.
        BlockIndex py;
        const auto policy = parseIdentityPolicy(R"({"python": {"kinds": ["class", "function"]}})");
        CHECK(policy && py.setIdentityPolicy(*policy).has_value());
        py.update("z.py", "def late():\n    return 1\n");
        py.update("m.py", "class C:\n    def m(self):\n        return 1\n\ndef after():\n    return 2\n");
        CHECK(py.at("m.py", 3) != nullptr && py.at("m.py", 3)->name == "C.m");
        CHECK(py.at("m.py", 1) != nullptr && py.at("m.py", 1)->name == "C");
        CHECK(py.at("m.py", 4) == nullptr || py.at("m.py", 4)->name == "C");
        std::vector<std::string> order;
        for (const Block* b : py.all()) order.emplace_back(b->name);
        CHECK((order == std::vector<std::string>{"C", "C.m", "after", "late"}));
        CHECK_EQ(py.named("C.m").size(), std::size_t{1});
        CHECK(py.named("m") == py.named("C.m"));
        CHECK(py.named("C.").empty());

        // A source that cannot supply the old text: nothing is kept of it, no literals, and neither renamed nor merged.
        History none;
        BlockIndex blind;
        blind.setTextSource(&none);
        blind.update("a.cpp", fn("int f()", "    say(\"hello\");\n    alpha(beta);\n"));
        const std::string unread = idIn(blind, "a.cpp");
        for (const auto& literals : blind.literals("a.cpp")) CHECK(literals.empty());
        blind.update("a.cpp", fn("int h()", "    say(\"hello\");\n    alpha(beta);\n"));
        CHECK(idIn(blind, "a.cpp") != unread);
        CHECK(blind.resolve(unread) == nullptr);
    }

    // A block an edit moves below the depth limit is retired, as a removed one is (block discovery spec S58a).
    {
        BlockIndex x;
        const auto shallow = parseIdentityPolicy(R"({"python": {"depth": 1}})");
        CHECK(shallow && x.setIdentityPolicy(*shallow).has_value());
        x.update("a.py", "def f():\n    return 2\n");
        const std::string id{x.blocks("a.py").at(0)->id};
        x.update("a.py", "class C:\n    def f():\n        return 2\n");
        CHECK(x.blocks("a.py").empty());
        CHECK(x.resolve(id) == nullptr && !x.unplaced(id));
        CHECK_EQ(x.retiredCount(), std::size_t{1});
    }

    // R-ID-13.
    // Across files a name and signature are not enough: the body must be alike, so an unrelated `main` does not take a deleted one's id (and its items).
    {
        const std::string first = "int main()\n{\n    load(config);\n    serve(port);\n    return status;\n}\n";
        const std::string other = "int main()\n{\n    parse(arguments);\n    print(report);\n    return 0;\n}\n";
        const std::string moved = "int main()\n{\n    load(config);\n    serve(port);\n    flush(log);\n    return status;\n}\n";
        const auto idAfter = [&](const std::string& path, const std::string& text) {
            BlockIndex x;
            x.update("a.cpp", first);
            const std::string before = x.blocks("a.cpp").at(0)->id;
            x.update("a.cpp", "");
            x.update(path, text);
            return x.blocks(path).at(0)->id == before;
        };
        CHECK(!idAfter("b.cpp", other));
        CHECK(idAfter("b.cpp", moved));
        CHECK(idAfter("a.cpp", other));   // written again in its own file: as before
        // One change of several files keeps a moved block its id whatever order they are listed in: here the destination first (R-ID-9).
        for (const bool deleted : {true, false}) {
            BlockIndex x;
            x.update("a.cpp", first);
            const std::string before = x.blocks("a.cpp").at(0)->id;
            const std::vector<FileUpdate> change{{"b.cpp", std::string_view{moved}},
                                                 {"a.cpp", deleted ? std::optional<std::string_view>{} : std::optional<std::string_view>{"int kept;\n"}}};
            std::vector<std::size_t> order;
            x.update(change, [&](std::size_t i) { order.push_back(i); });
            CHECK_EQ(x.blocks("b.cpp").at(0)->id, before);
            CHECK((order == std::vector<std::size_t>{1, 0}));
        }
        // A body that could not be read is unknown, not equal to an empty one.
        History none;
        BlockIndex blind;
        blind.setTextSource(&none);
        blind.update("a.cpp", first);
        const std::string lost = blind.blocks("a.cpp").at(0)->id;
        blind.update("a.cpp", "");
        blind.update("b.cpp", "int main()\n{\n}\n");
        CHECK(blind.blocks("b.cpp").at(0)->id != lost);
    }

    // Literals are read back from the text, per block, in file order.
    {
        BlockIndex x;
        x.update("l.cpp", "int f()\n{\n    return parse(\"asin\");\n}\nint g()\n{\n    return 1;\n}\n");
        const auto lits = x.literals("l.cpp");
        CHECK_EQ(lits.size(), std::size_t{2});
        CHECK(lits.size() == 2 && lits[0].count("asin") == 1 && lits[1].empty());
    }

    // A copy of an index is independent: updating it leaves the original alone, and ids agree where the history does.
    {
        BlockIndex x;
        x.update("p.cpp", "int f(int x)\n{\n    return x;\n}\n");
        BlockIndex y = x;
        y.update("q.cpp", "int g(int x)\n{\n    return x + 1;\n}\n");
        CHECK_EQ(x.liveCount(), std::size_t{1});
        CHECK_EQ(y.liveCount(), std::size_t{2});
        CHECK(y.resolve(x.blocks("p.cpp")[0]->id) != nullptr);
        CHECK(x.resolve(y.blocks("q.cpp")[0]->id) == nullptr);
    }
    {   // R-BLK-12: a change of the kinds that carry identity is a reported migration; ids of kinds still carried do not move.
        const std::string py = "class C:\n    def m(self):\n        return 1\n\ndef f():\n    return 2\n";
        const std::string cpp = "struct S { void f() { g(); }\n};\n";
        const std::string page = "<main id=\"app\">\n<script>\nfunction run() { return 1; }\n</script>\n</main>\n";
        const auto idOf = [](const BlockIndex& index, const std::string& path, std::string_view name) {
            for (const auto* b : index.blocks(path))
                if (b->name == name) return std::string(b->id);
            return std::string();
        };
        BlockIndex index;
        index.setBirthRevision("r1");
        index.update("a.py", py);
        index.update("s.cpp", cpp);
        index.update("p.html", page);
        const auto m = idOf(index, "a.py", "C.m"), f = idOf(index, "a.py", "f"), member = idOf(index, "s.cpp", "S::f");
        const auto events = index.events().size();

        // Naming the defaults is no change.
        CHECK(index.setIdentityPolicy({{{"python", {"function"}}}}).has_value());
        CHECK(index.outlinerReconciliations().empty());
        CHECK_EQ(index.events().size(), events);
        CHECK(!index.setIdentityPolicy({{{"python", {"method"}}}}).has_value());
        CHECK_EQ(index.identityPolicy().kinds.size(), std::size_t{1});

        const IdentityPolicy wide{{{"cpp", {"function", "struct"}}, {"python", {"class", "function"}}}};
        CHECK(index.setIdentityPolicy(wide).has_value());
        CHECK_EQ(idOf(index, "a.py", "C.m"), m);
        CHECK_EQ(idOf(index, "a.py", "f"), f);
        CHECK_EQ(idOf(index, "s.cpp", "S::f"), member);   // a struct declared on the same line takes no function's id
        const auto c = idOf(index, "a.py", "C");
        CHECK(!c.empty() && c != m);
        CHECK(!idOf(index, "s.cpp", "S").empty());
        CHECK_EQ(index.outlinerReconciliations().size(), std::size_t{2});
        const auto record = index.outlinerReconciliations().front();   // a.py: paths in order
        CHECK_EQ(record.path, std::string("a.py"));
        CHECK_EQ(record.added.size(), std::size_t{1});
        CHECK_EQ(record.carried.size(), std::size_t{2});
        CHECK(record.identityFrom.at("python") == std::vector<std::string>{"function"});
        CHECK((record.identityTo.at("python") == std::vector<std::string>{"class", "function"}));

        // Narrowed away: held, not retired; widened again: the same id comes back.
        const auto retired = index.retiredCount();
        CHECK(index.setIdentityPolicy({}).has_value());
        CHECK(index.unplaced(c));
        CHECK(index.resolve(c) == nullptr);
        CHECK_EQ(index.retiredCount(), retired);
        CHECK(index.setIdentityPolicy(wide).has_value());
        CHECK_EQ(idOf(index, "a.py", "C"), c);
        CHECK(!index.unplaced(c));

        // A region follows its own language, in a file of another.
        const auto run = idOf(index, "p.html", "run");
        CHECK(!run.empty());
        const auto elements = index.blocks("p.html").size() - 1;
        CHECK(index.setIdentityPolicy({{{"javascript", {}}}}).has_value());
        CHECK(index.unplaced(run));
        CHECK_EQ(index.blocks("p.html").size(), elements);

        // A copy carries the policy, and an edit after a change of kinds keeps the ids of what stays.
        BlockIndex copy = index;
        CHECK(copy.identityPolicy() == index.identityPolicy());
        copy.update("a.py", py + "\ndef g():\n    return 3\n");
        CHECK_EQ(idOf(copy, "a.py", "f"), f);

        CHECK_EQ(identityPolicyJson(wide), std::string(R"({"cpp":["function","struct"],"python":["class","function"]})"));
        CHECK(parseIdentityPolicy(identityPolicyJson(wide)).value() == wide);
        CHECK(!parseIdentityPolicy(R"({"python":"class"})").has_value());
        CHECK(!parseIdentityPolicy("[]").has_value());
    }
    {   // A text the index cannot have is reconciled when it next sees it, and nothing is retired meanwhile.
        struct Gone : TextSource
        {
            std::optional<std::string_view> text(std::string_view, std::uint64_t) const override { return std::nullopt; }
        };
        const std::string py = "class C:\n    def m(self):\n        return 1\n";
        BlockIndex index;
        index.update("a.py", py);
        Gone gone;
        index.setTextSource(&gone);
        CHECK(index.setIdentityPolicy({{{"python", {"class"}}}}).has_value());
        CHECK(index.outlinerReconciliations().empty());
        index.update("a.py", py);
        CHECK_EQ(index.outlinerReconciliations().size(), std::size_t{1});
        CHECK_EQ(index.blocks("a.py").size(), std::size_t{1});
        CHECK_EQ(index.retiredCount(), std::size_t{0});
    }
    // A held block comes back for its own declaration only (R-BLK-12).
    {
        const auto policy = [](std::initializer_list<const char*> kinds) {
            IdentityPolicy p;
            p.kinds["python"] = std::vector<std::string>(kinds.begin(), kinds.end());
            return p;
        };
        const auto idOf = [](const BlockIndex& index, const std::string& path, std::string_view name, std::size_t nth = 0) {
            for (const Block* b : index.blocks(path))
                if (b->name == name && nth-- == 0) return std::string{b->id};
            return std::string{};
        };
        const std::string body = "    def run(self):\n        total = first + second + third\n        return total * fourth\n";
        const std::string holder = "class Holder:\n" + body;

        BlockIndex index;
        CHECK(index.setIdentityPolicy(policy({"class", "function"})).has_value());
        index.update("a.py", holder);
        const std::string kept = idOf(index, "a.py", "Holder");
        CHECK(index.setIdentityPolicy(policy({"function"})).has_value());
        index.update("a.py", holder + "class Copy:\n" + body);
        CHECK(idOf(index, "a.py", "Copy.run") != kept);   // a similar body is not the held block
        CHECK(index.unplaced(kept));
        CHECK(index.setIdentityPolicy(policy({"class", "function"})).has_value());
        CHECK_EQ(idOf(index, "a.py", "Holder"), kept);

        // Identical declarations come back in file order.
        for (int round = 0; round < 8; ++round) {
            const std::string path = "same" + std::to_string(round) + ".py";
            index.update(path, "if x:\n    class C:\n        a = 1\nelse:\n    class C:\n        a = 2\n");
            const std::string upper = idOf(index, path, "C", 0), lower = idOf(index, path, "C", 1);
            CHECK(!upper.empty() && !lower.empty() && upper != lower);
            CHECK(index.setIdentityPolicy(policy({"function"})).has_value());
            CHECK(index.setIdentityPolicy(policy({"class", "function"})).has_value());
            CHECK_EQ(idOf(index, path, "C", 0), upper);
            CHECK_EQ(idOf(index, path, "C", 1), lower);
        }

        // Deleting the declaration retires a held id; written in another file, it comes back there.
        CHECK(index.setIdentityPolicy(policy({"function"})).has_value());
        CHECK(index.unplaced(kept));
        index.update("a.py", "");
        CHECK(!index.unplaced(kept));
        index.update("moved.py", holder);
        CHECK(index.setIdentityPolicy(policy({"class", "function"})).has_value());
        CHECK_EQ(idOf(index, "moved.py", "Holder"), kept);
    }

    // A depth limit (R-BLK-12): unlimited unless set, counted over the blocks around one whether or not their kinds are carried.
    {
        const auto names = [](const BlockIndex& index, const std::string& path) {
            std::vector<std::string> out;
            for (const Block* b : index.blocks(path)) out.emplace_back(b->name);
            std::ranges::sort(out);
            return out;
        };
        const std::string code = "class C:\n    def m(self):\n        return 1\n\ndef f():\n    return 2\n";
        BlockIndex index;
        index.update("a.py", code);
        const auto all = names(index, "a.py");
        CHECK_EQ(all.size(), std::size_t{2});   // C.m is at level 2: its class counts though classes are not carried

        const auto shallow = parseIdentityPolicy(R"({"python": {"depth": 1}})");
        CHECK(shallow.has_value());
        CHECK(shallow && index.setIdentityPolicy(*shallow).has_value());
        CHECK(names(index, "a.py") == std::vector<std::string>{"f"});
        CHECK(!index.outlinerReconciliations().empty() && index.outlinerReconciliations().back().depthTo.at("python") == 1);

        const auto two = parseIdentityPolicy(R"({"python": {"kinds": ["function"], "depth": 2}})");
        CHECK(two && index.setIdentityPolicy(*two).has_value());
        CHECK_EQ(names(index, "a.py").size(), std::size_t{2});
        CHECK(index.setIdentityPolicy({}).has_value());
        CHECK(names(index, "a.py") == all);

        const auto yaml = parseIdentityPolicy(R"({"yaml": {"kinds": ["property"], "depth": 2}})");
        CHECK(yaml && index.setIdentityPolicy(*yaml).has_value());
        index.update("w.yaml", "jobs:\n  build:\n    steps:\n      shell: bash\n      other: 1\n");
        CHECK_EQ(names(index, "w.yaml").size(), std::size_t{2});

        CHECK(yaml && parseIdentityPolicy(identityPolicyJson(*yaml)) == *yaml);
        CHECK(!parseIdentityPolicy(R"({"python": {"depth": 0}})").has_value());
        CHECK(!parseIdentityPolicy(R"({"python": {"depht": 2}})").has_value());
    }

    return finish();
}

// Block discovery behind the provider seam (docs/clean/block-discovery/; docs/REQUIREMENTS.md, R-BLK): every provider is total,
// deterministic and returns well-formed nesting; the language is detected from the path, filename and first line; folding is a policy over the outline, so the
// outline never depends on the view asked for; and the faults of the first line scanners are pinned one by one (each case written first and seen failing).
#include "sub0canvas/fold_budget.hpp"
#include "sub0platform/testing/check.hpp"
#include "sub0canvas/blocks.hpp"
#include "sub0canvas/doc_layers.hpp"
#include "sub0canvas/composed_source.hpp"
#include "sub0canvas/memory_source.hpp"
#include "sub0canvas/outline.hpp"
#include "outline_cases.hpp"

#include <cstdint>
#include <fstream>
#include <print>
#include <ranges>
#include <set>
#include <string>
#include <vector>

using namespace sub0canvas;
using namespace outline_cases;

namespace {

/// A file with its bodies folded and the named definitions open: what a worker that owns them reads.
std::string opened(std::string_view path, const std::string& text, const std::vector<std::string>& names)
{
    return renderFoldView(foldText(path, text, {FoldLevel::declarations, openNamed(path, text, names)}));
}

/// Counts what a view asks of its source.
class CountingSource final : public DocumentSource
{
public:
    explicit CountingSource(const DocumentSource& base) : base_(base) {}
    mutable std::size_t texts = 0, listings = 0;
    History history(const std::string& to, const Scope& scope, std::size_t limit) const override { return base_.history(to, scope, limit); }
    std::optional<std::vector<PathChange>> changes(const std::string& a, const std::string& b) const override { return base_.changes(a, b); }
    std::vector<FileText> read(const std::vector<FileRef>& refs) const override { texts += refs.size(); return base_.read(refs); }
    Listing list(const std::string& revision, const Scope& scope) const override { ++listings; return base_.list(revision, scope); }
    std::optional<std::string> resolve(const std::string& name) const override { return base_.resolve(name); }

private:
    const DocumentSource& base_;
};

}  // namespace

int main(int argc, char** argv)
{
    {   // ambiguous-candidates-addressable, inline-method-container-address
        const std::string source = "class Box {\npublic:\n    void add(int n) {\n        a(n);\n        b(n);\n        c(n);\n    }\n"
                                   "    void add(char c) {\n        d(c);\n        e(c);\n        f(c);\n    }\n};\n";
        const ReadRequest unnamed{"a.cpp", 0, 0, "Box::add"};
        const auto ambiguous = answerRead(unnamed, source);
        CHECK(ambiguous.contains("Box/add@3") && ambiguous.contains("Box/add@8"));
        const auto selected = answerRead({"a.cpp", 0, 0, "a.cpp#Box/add@8"}, source);
        CHECK(selected.contains("f(c)") && !selected.contains("a(n)"));
        const auto pathScoped = answerRead({"a.cpp", 0, 0, "b.cpp#Box/add@8"}, source);
        CHECK(!pathScoped.contains("f(c)"));
        const auto legacy = opened("a.cpp", source, {"Box::add"});
        CHECK(legacy.contains("a(n)") && legacy.contains("f(c)"));
    }
    {   // fold-address-roundtrips: an unnamed source range never aliases the file.
        const std::string text = "before();\n[](int value) {\n    first();\n    second();\n    third();\n};\nafter();\n";
        const MemorySource::Files texts{{"a.cpp", text}};
        const MemorySource source(texts);
        const std::vector<FileRef> files{{"worktree", "a.cpp"}};
        const auto view = foldView(source, files, {FoldLevel::declarations, {}}).front().view;
        CHECK(view.folds.size() == 1 && view.folds.front().target == "2-6");
        if (!view.folds.empty()) {
            const auto read = readAnswer({"a.cpp", 0, 0, "a.cpp#" + view.folds.front().target}, text);
            CHECK(read.from == 2 && read.to == 6);
        }
    }
    {   // one target tree: a region-qualified function opens from a section or a symbol read.
        const std::string text = "// #region core\nint compute() {\n    one();\n    two();\n    three();\n}\n// #endregion\n";
        const auto answer = readAnswer({"a.cpp", 0, 0, "core/compute"}, text);
        CHECK(opened("a.cpp", text, {"core/compute"}).contains("three();"));
        CHECK(answer.text.contains("three();"));
    }
    {   // A CMake package command is a view target with an exact, openable body span.
        const MemorySource::Files texts{{"deps.cmake", "CPMAddPackage(\n  NAME Fixture\n  GIT_TAG v1\n  DOWNLOAD_ONLY YES\n)\n"}};
        const MemorySource source(texts);
        const std::vector<FileRef> files{{"worktree", "deps.cmake"}};
        FoldSpec spec{FoldLevel::signatures, {}};
        const auto folded = foldView(source, files, spec).front().view;
        CHECK_EQ(folded.folds.size(), std::size_t{1});
        if (folded.folds.size() == 1) {
            const auto& entry = folded.folds.front();
            CHECK(entry.target == "CPMAddPackage(Fixture)" && entry.first == 2 && entry.last == 4);
        }
        spec.requests.push_back({"deps.cmake", "CPMAddPackage(Fixture)", FoldRequestKind::expand, {}});
        const auto opened = foldView(source, files, spec).front().view;
        CHECK(opened.folds.empty() && renderFoldView(opened).contains("GIT_TAG v1"));
    }
    {   // read-symbol-exact-span: the following line belongs to the next definition.
        const std::string cpp = "int f() {\n    return 1;\n}\nint next();\n";
        const auto answer = readAnswer({"a.cpp", 0, 0, "f"}, cpp);
        CHECK(answer.from == 1 && answer.to == 3);
        CHECK(!answer.text.contains("int next"));
        const std::string python = "@decorator\ndef f():\n    first()\n    second()\n    return 1\nvalue = 2\n";
        const auto decorated = readAnswer({"a.py", 0, 0, "f"}, python);
        CHECK(decorated.from == 1 && decorated.to == 5);
    }
    {   // more-always-changes-or-says, range-in-fold-keeps-signature
        const std::string text = "int f() {\n    first();\n    second();\n    third();\n    fourth();\n    return 1;\n}\n";
        const MemorySource::Files texts{{"a.cpp", text}};
        const MemorySource source(texts);
        const std::vector<FileRef> files{{"worktree", "a.cpp"}};
        const auto base = renderFoldView(foldView(source, files, {FoldLevel::names, {}}).front().view);
        const auto detailed = renderFoldView(foldView(source, files, {FoldLevel::names, {
            {"a.cpp", "f", FoldRequestKind::detail, {}}}}).front().view);
        CHECK(base != detailed);
        const auto atFull = foldView(source, files, {FoldLevel::full, {{"a.cpp", "f", FoldRequestKind::detail, {}}}});
        CHECK(renderFoldView(atFull.front().view).contains("already at full detail"));
        const auto range = renderFoldView(foldView(source, files, {FoldLevel::line, {
            {"a.cpp", "3-3", FoldRequestKind::expand, {}}}}).front().view);
        CHECK(range.contains("int f()") && range.contains("second();"));
    }
    {   // request-unknown-path-reported, request-stale-range-refused, since-you-looked-notice
        const MemorySource::Files texts{{"a.cpp", "int one;\nint two;\nint three;\n"}};
        const MemorySource source(texts, "current");
        const std::vector<FileRef> files{{"current", "a.cpp"}};
        const auto viewed = foldView(source, files, {FoldLevel::line, {
            {"a.cpp", "2-2", FoldRequestKind::expand, {}, "older"},
            {"missing", "", FoldRequestKind::expand, {}, "older"}}});
        CHECK(viewed.size() == 2);
        CHECK(renderFoldView(viewed.front().view).contains("changed since you looked"));
        CHECK(!renderFoldView(viewed.front().view).contains("int two;"));
        if (viewed.size() == 2) CHECK(renderFoldView(viewed.back().view).contains("not in the view"));
        const auto mapped = foldView(source, files, {FoldLevel::line, {
            {"a.cpp", "1-1", FoldRequestKind::expand, {}, "older", FoldMappedRange{"current", 2, 2}}}});
        CHECK(renderFoldView(mapped.front().view).contains("int two;"));
        CHECK(!renderFoldView(mapped.front().view).contains("stale range"));
    }
    {   // read-path-with-spaces
        const auto parsed = parseReadRequests("=== READ: nested dir/file name.py LINES 1-2 ===\n"
                                              "=== READ: \"nested dir/file name.py\" ===\n");
        CHECK(parsed.size() == 2);
        if (parsed.size() == 2) {
            CHECK(parsed[0].path == "nested dir/file name.py" && parsed[0].from == 1 && parsed[0].to == 2);
            CHECK(parsed[1].path == "nested dir/file name.py" && parsed[1].from == 0);
        }
    }
    {   // empty-file-row, crlf-every-preset, bom-first-line-recognised, non-utf8-noticed, long-line-omitted-whole
        const MemorySource::Files texts{{"empty", ""}, {"a.cpp", "\xEF\xBB\xBF" "int f() {\r\n    return 1;\r\n}\r\n"},
                                       {"long", std::string(1001, 'x') + "\n"}, {"invalid", "\xFF\n"}};
        const MemorySource source(texts);
        const auto viewed = foldView(source, {{"worktree", "empty"}, {"worktree", "long"}, {"worktree", "invalid"}}, {FoldLevel::full, {}});
        CHECK(renderFoldView(viewed[0].view).contains("(empty file)"));
        const auto wide = renderFoldView(viewed[1].view);
        CHECK(wide.contains("1-1; one line of 1001 bytes: READ LINES 1-1") && !wide.contains("xxxx"));
        CHECK(answerRead({"long", 1, 1, {}}, texts.at("long")).contains(std::string(1001, 'x')));   // asked for by line, it comes whole
        CHECK(renderFoldView(viewed[2].view).contains("UTF-8"));
        const auto& cpp = texts.at("a.cpp");
        CHECK(foldRegionsFor("a.cpp", cpp, true).size() == 1);
        CHECK(!renderFoldView(foldText("a.cpp", cpp, {FoldLevel::full, {}})).contains('\r'));
        CHECK(!opened("a.cpp", cpp, {}).contains('\r'));
        CHECK(!answerRead({"a.cpp", 1, 3, {}}, cpp).contains('\r'));
    }
    {   // The budget fitter consumes ranked incremental totals and stops when a candidate fits.
        std::size_t calls = 0;
        const auto unchanged = fitFoldBudget(3000, 3000, [&]() -> std::optional<std::size_t> {
            ++calls;
            return std::nullopt;
        });
        CHECK(unchanged.outcome == FoldBudgetOutcome::requested && calls == 0);
        const auto fitted = fitFoldBudget(2480, 3000, [&]() -> std::optional<std::size_t> { return 3000 - ++calls; });
        CHECK(fitted.outcome == FoldBudgetOutcome::reduced && fitted.bytes == 2480 && calls == 520);
        const auto floor = fitFoldBudget(0, 10, [staged = false]() mutable -> std::optional<std::size_t> {
            if (staged) return std::nullopt;
            staged = true;
            return 4;
        });
        CHECK(floor.outcome == FoldBudgetOutcome::minimum && floor.bytes == 4);
    }
    {   // A floor raises whole files until the view carries that much: a small project comes back whole, a budget is never passed, and the same inputs
        // give the same bytes.
        const std::string one = "def first():\n    a = 1\n    return a\n\ndef second():\n    b = 2\n    return b\n";
        const MemorySource::Files files{{"a.py", one}, {"b.py", one}};
        const MemorySource source(files);
        const std::vector<FileRef> refs{{"worktree", "a.py"}, {"worktree", "b.py"}};
        const auto size = [](const std::vector<FoldFileView>& views) {
            std::size_t bytes = 0;
            for (const auto& v : views) bytes += foldViewCost(v.view);
            return bytes;
        };
        const auto text = [](const std::vector<FoldFileView>& views) {
            std::string out;
            for (const auto& v : views) out += renderFoldView(v.view);
            return out;
        };
        FoldSpec spec{FoldLevel::line, {}};
        const auto folded = foldView(source, refs, spec);
        spec.floor = 100000;
        const auto whole = foldView(source, refs, spec);
        CHECK(size(whole) > size(folded) && text(whole).contains("return b") && text(whole) == text(foldView(source, refs, spec)));
        spec.workspaceBudget = size(whole) - 1;   // the floor cannot be met: nothing passes the budget, and something was still raised
        const auto held = foldView(source, refs, spec);
        CHECK(size(held) <= *spec.workspaceBudget && size(held) > size(folded));
        FoldSpec asked{FoldLevel::line, {{"b.py", "", FoldRequestKind::detail, FoldLevel::full}}};
        asked.floor = size(foldView(source, refs, asked)) + 1;   // what was asked for is kept, and the rest is raised around it
        CHECK(text(foldView(source, refs, asked)).contains("return b"));
        FoldSpec near{FoldLevel::line, {}};   // only room to raise one file: the one the caller ranks nearest, not the first listed
        near.floor = size(folded) + 1;
        const auto first = text(foldView(source, refs, near));
        near.nearest = {"b.py"};
        const auto ranked = foldView(source, refs, near);
        CHECK(text(ranked) != first && foldViewCost(ranked[1].view) > foldViewCost(folded[1].view) && foldViewCost(ranked[0].view) == foldViewCost(folded[0].view));
        {   // The maximum covers the whole project view: files fold first, then folders far from what was asked, never the one asked into.
            MemorySource::Files tree{{"c/three.py", one}, {"top.py", one}};
            for (int i = 0; i < 12; ++i) tree["package_" + std::to_string(i) + "/module_number_" + std::to_string(i) + ".py"] = one;
            const MemorySource many(tree);
            FoldSpec all{FoldLevel::full, {{"c/three.py", "", FoldRequestKind::detail, FoldLevel::full}}};
            const auto open = foldViewCost(foldProject(many, "worktree", "", all).view);
            all.workspaceBudget = open - 1;
            CHECK(foldViewCost(foldProject(many, "worktree", "", all).view) <= *all.workspaceBudget);
            all.workspaceBudget = open / 2;
            const auto half = foldProject(many, "worktree", "", all);
            const auto text = renderFoldView(half.view);
            CHECK(foldViewCost(half.view) <= *all.workspaceBudget && text.contains("c/three.py") && text.contains("package_3/") && !text.contains("module_number_3"));
            CHECK(half.over == 0);
            all.workspaceBudget = 8;   // nothing can meet this: the listing is left whole rather than lost
            const auto small = foldProject(many, "worktree", "", all);
            CHECK(small.over > 0 && small.over <= foldViewCost(small.view) - 8);
            CHECK(renderFoldView(foldProject(many, "worktree", "", all).view).contains("module_number_3"));
            const FoldSpec names{FoldLevel::line, {}, {}, 3, {}, false, 0, {}, 8};   // names alone: still said to be over
            CHECK(renderFoldView(foldProject(many, "worktree", "", names).view).contains("(workspace view budget 8 bytes"));
        }
        {   // A consumer's cost, not linear in bytes: over a sweep of budgets, with records over the view, no project view passes its maximum without saying so.
            MemorySource::Files tree{{"near/a.py", one}, {"near/b.py", one}};
            for (int i = 0; i < 6; ++i) tree["far_" + std::to_string(i) + "/m.py"] = one;
            const MemorySource many(tree);
            FoldSpec priced{FoldLevel::full, {{"near/a.py", "", FoldRequestKind::detail, FoldLevel::full}}};
            std::vector<FoldOverlayItem> items;
            for (int i = 0; i < 8; ++i)
                items.push_back({{"issues", i + 1, "warning", "A record long enough to weigh on the view", {}, {}, std::format("w{}", i)},
                                 {{{"worktree", "near/b.py"}, 2}}});
            priced.overlays = {{'I', items}};
            priced.textOptions.cost = [](std::string_view line) { return 3 + line.size() / 4 + line.size() * line.size() / 400; };
            const auto costOfView = [&](const FoldView& view) { return foldViewCost(view, priced.textOptions); };
            const auto unlimited = costOfView(foldProject(many, "worktree", "", priced).view);
            std::size_t fitted = 0, over = 0;
            for (std::size_t budget = 0; budget <= unlimited + 20; budget += 7) {
                priced.workspaceBudget = budget;
                const auto view = foldProject(many, "worktree", "", priced);
                const auto text = renderFoldView(view.view, priced.textOptions);
                if (costOfView(view.view) <= budget) ++fitted;
                else {
                    ++over;
                    CHECK(text.contains(std::format("(workspace view budget {} units", budget)));
                    CHECK(view.over == 0 || text.contains(std::format("{} over)", view.over)));
                }
                CHECK_EQ(text, renderFoldView(foldProject(many, "worktree", "", priced).view, priced.textOptions));
            }
            CHECK(fitted > 0 && over > 0);
            priced.workspaceBudget.reset();
            std::size_t lines = 0;   // the cost is applied to each rendered line, so it sums
            const auto whole = renderFoldView(foldProject(many, "worktree", "", priced).view);
            for (std::size_t from = 0, end = 0; (end = whole.find('\n', from)) != std::string::npos; from = end + 1)
                lines += priced.textOptions.cost(std::string_view(whole).substr(from, end + 1 - from));
            CHECK_EQ(lines, costOfView(foldProject(many, "worktree", "", priced).view));
        }
        {   // The library ranks from the focus: what it imports, then its folder, then steps through the tree; `nearest` overrides.
            const MemorySource::Files tree{{"a/b/c/focus.py", "from x.y import helper\n" + one}, {"a/b/c/sibling.py", one}, {"a/b/near.py", one},
                                           {"a/zfar.py", one}, {"x/y/helper.py", one}, {"w/v/u/other.py", one}};
            const MemorySource deep(tree);
            std::vector<FileRef> all;
            for (const auto& [path, text] : tree) all.push_back({"worktree", path});
            FoldSpec focus{FoldLevel::line, {{"a/b/c/focus.py", "", FoldRequestKind::detail, FoldLevel::full}}};
            const auto plain = foldView(deep, all, focus);
            const auto raisedBy = [&](std::size_t floor) {   // the files a floor changed
                focus.floor = floor;
                std::set<std::string> raised;
                const auto views = foldView(deep, all, focus);
                for (std::size_t i = 0; i < views.size(); ++i)
                    if (renderFoldView(views[i].view) != renderFoldView(plain[i].view)) raised.insert(views[i].file.path);
                return raised;
            };
            std::size_t size = 0;
            for (const auto& file : plain) size += foldViewCost(file.view);
            std::vector<std::string> order;
            for (std::size_t floor = size + 1; order.size() < 5 && floor < size + 2000; ++floor)
                for (const auto& path : raisedBy(floor))
                    if (!std::ranges::contains(order, path)) order.push_back(path);
            CHECK((order == std::vector<std::string>{"x/y/helper.py", "a/b/c/sibling.py", "a/b/near.py", "a/zfar.py", "w/v/u/other.py"}));
            focus.nearest = {"w/v/u/other.py"};
            CHECK(raisedBy(size + 1) == (std::set<std::string>{"w/v/u/other.py"}));
        }
        const auto project = foldProject(source, "worktree", "", FoldSpec{FoldLevel::line, {}});
        FoldSpec filled{FoldLevel::line, {}};
        filled.floor = 100000;
        const auto raised = foldProject(source, "worktree", "", filled);
        CHECK(foldViewCost(raised.view) > foldViewCost(project.view) && renderFoldView(raised.view).contains("return b"));
        {   // Raising to a floor asks many questions of the same files: each text is read once, whatever the number of files and levels.
            MemorySource::Files many;
            for (int i = 0; i < 12; ++i) many["m" + std::to_string(i) + ".py"] = one;
            const MemorySource memory(many);
            const CountingSource counted(memory);
            FoldSpec wide{FoldLevel::line, {}};
            wide.floor = 100000;
            CHECK(renderFoldView(foldProject(counted, "worktree", "", wide).view).contains("return b"));
            CHECK(counted.texts == many.size() && counted.listings == 1);
            std::vector<FileRef> all;
            for (const auto& [path, text] : many) all.push_back({"worktree", path});
            counted.texts = 0;
            const auto viewed = foldView(counted, all, wide);
            CHECK(counted.texts == many.size() && renderFoldView(viewed.back().view).contains("return b"));
        }
    }
    {   // Mounts side by side are one project to a fold, and pending edits over it are what an attempt sees.
        const MemorySource::Files code{{"src/a.py", "def a():\n    return 1\n"}, {"src/old.py", "x = 1\n"}, {"@plan/hidden.md", "shadowed\n"}};
        const MemorySource::Files plan{{"items.md", "# items\n"}};
        const MemorySource project(code), planned(plan, "p1");
        const auto composite = CompositeSource::make({{"", &project}, {"@plan/", &planned, "p1"}});
        CHECK(composite.has_value());
        if (composite) {
            const auto all = composite->list("worktree", {});
            CHECK(all.known && all.paths == (std::vector<std::string>{"@plan/items.md", "src/a.py", "src/old.py"}));
            const auto plans = composite->list("worktree", {"@plan"});
            const auto sources = composite->list("worktree", {"src"});
            CHECK(plans.paths == std::vector<std::string>{"@plan/items.md"} && sources.paths.size() == 2);
            const auto read = composite->read({{"worktree", "@plan/items.md"}, {"worktree", "src/a.py"}, {"worktree", "@plan/hidden.md"}, {"r9", "src/a.py"}});
            CHECK(read.size() == 4 && read[0].text == "# items\n" && read[1].presence == Presence::present && read[2].presence == Presence::absent &&
                  read[3].presence == Presence::unknown);

            const EditedSource attempt(*composite, "worktree", {{"src/new.py", "y = 2\n"}, {"src/old.py", std::nullopt}, {"src/a.py", "def a():\n    return 2\n"}});
            const auto pending = attempt.list("worktree", {"src"});
            CHECK(pending.paths == (std::vector<std::string>{"src/a.py", "src/new.py"}));
            const auto edited = attempt.read({{"worktree", "src/a.py"}, {"worktree", "src/old.py"}, {"worktree", "@plan/items.md"}});
            CHECK(edited.size() == 3 && edited[0].text.contains("return 2") && edited[1].presence == Presence::absent && edited[2].text == "# items\n");
            const FoldSpec open{FoldLevel::full, {{"src/a.py", "", FoldRequestKind::detail, FoldLevel::full}}};
            const auto view = renderFoldView(foldProject(attempt, "worktree", "", open).view);
            CHECK(view.contains("@plan/items.md") && view.contains("return 2") && view.contains("src/new.py") && !view.contains("old.py"));
        }
        // A mount that cannot list its tree leaves the whole unknown, never a smaller project.
        const auto stale = CompositeSource::make({{"", &project}, {"@plan/", &planned, "gone"}});
        CHECK(stale && !stale->list("worktree", {}).known);
        const auto refused = [](std::vector<CompositeSource::Mount> mounts) { return !CompositeSource::make(std::move(mounts)); };
        CHECK(refused({{"plan", &planned}}));
        CHECK(refused({{"", &project}, {"", &planned}}));
        CHECK(refused({{"", nullptr}}));
    }
    {   // One workspace allowance. Reclaim background and then the oldest demand before the newest.
        const auto body = [](std::string_view word) {
            std::string text;
            for (int i = 0; i < 20; ++i) text += std::string(word) + " payload that takes room\n";
            return text;
        };
        const MemorySource::Files files{{"a.txt", body("older")}, {"b.txt", body("newest")}, {"c.txt", body("background")}};
        const MemorySource source(files);
        const std::vector<FileRef> refs{{"worktree", "a.txt"}, {"worktree", "b.txt"}, {"worktree", "c.txt"}};
        FoldSpec spec{FoldLevel::full, {{"a.txt", "5-8", FoldRequestKind::revealRange, {}},
                                       {"b.txt", "5-8", FoldRequestKind::revealRange, {}}}};
        spec.textOptions.format = FoldTextFormat::ranges;
        spec.workspaceBudget = 240;
        spec.includeStructure = true;
        FoldBudgetAudit audit;
        const auto views = foldView(source, refs, spec, &audit);
        CHECK_EQ(views.size(), refs.size());
        if (views.size() == refs.size()) {
            const auto showing = [](const FoldFileView& file, int first, int last) {
                return std::ranges::count_if(file.view.rows, [&](const auto& row) {
                    return row.kind == FoldRowKind::source && row.number >= first && row.number <= last;
                });
            };
            CHECK_EQ(showing(views[0], 5, 8), 0);
            CHECK_EQ(showing(views[1], 5, 8), 4);
            CHECK_EQ(showing(views[2], 1, 20), 0);
            const auto& newest = views[1].structure->levelResult;
            const auto& background = views[2].structure->levelResult;
            CHECK(newest && newest->requested == FoldLevel::full && !newest->effective && newest->outcome == FoldLevelOutcome::budgetReduced);
            CHECK(background && background->requested == FoldLevel::full && background->effective == FoldLevel::line &&
                  background->outcome == FoldLevelOutcome::budgetReduced);
        }
        CHECK(audit.rowsExamined == 60 && audit.finalBytes <= *spec.workspaceBudget && !audit.usedMinimum);
        CHECK(!audit.reductions.empty() && audit.reductions.front().requestOrder == 0);
        auto remaining = audit.requestedBytes;
        for (const auto& decision : audit.reductions) {
            CHECK(decision.requestOrder < 2);
            remaining = remaining - decision.bytesBefore + decision.bytesAfter;
        }
        CHECK_EQ(remaining, audit.finalBytes);
    }
    {   // overlay-unplaced-multi-file, target cost and the whole-file expansion budget
        const std::string text = "int f() {\n    first();\n    second();\n    third();\n    return 1;\n}\n";
        const MemorySource::Files texts{{"a.cpp", text}, {"b.cpp", "int b;\n"}};
        const MemorySource source(texts);
        const FileRef first{"worktree", "a.cpp"}, second{"worktree", "b.cpp"}, absent{"worktree", "outside.cpp"};
        const auto cost = foldTargetCost(first, text, "a.cpp#f", FoldLevel::full);
        CHECK(cost && *cost == readAnswer({"a.cpp", 1, 6, {}}, text).text.size() - std::string("=== a.cpp lines 1-6 ===\n").size());
        CHECK(!foldTargetCost(first, text, "missing", FoldLevel::line));
        FoldSpec spec{FoldLevel::line, {{"a.cpp", "", FoldRequestKind::expand, {}}}};
        spec.budget = 4;
        spec.overlays = {{'I', {{{"issues", 1, "warning", "Outside the view", {}, {}, "w1"}, {{absent, 2}}}}}};
        const auto files = foldView(source, {first, second}, spec);
        CHECK(files.size() == 3);
        CHECK(renderFoldView(files[0].view).contains("view budget") && !renderFoldView(files[0].view).contains("outside.cpp"));
        if (files.size() == 3) {
            CHECK(files[2].view.rows.size() == 2);
            CHECK(files[2].view.rows.back().annotation && files[2].view.rows.back().annotation->address == "I1");
            CHECK(renderFoldView(files[2].view).contains("outside.cpp"));
        }
    }
    {   // The maximum holds with records over the view: their rows are paid from it, and give way to counts.
        std::string text;
        for (int f = 0; f < 6; ++f) text += std::format("int f{}() {{\n    step();\n    step();\n    return {};\n}}\n", f, f);
        const MemorySource::Files texts{{"a.cpp", text}, {"b.cpp", text}};
        const MemorySource source(texts);
        const std::vector<FileRef> files{{"worktree", "a.cpp"}, {"worktree", "b.cpp"}};
        FoldSpec spec{FoldLevel::full, {}};
        std::vector<FoldOverlayItem> items;
        for (int i = 0; i < 12; ++i)
            items.push_back({{"issues", i + 1, "warning", "A record long enough to weigh on the view", {}, {}, std::format("w{}", i)}, {{files[0], 2 + i}}});
        spec.overlays = {{'I', items}};
        const auto used = [&](const std::vector<FoldFileView>& views) {
            std::size_t bytes = 0;
            for (auto file : views) {
                std::erase_if(file.view.rows, [](const FoldRow& row) { return row.kind == FoldRowKind::notice && row.text.starts_with("(workspace view budget"); });
                bytes += foldViewCost(file.view);
            }
            return bytes;
        };
        spec.workspaceBudget = 0;
        const std::size_t least = used(foldView(source, files, spec));
        const std::size_t all = used(foldView(source, files, {FoldLevel::full, {}, spec.overlays}));
        CHECK(least < all);
        for (std::size_t budget = least; budget <= all + 40; budget += 37) {
            spec.workspaceBudget = budget;
            const auto views = foldView(source, files, spec);
            CHECK(used(views) <= budget);
            CHECK_EQ(renderFoldView(views[0].view), renderFoldView(foldView(source, files, spec)[0].view));
        }
        spec.workspaceBudget = all;
        CHECK(renderFoldView(foldView(source, files, spec)[0].view).contains("I1 warning"));
        // A floor raises by content alone: records of one file do not make another look too dear to open.
        spec.level = FoldLevel::line;
        spec.floor = all;
        CHECK(renderFoldView(foldView(source, files, spec)[1].view).contains("return 5;"));
    }
    {   // A refused full-file request keeps its outcome and reports the grade the final budget pass left (folding/09, review of 2026-12-06).
        const MemorySource::Files texts{{"a.py", "def f():\n    first = 1\n    return first\n"}};
        const MemorySource source(texts);
        for (const bool shared : {false, true}) {
            FoldSpec spec{FoldLevel::signatures, {{"a.py", "f", FoldRequestKind::expand, {}}, {"a.py", "", FoldRequestKind::expand, {}}}};
            spec.budget = 1;
            if (shared) spec.workspaceBudget = 1;   // the file refuses the request; a workspace pass over it must keep that
            spec.includeStructure = true;
            const auto file = foldView(source, {{"worktree", "a.py"}}, spec).front();
            CHECK(file.structure && file.structure->level == FoldLevel::line);
            const auto result = file.structure ? file.structure->levelResult : std::nullopt;
            CHECK(result && result->requested == FoldLevel::full && result->outcome == FoldLevelOutcome::budgetRefused &&
                  result->effective == FoldLevel::line);
        }
    }
    {   // F3: one pinned source view, five levels, and scoped expand/detail requests.
        const std::string text = "int before;\n// #region core\nint compute() {\n"
                                 "    int value = 1;\n    value += 2;\n    return value;\n}\n// #endregion\nint after;\n";
        const MemorySource::Files texts{{"a.cpp", text}, {"b.cpp", text}};
        const MemorySource source(texts, "pin-a");
        const std::vector<FileRef> files{{"pin-a", "a.cpp"}, {"pin-a", "b.cpp"}, {"pin-a", "missing"}};
        std::vector<int> oldLines;
        for (const auto level : {FoldLevel::line, FoldLevel::names, FoldLevel::signatures, FoldLevel::declarations, FoldLevel::full}) {
            const auto viewed = foldView(source, files, {level, {}});
            CHECK_EQ(viewed.size(), files.size());
            CHECK(viewed[0].presence == Presence::present && viewed[2].presence == Presence::absent);
            const auto& current = viewed[0].view;
            std::vector<int> lines;
            for (const auto& row : current.rows)
                if (row.kind == FoldRowKind::source) lines.push_back(row.number);
            CHECK(std::ranges::includes(lines, oldLines));
            oldLines = std::move(lines);
            CHECK_EQ(foldViewCost(current), renderFoldView(current).size());
            const auto fileCost = foldTargetCost(files[0], text, files[0].path, level);
            CHECK(fileCost && *fileCost == foldViewCost(current));
            for (const auto& fold : current.folds) {
                CHECK(fold.path == "a.cpp" && fold.revision == "pin-a" && fold.last - fold.first >= 2);
                if (fold.label == "compute") CHECK_EQ(fold.target, std::string("core/compute"));
            }
        }
        const auto detailed = foldView(source, files, {FoldLevel::line, {{"a.cpp", "", FoldRequestKind::detail, {}}}});
        CHECK(!detailed[0].view.folds.empty());
        CHECK(std::ranges::none_of(detailed[0].view.folds, [](const FoldRecord& fold) { return fold.target == "a.cpp"; }));
        const auto opened = foldView(source, files, {FoldLevel::line, {{"a.cpp", "core/compute", FoldRequestKind::expand, {}}}});
        CHECK(renderFoldView(opened[0].view).contains("return value;"));
        CHECK(!renderFoldView(opened[1].view).contains("return value;"));
        const auto ranged = foldView(source, files, {FoldLevel::line, {{"a.cpp", "4-6", FoldRequestKind::expand, {}}}});
        CHECK(renderFoldView(ranged[0].view).contains("   4|     int value = 1;"));
        CHECK(!renderFoldView(ranged[1].view).contains("int value = 1;"));
        const auto overlapping = foldView(source, files, {FoldLevel::line, {
            {"a.cpp", "5-6", FoldRequestKind::expand, {}}, {"a.cpp", "4-5", FoldRequestKind::expand, {}}}});
        CHECK_EQ(renderFoldView(overlapping[0].view), renderFoldView(ranged[0].view));
    }
    {   // R-FOLD-25, R-FOLD-26: placement and layer order are relative to the displayed pin.
        const MemorySource::Files texts{{"a.cpp", "int header;\nint f() {\n  int x = 0;\n  x++;\n  return x;\n}\n"}};
        const MemorySource source(texts, "r2");
        const FileRef file{"r2", "a.cpp"};
        const FileRef old{"r1", "a.cpp"};
        const auto issue = [](int number, std::string kind, std::string title) {
            return LayerItem{"issues", number, std::move(kind), std::move(title), {}, {}, std::to_string(number)};
        };
        FoldSpec spec;
        spec.level = FoldLevel::declarations;
        spec.overlays = {
            {'I', {{issue(2, "warning", "Warning"), {{file, 1, 8}, {file, 4, 3}, {file, 5, 3}}},
                   {issue(1, "error", "Error\ncontinued"), {{file, 1, 10}}}}},
            {'R', {{{"review", 1, "note", "Check this", {}, {}, "r1"}, {{file, 1, 2, 0, FoldPlacement::moved, old, 4}}},
                   {{"review", 2, "note", "Unplaced", {}, {}, "r2"}, {{old, 2}}}}},
        };
        const auto folded = foldView(source, {file}, spec).front().view;
        CHECK_EQ(folded.folds.size(), std::size_t{1});
        if (!folded.folds.empty()) {
            const auto& counts = folded.folds[0].overlayCounts;
            CHECK_EQ(counts.size(), std::size_t{1});
            if (!counts.empty()) {
                CHECK_EQ(counts[0].total, std::size_t{1});
                CHECK(counts[0].addresses == std::vector<std::string>{"I2"});
            }
        }
        const auto rendered = renderFoldView(folded);
        const auto error = rendered.find("      ! I1 error 1:10 Error continued");
        const auto warning = rendered.find("      ! I2 warning 1:8 Warning");
        const auto moved = rendered.find("      ? R1 note 1:2 (r1 line 4) Check this");
        CHECK(error != rendered.npos && error < warning && warning < moved);
        CHECK(rendered.contains("issues: I2"));
        CHECK(rendered.contains("      ~ R2 a.cpp r1 line 2"));
        CHECK_EQ(foldViewCost(folded), rendered.size());

        spec.level = FoldLevel::full;
        spec.overlaysPerLine = 2;
        const auto opened = renderFoldView(foldView(source, {file}, spec).front().view);
        CHECK(opened.contains("      ! +1 more"));
        CHECK(opened.contains("   4|   x++;\n      ! I2 again"));
        CHECK(opened.contains("   5|   return x;\n      ! I2 again"));
        CHECK(!opened.contains("      ? R1"));
        CHECK(!opened.contains("      ! R2"));
    }
    {   // names-lists-qualified-members-not-includes: a namespace is listed through its members, and an include is not a named thing.
        const std::string text = "// License\n#include <array>\nnamespace sub0canvas {\nnamespace {\nint helper() { return 1; }\n}\n"
                                 "int lineStartsOf(int a)\n{\n    return a;\n}\nint offsetOf(int b)\n{\n    return b;\n}\n}\n";
        const MemorySource::Files texts{{"src/anchor.cpp", text}};
        const MemorySource source(texts, "revision-a");
        const auto view = foldView(source, {{"revision-a", "src/anchor.cpp"}}, {FoldLevel::names, {}}).front().view;
        const auto label = view.folds.empty() ? std::string{} : view.folds.front().label;
        CHECK(label.find("sub0canvas::lineStartsOf") != std::string::npos && label.find("sub0canvas::offsetOf") != std::string::npos);
        CHECK(label.find("#includes") == std::string::npos && label.find(": sub0canvas,") == std::string::npos);
    }
    {   // R-FOLD-13, R-FOLD-17, R-FOLD-27: the planner keeps source and fold rows distinct.
        const std::string text = "int preface;\n// #region core\nint inner() {}\n// #endregion\nint after;\n";
        const MemorySource::Files texts{{"src/main.cpp", text}};
        const MemorySource source(texts, "revision-a");
        const auto view = foldView(source, {{"revision-a", "src/main.cpp"}}, {FoldLevel::signatures, {}}).front().view;
        CHECK_EQ(view.folds.size(), static_cast<std::size_t>(1));
        if (!view.folds.empty()) {
            const auto& fold = view.folds.front();
            CHECK(fold.path == "src/main.cpp" && fold.revision == "revision-a" && fold.target == "core");
            CHECK(fold.first == 2 && fold.last == 4 && fold.level == FoldLevel::names);
        }
        CHECK_EQ(view.rows.size(), static_cast<std::size_t>(3));
        if (view.rows.size() == 3) {
            CHECK(view.rows[0].kind == FoldRowKind::source && view.rows[0].number == 1);
            CHECK(view.rows[1].kind == FoldRowKind::fold && view.rows[1].number == 0);
            CHECK(view.rows[2].kind == FoldRowKind::source && view.rows[2].number == 5);
        }
        CHECK_EQ(renderFoldView(view), std::string("   1| int preface;\n"
                 "      ... (3 lines folded: 2-4; region core: inner)\n"
                 "   5| int after;\n"));
    }
    {   // The seam changes nothing today: foldRegions over the providers equals the regions of the outline for the path, whatever the view (R-BLK-11, R-BLK-12).
        for (const auto& [path, text] : samples()) {
            for (const bool all : {false, true}) {
                const auto a = foldRegionsOf(defaultLanguages().outline(path, text), all), b = foldRegionsFor(path, text, all);
                CHECK_EQ(a.size(), b.size());
                for (const auto& [x, y] : std::views::zip(a, b))
                    CHECK(x.first == y.first && x.bodyFrom == y.bodyFrom && x.bodyTo == y.bodyTo && x.name == y.name);
            }
            const Outline once = defaultLanguages().outline(path, text), twice = defaultLanguages().outline(path, text);
            CHECK(once.nodes.size() == twice.nodes.size() && once.provider == twice.provider);
        }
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
        CHECK(onDecorator != nullptr && onDecorator->name == "P.term");   // a line of the decorator belongs to the block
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
        CHECK(one("a.js", "export default { close() {} };", "close"));            // a method of an object literal
        CHECK(one("a.js", "export default { onClose: () => {} };", "onClose"));   // a property bound to an arrow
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
        // A constructor with a member initialiser list is a block named by its declarator, never after an initialiser, on one line or several
        // (docs/DECISIONS.md section 12).
        CHECK_EQ(namesOf("a.cpp", "Parser::Parser()\n    : n_(0)\n{}\n"), std::vector<std::string>{"Parser"});
        CHECK_EQ(namesOf("a.cpp", "    Parser(const std::string& s, bool d) : s_(s), d_{d} {}\n"), std::vector<std::string>{"Parser"});
        CHECK_EQ(namesOf("a.cpp", "    Handle(Handle&& o) noexcept : h_(o.release()) {}\n"), std::vector<std::string>{"Handle"});
        CHECK(one("a.cpp", "auto name() const -> std::string {}", "name"));

        // The list of definitions (`all`) has them; the editor's folds do not: there is nothing to hide.
        const std::string js = "export function none() {}\nexport function pack() { return ''; }\n";
        const auto all = foldRegionsFor("m.js", js, true);
        CHECK_EQ(all.size(), static_cast<std::size_t>(2));
        if (all.size() == 2) CHECK(all[0].name == "none" && all[0].first == 1 && all[0].bodyFrom == 1 && all[0].bodyTo == 1 && all[1].first == 2);
        CHECK(foldRegionsFor("m.js", js).empty());
        CHECK(foldRegionsFor("m.cpp", "void f()\n{}\n").empty());
    }
    {   // a marker region is a target: opened by its name, its functions by theirs, and the lines a failure names open their function whole
        const std::string page = "const top = 1;\n"                                   // 1
                                 "// #region app.core\n"                                // 2
                                 "function startLoop() {\n  tick();\n  tock();\n  tuck();\n}\n"   // 3-7
                                 "// #endregion\n"                                      // 8
                                 "// #region app.games.racer\n"                         // 9
                                 "function drive() {\n  go();\n  on();\n  gone();\n}\n"   // 10-14
                                 "// #endregion\n";
        const std::string racer = opened("a.js", page, {"app.games.racer"});
        CHECK(racer.find("  11|   go();") != std::string::npos && racer.find("tick();") == std::string::npos);
        CHECK(opened("a.js", page, {"startLoop"}).find("tock();") != std::string::npos);
        const std::vector<int> method{4};
        const std::string js = "class A {\n  go() {\n    one();\n    two();\n    three();\n  }\n}\n";
        CHECK(renderFoldView(foldText("m.js", js, {FoldLevel::declarations, openAtLines("m.js", js, method)})).find("three();") != std::string::npos);
        const std::vector<int> failure{12, 99};
        const auto at = renderFoldView(foldText("a.js", page, {FoldLevel::declarations, openAtLines("a.js", page, failure)}));
        CHECK(at.find("go();") != std::string::npos && at.find("gone();") != std::string::npos && at.find("tick();") == std::string::npos);
    }
    {
        const std::string two = "// #region a\r\nfunction go() {\r\n  one();\r\n  two();\r\n  three();\r\n}\r\n// #endregion\r\n// #region b\r\nfunction go() {\r\n  4();\r\n  5();\r\n  6();\r\n}\r\n// #endregion\r\n// #region e\r\n// #endregion\r\n";
        ReadRequest ask;
        ask.path = "a.js";
        ask.symbol = "b";
        CHECK(answerRead(ask, two).find("6();") != std::string::npos);
        ask.symbol = "b/go";
        const auto read = answerRead(ask, two);
        CHECK(read.find("6();") != std::string::npos && read.find("three();") == std::string::npos);
        ask.symbol = "go";
        CHECK(answerRead(ask, two).find("go' names more than one: a/go, b/go") != std::string::npos);
    }
    {   // section-view-opens-every-match: a consumer opens a worker's own function by name; two classes (or two overloads) may share it
        const std::string py = "class A:\n    def run(self):\n        one()\n        two()\n        three()\n\nclass B:\n    def run(self):\n        four()\n        five()\n        six()\n";
        const std::string openPy = opened("m.py", py, {"run"});
        CHECK(openPy.find("one()") != std::string::npos && openPy.find("six()") != std::string::npos);
        CHECK(openPy.find("names more than one") == std::string::npos);
        const std::string cpp = "void put(int v)\n{\n    one(v);\n    two(v);\n    three(v);\n}\nvoid put(char c)\n{\n    four(c);\n    five(c);\n    six(c);\n}\n";
        const std::string openCpp = opened("m.cpp", cpp, {"put"});
        CHECK(openCpp.find("one(v);") != std::string::npos && openCpp.find("six(c);") != std::string::npos);
    }
    {   // memory-source-reads-and-lists: texts in hand behind the source seam; one revision, so history lists it and changes are unknown
        const MemorySource::Files files{{"src/b.py", "x = 1\n"}, {"src/a.js", "let a;\n"}, {"notes.md", "n\n"}};
        const MemorySource source(files);
        const auto id = source.resolve("worktree");
        CHECK(id && !source.resolve("HEAD"));
        const Listing all = source.list("worktree", {}), under = source.list("worktree", {"src"});
        CHECK(all.known && all.paths == (std::vector<std::string>{"notes.md", "src/a.js", "src/b.py"}));
        CHECK(under.paths == (std::vector<std::string>{"src/a.js", "src/b.py"}));
        CHECK(!source.list("other", {}).known);
        const auto read = source.read({{"worktree", "src/a.js"}, {"worktree", "gone"}, {"other", "src/a.js"}});
        CHECK(read.size() == 3 && read[0].presence == Presence::present && read[0].text == "let a;\n");
        CHECK(read.size() == 3 && read[1].presence == Presence::absent && read[2].presence == Presence::unknown);
        const History h = source.history("worktree", {"src"}, 0);
        CHECK(h.commits.size() == 1 && h.commits[0].changes.size() == 2 && !h.cut);
        CHECK(!source.changes("worktree", "worktree"));
    }
    {   // R-BLK-17: names are well formed in every language, and an address splits them into scopes (FOLDING.md 14.4).
        struct Case { const char* path; std::string text; std::vector<std::string> rows; };
        const std::vector<Case> cases = {
            {"a.py",
             "class C:\n    def __init__(self):\n        pass\n    def __eq__(self, o):\n        pass\n    async def fetch(self):\n        pass\n"
             "    @property\n    def x(self):\n        return 1\n    @x.setter\n    def x(self, v):\n        pass\n"
             "class Outer:\n    class Inner:\n        def m(self):\n            pass\n"
             "def outer():\n    def inner():\n        def deep():\n            pass\n"
             "def f():\n    class L:\n        def m(self):\n            pass\n",
             {"C.__init__ (C/__init__)", "C.__eq__ (C/__eq__)", "C.fetch (C/fetch)", "C.x (C/x@9)", "C.x (C/x@12)", "Outer.Inner.m (Outer/Inner/m)",
              "outer.inner (outer/inner)", "outer.inner.deep (outer/inner/deep)", "f.L.m (f/L/m)"}},
            {"a.cpp",
             "class X {\n  X() {}\n  X(int) {}\n  ~X() {}\n  void operator () () {}\n  X& operator<<(int) {}\n  operator bool() const {}\n"
             "  operator const char *() const {}\n};\n"
             "void* operator new(size_t) {}\nvoid* operator new [] (size_t) {}\nstruct A {\n  A operator/(A) {}\n public:\n  friend void swap(A&, A&) {}\n};\n"
             "template <class T> struct Box { void get() {} };\ntemplate <> struct Box<int> { void get() {} };\n"
             "template <> void f<int>() {}\n"
             "namespace ns {\nvoid A::B::f() {}\nvoid ::g() {}\nauto cb = [] {};\nenum class Color {\n  red,\n};\n}\n"
             "namespace { void h() {} }\nextern \"C\" { void c() {} }\n"
             "TEST(Suite, Name) {}\nTEST(Suite, Other) {}\n",
             {"X::X (X/X@2)", "X::~X (X/~X)", "X::operator() (X/operator())", "X::operator<< (X/operator<<)", "X::operator bool (X/operator bool)",
              "X::operator const char* (X/operator const char*)", "operator new (operator new)", "operator new[] (operator new[])",
              "A::operator/ (A/operator/)", "A::public (A/public)", "A::swap (A/swap)", "Box::get (Box/get@17)", "Box::get (Box/get@18)",
              "f (f)", "ns::A::B::f (ns/A/B/f)", "g (ns/g)", "ns::cb (ns/cb)", "ns::Color (ns/Color)", "h (h)", "c (c)",
              "TEST(Suite,Name) (TEST(Suite,Name))", "TEST(Suite,Other) (TEST(Suite,Other))"}},
            {"a.c", "struct S {\n  int a;\n};\nvoid reg(void (*cb)(int)) {}\n", {"S (S)", "reg (reg)"}},
            {"CMakeLists.txt",
             "function(my_func)\nendfunction()\nmacro(My_Macro)\nendmacro()\nadd_library(core\n  a.cpp\n  b.cpp\n)\n"
             "add_test(NAME unit\n  COMMAND core\n  WORKING_DIRECTORY x\n)\nCPMAddPackage(\n  NAME fmt\n  GIT_TAG 1\n)\n",
             {"my_func (my_func)", "My_Macro (My_Macro)", "add_library(core) (add_library(core))", "add_test(unit) (add_test(unit))",
              "CPMAddPackage(fmt) (CPMAddPackage(fmt))"}},
            {"a.js", "class A {\n  m() {\n  }\n}\ntest(\"adds 1.5\", () => {\n});\n",
             {"A.m (A/m)", "test(adds 1.5) (test(adds 1.5))"}},
            {"a.ts", "namespace N {\n  class C {\n    m() {\n    }\n  }\n}\n", {"N.C.m (N/C/m)"}},
            {"a.go", "func (p *Parser) Term() {\n}\n", {"Parser.Term (Parser/Term)"}},
            {"a.rs", "mod m {\n    impl S {\n        fn f() {\n        }\n    }\n}\n", {"m::S (m/S)", "m::S::f (m/S/f)"}},
            {"a.java", "class A {\n  class B {\n    void f() {\n    }\n  }\n}\n", {"A.B.f (A/B/f)"}},
            {"a.cs", "namespace N.M {\n  class C {\n    ~C() {\n    }\n    public static C operator /(C a, C b) {\n      return a;\n    }\n  }\n}\n",
             {"N.M.C.~C (N/M/C/~C)", "N.M.C.operator/ (N/M/C/operator/)"}},
            {"a.kt", "object O {\n    fun String.ext() {\n    }\n}\n", {"O.String.ext (O/String/ext)"}},
            {"a.swift", "extension C {\n    func f() {\n    }\n}\n", {"C.f (C/f)"}},
            {"a.m", "@implementation Foo\n- (void)bar:(int)a baz:(int)b {\n}\n@end\n", {"Foo.bar:baz: (Foo/bar:baz:)"}},
        };
        for (const auto& c : cases) {
            const MemorySource::Files texts{{c.path, c.text}};
            const MemorySource source(texts);
            FoldSpec spec;
            spec.includeStructure = true;
            const auto view = foldView(source, {{"worktree", c.path}}, spec).front();
            std::vector<std::string> names, rows;
            const auto walk = [&](const auto& self, const std::vector<OutlineNode>& nodes) -> void {
                for (const auto& n : nodes) {
                    names.push_back(n.qualifiedName);
                    self(self, n.children);
                }
            };
            walk(walk, defaultLanguages().outline(c.path, c.text, OutlineDetail::foldTargets).nodes);
            CHECK(view.structure && view.structure->scopes.size() == names.size());
            if (!view.structure || view.structure->scopes.size() != names.size()) continue;
            for (std::size_t i = 0; i < names.size(); ++i) rows.push_back(names[i] + " (" + view.structure->scopes[i].target + ")");
            for (const auto& want : c.rows)
                if (!std::ranges::contains(rows, want)) {
                    std::println("{}: no row `{}` among:", c.path, want);
                    for (const auto& row : rows) std::println("    {}", row);
                    CHECK(false);
                    break;
                }
        }
        // A name opens its block however its scopes are written.
        const std::string py = "class C:\n    def m(self):\n        a = 1\n        return a\n";
        for (const char* name : {"C/m", "C.m", "a.py#C/m", "m"}) CHECK(foldTargetCost({"worktree", "a.py"}, py, name, FoldLevel::full).has_value());
    }
    // CMake's control blocks are view targets: each folds whole at context detail, opens no scope, and is never an identity block.
    {
        const std::string cmake = "set(A 1)\nif(MSVC)\n  foreach(x a b)\n    CPMAddPackage(\n      NAME dep\n      GIT_TAG v1)\n  endforeach()\nendif()\n"
                                  "if(MSVC)\n  set(B 1)\n  set(C 1)\nendif()\n";
        const auto scopes = foldScopes(defaultLanguages().outline("a.cmake", cmake, OutlineDetail::foldTargets), cmake);
        std::vector<std::string> targets;
        for (const auto& scope : scopes) targets.push_back(scope.target);
        CHECK(targets == (std::vector<std::string>{"if(MSVC)@2", "foreach(x a b)", "CPMAddPackage(dep)", "if(MSVC)@9"}));
        CHECK(defaultLanguages().outline("a.cmake", cmake).nodes.empty());
        const MemorySource::Files texts{{"a.cmake", cmake}};
        const MemorySource source(texts);
        FoldSpec spec;
        spec.level = FoldLevel::signatures;
        const std::vector<FileRef> files{{"worktree", "a.cmake"}};
        const auto shown = renderFoldView(foldView(source, files, spec)[0].view);
        CHECK(shown.contains("control") == false);
        CHECK(shown.contains("2-8; if(MSVC): CPMAddPackage(dep))"));
        CHECK(shown.contains("9-12; if(MSVC))"));
    }
    // A block reference (FOLDING.md 14.5): the text the viewer's tests expect too, and a target that names one block.
    {
        CHECK(argc > 1);
        std::ifstream in(std::string(argc > 1 ? argv[1] : "") + "/block-reference/vectors.tsv", std::ios::binary);
        int vectors = 0;
        for (std::string line; std::getline(in, line); ++vectors) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::vector<std::string> cell(1);
            for (const char c : line) {
                if (c == '\t') cell.emplace_back();
                else cell.back() += c;
            }
            CHECK(cell.size() == 6);
            if (cell.size() == 6) CHECK(blockReference(cell[0], cell[1], std::stoi(cell[2]), std::stoi(cell[3]), cell[4]) == cell[5]);
        }
        CHECK(vectors > 0);

        const auto scopesOf = [](std::string_view path, const std::string& text) {
            return foldScopes(defaultLanguages().outline(path, text, OutlineDetail::foldTargets), text);
        };
        // A key inside a key of the same name is addressed through its parent.
        const std::string json = "{\n  \"data\": {\n    \"data\": {\n      \"x\": 1\n    }\n  }\n}\n";
        const auto nested = scopesOf("x.json", json);
        CHECK(blockTarget(nested, "data", 3, 5) == "data/data");
        CHECK(foldTargetCost({"worktree", "x.json"}, json, blockTarget(nested, "data", 3, 5), FoldLevel::full).has_value());
        CHECK(blockTarget(nested, "absent", 3, 5) == "3-5");
        // An `@` a name holds is part of it, not a line number the resolver added.
        const std::string keys = "{\n  \"v@2\": {\n    \"a\": 1\n  }\n}\n";
        CHECK(!foldTargetCost({"worktree", "k.json"}, keys, "v", FoldLevel::full).has_value());
        CHECK(foldTargetCost({"worktree", "k.json"}, keys, "v@2", FoldLevel::full).has_value());
        // A heading quoted or listed is text of its section, however deep: it opens none and ends none.
        const std::string prose = "Title\n=====\n\n> # Quoted\n> x\n\n- item\n\n  ## Listed\n\n  y\n\n## Real\n\nz\n";
        const auto sections = scopesOf("a.md", prose);
        CHECK_EQ(sections.size(), std::size_t{2});
        if (sections.size() == 2) CHECK(sections[0].name == "Title" && sections[0].last == 15 && sections[1].name == "Real" && sections[1].first == 13);
    }

    {   // project folds (FOLDING.md 11.2 to 11.6): tree order, runs, per-region levels, per-file numbers, cost, determinism.
        struct CountingSource final : DocumentSource
        {
            explicit CountingSource(const MemorySource& inner) : inner(inner) {}
            const MemorySource& inner;
            mutable std::vector<std::string> reads;
            History history(const std::string& to, const Scope& scope, std::size_t limit) const override { return inner.history(to, scope, limit); }
            std::optional<std::vector<PathChange>> changes(const std::string& a, const std::string& b) const override { return inner.changes(a, b); }
            std::vector<FileText> read(const std::vector<FileRef>& refs) const override
            {
                for (const auto& ref : refs) reads.push_back(ref.path);
                return inner.read(refs);
            }
            Listing list(const std::string& revision, const Scope& scope) const override { return inner.list(revision, scope); }
            std::optional<std::string> resolve(const std::string& name) const override { return inner.resolve(name); }
        };
        const auto body = [](const std::string& name) {
            return "int " + name + "(int a)\n{\n    one();\n    two();\n    three();\n    return a;\n}\n";
        };
        const MemorySource::Files texts{
            {"README.md", "# project\n"}, {"a.txt", "plain\n"}, {"a/inner.cpp", body("inner")},
            {"src/core/math.cpp", body("dot")}, {"src/core/vec.cpp", body("cross")},
            {"src/net/a.cpp", body("a")}, {"src/net/b.cpp", body("b")}, {"src/net/c.cpp", body("c")}, {"src/net/http.cpp", body("serve")},
            {"src/net/z.cpp", body("z")}, {"src/ui/button.cpp", body("click")}, {"src/util/x.cpp", body("x")},
        };
        const MemorySource memory(texts);
        const auto rowsOf = [](const FoldProjectView& view) {
            std::vector<std::string> out;
            for (const auto& row : view.view.rows) out.push_back(row.text);
            return out;
        };
        const auto at = [&](const std::vector<std::string>& rows, const std::string& text) {
            return std::ranges::find(rows, text) - rows.begin();
        };

        // The tree order is subfolders first, then files, by bytes: `a/` before `a.txt`, unlike the plain path order.
        FoldSpec names;
        names.level = FoldLevel::names;
        const auto overview = foldProject(memory, "worktree", "", names);
        const auto order = rowsOf(overview);
        CHECK(order.front() == "./  12 files");
        CHECK(at(order, "a/  1 file") < at(order, "README.md") && at(order, "README.md") < at(order, "a.txt"));
        CHECK(at(order, "src/  9 files") < at(order, "README.md"));
        CHECK(overview.read == 0);   // names of a folder, a closed project: no file body is read

        // The owner's module request: core at declarations (each child file at signatures), net's files untouched, everything else names.
        const CountingSource counting(memory);
        FoldSpec module;
        module.level = FoldLevel::names;
        module.requests.push_back({"src/core/", "src/core/", FoldRequestKind::summary, FoldLevel::declarations, "worktree", {}, 0, {}, FoldApply::target});
        module.requests.push_back({"src/net/http.cpp", "src/net/http.cpp", FoldRequestKind::summary, FoldLevel::full, "worktree", {}, 0, {}, FoldApply::target});
        const auto focused = foldProject(counting, "worktree", "", module);
        const auto lines = rowsOf(focused);
        CHECK(std::ranges::find(lines, "src/core/  2 files") != lines.end());
        CHECK(std::ranges::find(lines, "=== src/core/math.cpp worktree ===") != lines.end());
        const auto rendered = renderFoldView(focused.view);
        CHECK(rendered.contains("int dot(int a)") && rendered.contains("lines folded"));   // signature kept, body folded
        CHECK(rendered.contains("three();"));                                              // the requested file is full
        // Runs: the untouched net files before and after http.cpp collapse; a folder whose files are all untouched is one row.
        CHECK(std::ranges::find(lines, "... 3 files: a.cpp .. c.cpp (src/net/)") != lines.end());
        CHECK(std::ranges::find(lines, "src/net/z.cpp") != lines.end());   // one file is under the run minimum, so it is named
        CHECK(std::ranges::find(lines, "src/ui/  1 file") != lines.end());
        // Cost: only the shown files were read, never the closed folders' bodies.
        CHECK(focused.read == 3);
        auto reads = counting.reads;
        std::ranges::sort(reads);
        CHECK((reads == std::vector<std::string>{"src/core/math.cpp", "src/core/vec.cpp", "src/net/http.cpp"}));
        // Per-file line numbers: the second file's lines start at 1 again.
        CHECK(rendered.contains("=== src/core/vec.cpp worktree ===\n   1| int cross(int a)"));

        // A folder root and a file root are the same walk over less; a file root is the single-file view under its header.
        FoldSpec signatures;
        signatures.level = FoldLevel::signatures;
        const auto folder = foldProject(memory, "worktree", "src/core/", signatures);
        CHECK(rowsOf(folder).front() == "src/core/  2 files");
        CHECK(folder.files == 2);
        const auto single = foldProject(memory, "worktree", "src/core/math.cpp", signatures);
        CHECK(single.files == 1 && single.read == 1);
        CHECK(rowsOf(single).front() == "=== src/core/math.cpp worktree ===");
        CHECK(single.rowPath.front() == "src/core/math.cpp");
        const auto direct = foldView(memory, {{"worktree", "src/core/math.cpp"}}, signatures);
        CHECK(renderFoldView(single.view) == "=== src/core/math.cpp worktree ===\n" + renderFoldView(direct.front().view));

        // An ancestor of a request shows its line and its files; a request naming no folder is reported.
        FoldSpec deep;
        deep.level = FoldLevel::line;
        deep.requests.push_back({"src/ui/button.cpp", "src/ui/button.cpp", FoldRequestKind::summary, FoldLevel::signatures, "worktree", {}, 0, {}, FoldApply::target});
        deep.requests.push_back({"src/missing/", "src/missing/", FoldRequestKind::summary, FoldLevel::names, "worktree", {}, 0, {}, FoldApply::target});
        const auto shape = rowsOf(foldProject(memory, "worktree", "", deep));
        CHECK(std::ranges::find(shape, "src/  9 files") != shape.end());
        CHECK(std::ranges::find(shape, "src/ui/  1 file") != shape.end());
        CHECK(std::ranges::find(shape, "=== src/ui/button.cpp worktree ===") != shape.end());
        CHECK(std::ranges::find(shape, "(src/missing/ is not in the view)") != shape.end());

        // The same inputs give the same bytes.
        CHECK(renderFoldView(foldProject(memory, "worktree", "", module).view) == rendered);
        CHECK(foldProject(memory, "other", "", module).view.rows.front().text == "(the tree at other is not available)");
    }
    {   // A fold's label writes each name and include whole, and counts those the row has no room for.
        std::string code;
        for (int i = 0; i < 30; ++i) code += "#include \"library/subsystem/component_number_" + std::to_string(i) + ".hpp\"\n";
        const std::string name = "a_function_name_that_runs_well_past_forty_eight_bytes_of_identifier";
        code += "int " + name + "()\n{\n    return 0;\n}\n";
        const MemorySource::Files files{{"a.cpp", code}};
        const MemorySource source(files);
        const std::vector<FileRef> refs{{"worktree", "a.cpp"}};
        const auto whole = renderFoldView(foldView(source, refs, FoldSpec{FoldLevel::line, {}})[0].view);
        CHECK(whole.contains(name) && !whole.contains("forty_eight_bytes..."));
        const auto outline = renderFoldView(foldView(source, refs, FoldSpec{FoldLevel::names, {}})[0].view);
        CHECK(outline.contains("more") && outline.contains("component_number_0.hpp") && !outline.contains("component_nu..."));
    }
    {   // The allowance a project view was held to is said once, at its end.
        const MemorySource::Files files{{"a.py", "def a():\n" + std::string(20, ' ') + "return 1\n    return 2\n    return 3\n"}, {"b.py", "x = 1\n"}};
        const MemorySource source(files);
        FoldSpec spec{FoldLevel::full, {}};
        spec.workspaceBudget = 120;
        const auto held = foldProject(source, "worktree", "", spec);
        const auto text = renderFoldView(held.view);
        const auto at = text.find("(workspace view budget ");
        CHECK(at != std::string::npos && text.find('\n', at) + 1 == text.size() && held.rowPath.size() == held.view.rows.size());
    }
    {   // A byte order mark is not printed, and a line edit at the top of the file keeps it first.
        const std::string mark = "\xEF\xBB\xBF";
        const MemorySource::Files files{{"a.py", mark + "x = 1\n"}};
        const MemorySource source(files);
        CHECK(!renderFoldView(foldView(source, {{"worktree", "a.py"}}, FoldSpec{FoldLevel::full, {}})[0].view).contains(mark));
    }
    {   // An import statement wrapped anywhere inside its brackets, or over a backslash, is one run with all its lines.
        const std::string wrapped = "import os\nfrom a import (b,\n    c)\nimport d, \\\n    e\n\nx = 1\n";
        const auto structure = foldStructure("m.py", wrapped);
        const auto at = std::ranges::find(structure.scopes, "#imports", &FoldScope::name);
        CHECK(at != structure.scopes.end() && at->first == 1 && at->last == 5);
    }
    {   // A malformed path before a matching file root or a missing root folder must not dereference end().
        struct OddSource : DocumentSource {
            Listing list(const std::string&, const Scope&) const override {
                return {true, {"//bad", "a.py"}, {}};
            }
            std::vector<FileText> read(const std::vector<FileRef>& refs) const override {
                return std::vector<FileText>(refs.size(), {Presence::present, "x = 1\n"});
            }
            std::optional<std::string> resolve(const std::string& rev) const override { return rev; }
            History history(const std::string&, const Scope&, std::size_t) const override { return {}; }
            std::optional<std::vector<PathChange>> changes(const std::string&, const std::string&) const override { return std::nullopt; }
        } odd;
        const auto single = foldProject(odd, "r1", "a.py", FoldSpec{FoldLevel::names, {}});
        CHECK_EQ(single.files, std::size_t{1});
        const auto missing = foldProject(odd, "r1", "nope/dir", FoldSpec{FoldLevel::names, {}});
        CHECK_EQ(missing.read, std::size_t{0});
    }
    return finish();
}

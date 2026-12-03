// C-family registry switch gate (docs/BLOCK_DISCOVERY.md 4.5). Compare both providers
// over identical source bytes, including repeated outlines and an index of distinct files.
#include "bench_support.hpp"
#include "bench_runner.hpp"

#include "c_family_provider.hpp"
#include "fold_plan.hpp"
#include "sub0canvas/block_index.hpp"
#include "sub0canvas/markers.hpp"
#include "sub0canvas/outline.hpp"

#include <array>
#include <format>
#include <memory>
#include <string>

namespace {

using namespace sub0canvas;

constexpr int kFiles = 4;
constexpr int kFunctionsPerFile = 200;

struct Fixture
{
    std::array<std::string, kFiles> paths;
    std::array<std::string, kFiles> files;
    Fixture()
    {
        for (int file = 0; file < kFiles; ++file) {
            paths[file] = std::format("file{}.cpp", file);
            for (int fn = 0; fn < kFunctionsPerFile; ++fn)
                files[file] += std::format("int f{}_{}(int value) {{\n    ++value;\n    value *= 2;\n    return value;\n}}\n", file, fn);
        }
    }
};

std::shared_ptr<const Languages> withCppProvider(const OutlineProvider& provider)
{
    auto languages = std::make_shared<Languages>(defaultLanguages());
    languages->add("cpp", std::shared_ptr<const OutlineProvider>(std::shared_ptr<void>{}, &provider), 1);
    return languages;
}

}  // namespace

void runOutlinerBenchmarks(sub0bench::BenchRunner& runner)
{
    runner.bench().warmup(1).epochs(7).minEpochIterations(1);
    const Fixture fixture;
    const auto& braces = sub0canvas::bracesProvider();
    const auto& candidate = sub0canvas::detail::treeSitterCppProvider();
    for (const auto* provider : {&braces, &candidate}) {
        const bool treeSitter = provider == &candidate;
        const char* label = treeSitter ? "Tree-sitter" : "braces";
        benchsupport::Once onceCold, onceWarm;
        const auto cold = std::format("C++ outliner cold 4x1k lines, {}", label);
        runner.run(cold.c_str(), [&] {
            std::size_t functions = 0, partial = 0;
            for (const auto& text : fixture.files) {
                const auto outline = provider->outline(text);
                functions += outline.nodes.size();
                partial += outline.partial;
            }
            if (treeSitter) onceCold([&] {
                runner.metric("C++ outliner cold: blocks", static_cast<double>(functions), "blocks");
                runner.metric("C++ outliner cold: partial files", static_cast<double>(partial), "files");
            });
            ankerl::nanobench::doNotOptimizeAway(functions);
        });

        const auto warm = std::format("C++ outliner warm view 1k lines, {}", label);
        const FileRef file{"bench", fixture.paths.front()};
        const FoldSpec spec{FoldLevel::signatures, {}};
        runner.run(warm.c_str(), [&] {
            const auto& text = fixture.files.front();
            auto outline = nestInMarkerRegions(provider->outline(text, OutlineDetail::foldTargets), text, file.path);
            const auto view = sub0canvas::detail::planFoldFile(file, text, spec, std::move(outline));
            const auto rendered = renderFoldView(view);
            if (treeSitter) onceWarm([&] {
                runner.metric("C++ outliner warm: folds", static_cast<double>(view.folds.size()), "n");
            });
            ankerl::nanobench::doNotOptimizeAway(rendered);
        });

        const auto languages = withCppProvider(*provider);
        const auto coldIndex = std::format("C++ outliner index 4x1k lines, {}", label);
        runner.run(coldIndex.c_str(), [&] {
            BlockIndex index(languages);
            for (std::size_t i = 0; i < fixture.paths.size(); ++i) index.update(fixture.paths[i], fixture.files[i]);
            ankerl::nanobench::doNotOptimizeAway(index);
        });
    }
}

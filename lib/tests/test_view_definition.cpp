// The saved views' span algebra (view_definition.hpp) against a model that says the same thing one line at a time: slow, and obviously right.
#include "sub0platform/testing/check.hpp"
#include "bench/rng.hpp"
#include "sub0canvas/view_definition.hpp"

#include <map>
#include <string>
#include <utility>
#include <vector>

using namespace sub0canvas;

namespace {

using Lines = std::map<std::pair<ViewFileKey, int>, FoldLevel>;

constexpr int kLastLine = 30;

/// Files that differ in one member each, so that no member of a key can be left out of an order or a comparison.
const std::vector<ViewFileKey> kFiles{{"a", "r1", "x.cpp"}, {"a", "r1", "y.cpp"}, {"a", "r2", "x.cpp"}, {"b", "r1", "x.cpp"}};

/// The spans of `lines`: sorted, and adjacent lines of one level in one span.
std::vector<ViewSpan> spansOf(const Lines& lines)
{
    std::vector<ViewSpan> out;
    for (const auto& [at, level] : lines) {
        if (!out.empty() && out.back().file == at.first && out.back().last + 1 == at.second && out.back().level == level) out.back().last = at.second;
        else out.push_back({at.first, at.second, at.second, level});
    }
    return out;
}

/// A canonical set of spans over some of the files, gaps and level changes included.
std::vector<ViewSpan> randomSpans(sub0canvas::rng::SplitMix64& rng)
{
    Lines lines;
    for (const auto& file : kFiles) {
        if (rng.percent(40)) continue;
        for (int line = 1; line <= kLastLine;) {
            const int length = static_cast<int>(rng.range(1, 7));
            if (rng.percent(55)) {
                const auto level = static_cast<FoldLevel>(rng.below(5));
                for (int at = line; at < line + length && at <= kLastLine; ++at) lines[{file, at}] = level;
            }
            line += length;
        }
    }
    return spansOf(lines);
}

}  // namespace

int main()
{
    sub0canvas::rng::SplitMix64 rng(20261208);
    for (int round = 0; round < 400; ++round) {
        std::vector<ViewStackLayer> layers(rng.range(1, 7));
        Lines expected;
        for (auto& layer : layers) {
            if (rng.percent(50)) layer.exclude = randomSpans(rng);
            layer.selection = randomSpans(rng);
            for (const auto& span : layer.exclude)
                for (int line = span.first; line <= span.last; ++line) expected.erase({span.file, line});
            for (const auto& span : layer.selection)
                for (int line = span.first; line <= span.last; ++line) expected[{span.file, line}] = span.level;
        }
        const bool same = stackViewSpans(layers) == spansOf(expected);
        CHECK(same);
        if (!same) break;   // one failing round says enough
    }
    CHECK(stackViewSpans({}).empty());
    return finish();
}

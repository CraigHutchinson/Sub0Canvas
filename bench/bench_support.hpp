#pragma once
// What the benchmark files share.
#include "bench/corpus.hpp"

#include <cstdint>
#include <cstdlib>
#include <print>
#include <string_view>
#include <utility>

namespace benchsupport {

/// Whether a corpus file is code the index takes.
[[nodiscard]] inline bool isCode(std::string_view path) { return path.ends_with(".cpp") || path.ends_with(".hpp") || path.ends_with(".py"); }

/// The seeded corpus of a benchmark; without one there is nothing to measure, so the process ends.
[[nodiscard]] inline sub0canvas::bench::Corpus makeCorpus(std::size_t lines, std::uint64_t seed = 1)
{
    sub0canvas::bench::CorpusSpec spec;
    spec.seed = seed;
    spec.targetLines = lines;
    auto corpus = sub0canvas::bench::generateCorpus(spec);
    if (!corpus) {
        std::println(stderr, "corpus: {}", corpus.error());
        std::exit(2);
    }
    return std::move(*corpus);
}

/// Runs `body` once per process however often the workload repeats (a metric is a fact, not a rate; timed iterations do not recompute it).
struct Once
{
    bool done = false;
    template <class F>
    void operator()(F&& body)
    {
        if (done) return;
        done = true;
        body();
    }
};

}  // namespace benchsupport

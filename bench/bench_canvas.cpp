// Sub0Canvas micro-benchmarks, run through the Sub0 family's sub0perf tooling (docs/TESTING.md, "Performance"; docs/SCALE.md section 6).
// Library only, on the seeded synthetic corpus (bench/corpus.hpp), so every input is the same bytes on every machine. Naming follows sub0perf: a
// "hand-written" reference and its library twin share the text before the first comma and form a pair group; the hand-written rows never call the library,
// so they are the environment controls.
//
// Two kinds of result. Timing rows are measured locally only (ctest label `timing`, never in CI). The metrics are deterministic facts (sizes, counts,
// block counts, bytes written, heap bytes and allocations counted by the replaced operator new below) judged against perf/metrics.json by the `_metrics` test,
// which runs in every tier. Metrics are registered inside the workloads, once per process: `--metrics-only` and `--smoke` run each workload once.
#define ANKERL_NANOBENCH_IMPLEMENT
#include "bench_support.hpp"
#include "bench_runner.hpp"

#include "bench/corpus.hpp"
#include "treesitter_engine.hpp"
#include "sub0canvas/block_table.hpp"
#include "sub0canvas/native_block_table.hpp"
#include "sub0canvas/canvas.hpp"
#include "sub0canvas/doc_layers.hpp"
#include "sub0canvas/markers.hpp"
#include "sub0canvas/memory_source.hpp"
#include "sub0canvas/outline.hpp"
#include "sub0canvas/turn_control.hpp"
#include "sub0canvas/view_definition.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <print>
#include <string_view>
#include <new>
#include <set>
#include <string>
#include <vector>

using namespace sub0canvas;
namespace bench = sub0canvas::bench;
using sub0bench::MetricKind;

// ---- a counting allocator: allocation counts and live heap bytes are deterministic facts about the library (single-threaded, plain counters). On MinGW the
// executable links the C++ runtime statically (CMakeLists.txt) so that this operator new is the only one ----------------------------------------------
extern "C" const TSLanguage* tree_sitter_cpp(void);
extern "C" const TSLanguage* tree_sitter_python(void);

namespace {
std::size_t gAllocations = 0;   ///< calls to operator new so far
std::size_t gLiveBytes = 0;     ///< bytes requested and not yet freed
constexpr std::size_t kHeader = 16;   ///< keeps 16-byte alignment and holds the requested size

void* countedAlloc(std::size_t size)
{
    void* raw = std::malloc(size + kHeader);
    if (raw == nullptr) throw std::bad_alloc();
    std::memcpy(raw, &size, sizeof size);
    ++gAllocations;
    gLiveBytes += size;
    return static_cast<char*>(raw) + kHeader;
}

void countedFree(void* p) noexcept
{
    if (p == nullptr) return;
    char* raw = static_cast<char*>(p) - kHeader;
    std::size_t size = 0;
    std::memcpy(&size, raw, sizeof size);
    gLiveBytes -= size;
    std::free(raw);
}
}  // namespace

void* operator new(std::size_t size) { return countedAlloc(size); }
void* operator new[](std::size_t size) { return countedAlloc(size); }
// The nothrow forms too (std::stable_sort's buffer uses them): every allocation the replaced delete frees must carry the header, also where the runtime
// does not route nothrow new through the plain one (AddressSanitizer).
void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    try {
        return countedAlloc(size);
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}
void* operator new[](std::size_t size, const std::nothrow_t& tag) noexcept { return operator new(size, tag); }
void operator delete(void* p, const std::nothrow_t&) noexcept { countedFree(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { countedFree(p); }
void operator delete(void* p) noexcept { countedFree(p); }
void operator delete[](void* p) noexcept { countedFree(p); }
void operator delete(void* p, std::size_t) noexcept { countedFree(p); }
void operator delete[](void* p, std::size_t) noexcept { countedFree(p); }

/// The store's benchmarks (bench/bench_store.cpp), which share this file's counting operator new through the references.
void runStoreBenchmarks(sub0bench::BenchRunner& runner, const std::size_t& allocations, const std::size_t& liveBytes);
/// The claim benchmarks (bench/bench_claims.cpp), the same.
void runClaimsBenchmarks(sub0bench::BenchRunner& runner, const std::size_t& allocations, const std::size_t& liveBytes);
/// The inbox benchmarks (bench/bench_inbox.cpp, B2).
void runInboxBenchmarks(sub0bench::BenchRunner& runner, const std::size_t& allocations, const std::size_t& liveBytes);
void runResolverBenchmarks(sub0bench::BenchRunner& runner, const std::size_t& allocations, const std::size_t& liveBytes);
/// The query layer's benchmarks (bench/bench_query.cpp, V1a-q).
void runQueryBenchmarks(sub0bench::BenchRunner& runner, const std::size_t& allocations, const std::size_t& liveBytes);
/// The session and view benchmarks (bench/bench_session.cpp).
void runSessionBenchmarks(sub0bench::BenchRunner& runner, const std::size_t& allocations, const std::size_t& liveBytes);

namespace {

using benchsupport::Once;

bool isCode(const std::string& path) { return path.ends_with(".cpp") || path.ends_with(".hpp") || path.ends_with(".py"); }

bench::Corpus makeCorpus(std::size_t lines, std::uint64_t seed = 1)
{
    bench::CorpusSpec spec;
    spec.seed = seed;
    spec.targetLines = lines;
    auto corpus = bench::generateCorpus(spec);
    if (!corpus) { std::println(stderr, "corpus: {}", corpus.error()); std::exit(2); }
    return std::move(*corpus);
}

/// The corpus's files as the index's text source: the caller (a canvas, git) holds the texts, the index holds none (S1). Only the current text of a path is served,
/// which is all a cold build and the memory measurement ask for (no rule needs an old text while every file is new).
struct CorpusTexts final : TextSource
{
    const std::map<std::string, std::string>* files;
    explicit CorpusTexts(const std::map<std::string, std::string>* f) : files(f) {}
    [[nodiscard]] std::optional<std::string_view> text(std::string_view path, std::uint64_t) const override
    {
        const auto it = files->find(std::string{path});
        if (it == files->end()) return std::nullopt;
        return std::string_view{it->second};
    }
};

/// A corpus of about `lines` lines with the commits an edit stream makes over it, built once per process on first use.
struct Fixture
{
    bench::Corpus corpus;
    CorpusTexts texts{&corpus.files};
    std::vector<std::string> cppPaths, pyPaths;
    std::size_t textBytes = 0;
    explicit Fixture(std::size_t lines) : corpus(makeCorpus(lines))
    {
        for (const auto& [path, text] : corpus.files)
        {
            if (!isCode(path)) continue;
            (defaultLanguages().detect(path) == "python" ? pyPaths : cppPaths).push_back(path);
            textBytes += text.size();
        }
    }
    /// The cold index as a consumer that serves its texts from elsewhere builds it: no text held by the index.
    [[nodiscard]] BlockIndex lazyColdIndex() const
    {
        BlockIndex index;
        index.setTextSource(&texts);
        for (const auto& [path, text] : corpus.files)
            if (isCode(path)) index.update(path, text);
        return index;
    }
    /// The cold index with no source: it retains each path's current text itself, which later updates of the benchmarks read back.
    [[nodiscard]] BlockIndex coldIndex() const
    {
        BlockIndex index;
        for (const auto& [path, text] : corpus.files)
            if (isCode(path)) index.update(path, text);
        return index;
    }
};

Fixture& fixture1e3() { static Fixture f(1'000); return f; }

Fixture& fixture1e5() { static Fixture f(100'000); return f; }
Fixture& fixture1e4() { static Fixture f(10'000); return f; }
Fixture& fixture2e4() { static Fixture f(20'000); return f; }

// ---- the hand-written controls: no library call, plain scans of the same texts ---------------------------------------------------------------------------

/// Brace depth transitions over every C++ text: the work a brace-matching fold has to do at least.
std::size_t braceScan(const Fixture& f)
{
    std::size_t regions = 0;
    for (const auto& path : f.cppPaths)
    {
        int depth = 0;
        for (const char c : f.corpus.files.at(path))
        {
            if (c == '{') { if (depth++ == 0) ++regions; }
            else if (c == '}') --depth;
        }
    }
    return regions;
}

/// Lines that start in column 0 with `def ` over every Python text.
std::size_t defScan(const Fixture& f)
{
    std::size_t defs = 0;
    for (const auto& path : f.pyPaths)
    {
        const std::string& t = f.corpus.files.at(path);
        for (std::size_t p = 0; p < t.size();)
        {
            if (t.compare(p, 4, "def ") == 0) ++defs;
            const std::size_t nl = t.find('\n', p);
            if (nl == std::string::npos) break;
            p = nl + 1;
        }
    }
    return defs;
}

// ---- layered JSON over eight turns of a corpus --------------------------------------------------------------------------------------------------------

/// Eight snapshots' inputs (the index and files as they stood each turn), built once: the benchmark times only `layeredJson`.
struct Turns
{
    std::vector<BlockIndex> indexes;
    std::vector<SnapshotSpec> specs;      ///< per-turn events (`eventsFrom`), texts by content id
    std::size_t filesChanged = 0;
};

Turns buildTurns(const Fixture& f, int turns)
{
    Turns t;
    bench::EditStream stream(f.corpus, 7);
    std::map<std::string, std::string> files;
    std::map<std::string, int> revisions;
    for (const auto& [path, text] : f.corpus.files)
        if (isCode(path)) { files[path] = text; revisions[path] = 1; }
    BlockIndex index;
    std::size_t eventsFrom = 0;
    for (int turn = 1; turn <= turns; ++turn)
    {
        index.setTurn(turn);
        if (turn == 1)
        {
            for (const auto& [path, text] : files) index.update(path, text);
        }
        else
        {
            const bench::Commit commit = stream.next();
            for (const auto& change : commit.changes)
            {
                if (change.text) { files[change.path] = *change.text; ++revisions[change.path]; index.update(change.path, *change.text); }
                else { files.erase(change.path); index.update(change.path, ""); }
                ++t.filesChanged;
            }
        }
        SnapshotSpec spec;
        spec.turn = turn;
        spec.files = files;
        spec.revisions = revisions;
        // An issues layer: a warning anchored to every 40th block, the shape a compiler's verdict gives.
        const auto blocks = index.all();
        std::vector<LayerItem> items;
        for (std::size_t i = 0; i < blocks.size(); i += 40)
        {
            LayerItem item;
            item.layer = "issues";
            item.number = static_cast<int>(items.size()) + 1;
            item.kind = "warning";
            item.title = "unused variable in " + std::string{blocks[i]->name};
            item.detail = std::string{blocks[i]->path} + ": warning: unused variable in " + std::string{blocks[i]->name};
            item.key = "unused-" + std::string{blocks[i]->name};
            Anchor a;
            a.blockId = blocks[i]->id;
            a.path = blocks[i]->path;
            a.line = blocks[i]->first;
            a.confidence = Anchor::Confidence::exact;
            item.anchors.push_back(a);
            items.push_back(std::move(item));
        }
        spec.layers["issues"] = std::move(items);
        spec.layerMeta["issues"] = issuesLayerMeta();
        spec.eventsFrom = eventsFrom;
        eventsFrom = index.events().size();
        t.indexes.push_back(index);
        t.specs.push_back(std::move(spec));
    }
    return t;
}

Turns& turns2e4() { static Turns t = buildTurns(fixture2e4(), 8); return t; }

std::size_t allTurnsBytes(Turns& t)
{
    std::set<std::string> carried;
    std::size_t bytes = 0;
    for (std::size_t k = 0; k < t.indexes.size(); ++k)
    {
        SnapshotSpec& spec = t.specs[k];
        spec.textsCarried = &carried;
        bytes += layeredJson(spec, t.indexes[k]).size();
        spec.textsCarried = nullptr;
    }
    return bytes;
}

// ---- the commits of the incremental benchmark ---------------------------------------------------------------------------------------------------------

struct Incremental
{
    std::vector<bench::Commit> commits;
    BlockIndex index;       ///< the cold index of the corpus, then advanced one commit per timed iteration
    std::size_t next = 0;
};

constexpr std::size_t kCommits = 100, kBatch = 20;

Incremental& incremental()
{
    static Incremental inc = [] {
        Incremental i;
        const Fixture& f = fixture1e5();
        bench::EditStream stream(f.corpus, 11);
        for (std::size_t n = 0; n < kCommits; ++n) i.commits.push_back(stream.next());
        i.index = f.coldIndex();
        return i;
    }();
    return inc;
}

void applyCommit(BlockIndex& index, const bench::Commit& commit)
{
    for (const auto& change : commit.changes) index.update(change.path, change.text ? *change.text : std::string());
}

// ---- a retired set, for the revive scan ---------------------------------------------------------------------------------------------------------------

struct Revive
{
    BlockIndex index;                      ///< every block of the corpus retired (each file updated to empty)
    std::string novelPath, novelText;      ///< a file of functions that cannot revive any retired block
    std::size_t retired = 0, novelBlocks = 0;
};

Revive makeRevive(const Fixture& f)
{
    Revive r;
    r.index = f.coldIndex();
    const std::size_t before = r.index.all().size();
    for (const auto& [path, text] : f.corpus.files)
        if (isCode(path)) r.index.update(path, "");
    r.retired = before;
    const bench::Corpus novel = makeCorpus(600, 777);
    for (const auto& [path, text] : novel.files)
    {
        if (!path.ends_with(".cpp")) continue;
        r.novelPath = "novel/new.cpp";
        r.novelText = text;
        r.novelBlocks = foldRegionsFor("benchmark.cpp", text, true).size();
        break;
    }
    return r;
}

Revive& revive1e3() { static Revive r = makeRevive(fixture1e3()); return r; }
Revive& revive1e4() { static Revive r = makeRevive(fixture1e4()); return r; }
Revive& revive1e5() { static Revive r = makeRevive(fixture1e5()); return r; }

// ---- applyReply fixtures ------------------------------------------------------------------------------------------------------------------------------

struct Replies
{
    Canvas canvas;
    std::map<int, CanvasReply> byOps;
    std::set<std::string> allowed;
};

Replies makeReplies()
{
    Replies r;
    const Fixture& f = fixture1e5();
    std::vector<std::string> picked;
    for (const auto& path : f.cppPaths)
    {
        const std::string& text = f.corpus.files.at(path);
        if (std::ranges::count(text, '\n') >= 200) picked.push_back(path);
        if (picked.size() == 5) break;
    }
    for (const auto& path : picked) { r.canvas.addFile(path, f.corpus.files.at(path)); r.allowed.insert(path); }
    for (const int ops : {1, 10, 50})
    {
        std::string text;
        for (int i = 0; i < ops; ++i)
        {
            const std::string& path = picked[static_cast<std::size_t>(i) % picked.size()];
            const int line = 5 + 3 * (i / static_cast<int>(picked.size()));   // disjoint lines per file
            text += "=== EDIT: " + path + " LINES " + std::to_string(line) + "-" + std::to_string(line) + " ===\n    // edited " + std::to_string(i) + "\n=== END EDIT ===\n";
        }
        r.byOps[ops] = parseCanvasReply(text);
    }
    return r;
}

Replies& replies() { static Replies r = makeReplies(); return r; }

/// One corpus file with `depth` revisions among `width` files, and a one-line reply to it.
struct Deep
{
    Canvas canvas;
    std::string path;
    CanvasReply reply;
    CanvasReply search;   ///< the same one-line change as a SEARCH/REPLACE edit
    ApplyOptions options;
};

Deep makeHistory(int depth, int width)
{
    Deep h;
    Replies& r = replies();
    h.path = *r.allowed.begin();
    h.canvas.addFile(h.path, r.canvas.text(h.path));
    const std::string text = h.canvas.text(h.path);
    while (h.canvas.revision(h.path) < depth)
        (void)h.canvas.replaceText(h.path, text, "bench", h.canvas.revision(h.path));
    for (int other = 1; other < width; ++other)
        h.canvas.addFile("beside/file" + std::to_string(other) + ".cpp", "int value();\n");
    h.reply = parseCanvasReply("=== EDIT: " + h.path + " LINES 5-5 ===\n    // edited\n=== END EDIT ===\n");
    h.options.allowed = r.allowed;
    h.options.by = "bench";
    std::size_t from = 0;   // the first line of some length that occurs once
    for (std::size_t to = text.find('\n'); to != std::string::npos; from = to + 1, to = text.find('\n', from))
    {
        const std::string line = text.substr(from, to - from + 1);
        if (line.size() < 20 || text.find(line) != from || text.find(line, to) != std::string::npos) continue;
        h.search = parseCanvasReply("=== EDIT: " + h.path + " ===\n<<<<<<< SEARCH\n" + line + "=======\n    // edited\n>>>>>>> REPLACE\n=== END EDIT ===\n");
        break;
    }
    Canvas check = h.canvas;
    if (h.search.searchEdits.empty() || !applyReply(check, h.search, h.options))
    {
        std::println(stderr, "the SEARCH reply of the history rows did not apply");
        std::exit(1);
    }
    return h;
}

Deep& history(int depth, int width = 1)
{
    static std::map<std::pair<int, int>, Deep> all;
    const auto found = all.find({depth, width});
    return found != all.end() ? found->second : all.emplace(std::pair{depth, width}, makeHistory(depth, width)).first->second;
}

void metricsOf(sub0bench::BenchRunner& runner, const std::string& prefix, std::size_t allocations)
{
    runner.metric((prefix + ": allocations").c_str(), static_cast<double>(allocations), "n", MetricKind::max);
}

Replayed binaryFixture(bool large)
{
    Replayed state;
    state.revision = "indexed";
    state.ordinal = 12;
    if (large) state.index = fixture1e5().lazyColdIndex();
    else state.index.update("src/sample.cpp", "int sample() { return 7; }\n");
    return state;
}

std::uint64_t rowWeight(const BlockRow& row)
{
    return static_cast<std::uint64_t>(row.first) + row.last + row.id.size() + row.path.size() + row.name.size() + row.signature.size();
}

/// Compare equally scoped, fully validated traversal. Neither format measures Git or block discovery here.
void nativeProtocolBenchmarks(sub0bench::BenchRunner& runner)
{
    if (!sub0protocol::nativeSupported) return;
    for (const bool large : {false, true}) {
        const std::string scale = large ? "4,800 rows" : "one row";
        const std::string prefix = large ? "native protocol 4800" : "native protocol 1";
        const std::size_t expectedRows = large ? 4'800 : 1;
        const std::string encode = "native protocol encode, " + scale;
        const std::string open = "native protocol validate, " + scale;
        const std::string traverse = "native protocol validate and traverse, " + scale;
        const std::string portable = "native protocol control portable decode and traverse, " + scale;
        runner.bench().warmup(large ? 1 : 100).epochs(9).minEpochIterations(large ? 1 : 10);

        std::optional<Replayed> state;
        const auto prepareState = [&]() -> const Replayed& {
            if (!state) state.emplace(binaryFixture(large));
            return *state;
        };
        runner.setup(encode.c_str(), [&] { (void)prepareState(); });
        Once encodeMetrics;
        runner.run(encode.c_str(), [&] {
            const auto output = writeNativeBlockTable("requested", *state);
            if (!output) { std::println(stderr, "native protocol encode: {}", sub0protocol::describe(output.error())); std::exit(2); }
            encodeMetrics([&] {
                runner.metric((prefix + ": bytes").c_str(), static_cast<double>(output->size()), "B");
                if (!large) {
                    // The two 32-bit halves are exact in Sub0Perf's numeric representation.
                    for (std::size_t word = 0; word < 2; ++word) {
                        std::uint32_t value = 0;
                        for (std::size_t byte = 0; byte < 4; ++byte)
                            value |= std::to_integer<std::uint32_t>((*output)[24 + word * 4 + byte]) << (8 * byte);
                        runner.metric(word == 0 ? "native protocol v1: fingerprint low" : "native protocol v1: fingerprint high",
                                      static_cast<double>(value), "n");
                    }
                }
            });
            ankerl::nanobench::doNotOptimizeAway(output);
        });

        std::vector<std::byte> bytes;
        const auto prepareNative = [&] {
            if (!bytes.empty()) return;
            auto output = writeNativeBlockTable("requested", prepareState());
            if (!output) { std::println(stderr, "native protocol setup: {}", sub0protocol::describe(output.error())); std::exit(2); }
            bytes = std::move(*output);
        };
        runner.setup(open.c_str(), prepareNative);
        Once openMetrics;
        runner.run(open.c_str(), [&] {
            const auto a0 = gAllocations;
            const auto table = readNativeBlockTable(bytes);
            const auto allocs = gAllocations - a0;
            if (!table) { std::println(stderr, "native protocol open: {}", sub0protocol::describe(table.error())); std::exit(2); }
            openMetrics([&] {
                if (table->blockCount() != expectedRows || table->requestedRevision() != "requested" || table->indexedRevision() != "indexed") {
                    std::println(stderr, "native protocol did not decode the expected rows or revisions");
                    std::exit(2);
                }
                runner.metric((prefix + ": rows validated").c_str(), static_cast<double>(table->blockCount()), "blocks");
                metricsOf(runner, prefix + " validate", allocs);
            });
            ankerl::nanobench::doNotOptimizeAway(table);
        });

        runner.setup(traverse.c_str(), prepareNative);
        Once nativeMetrics;
        runner.run(traverse.c_str(), [&] {
            const auto a0 = gAllocations;
            const auto table = readNativeBlockTable(bytes);
            if (!table) { std::println(stderr, "native protocol traversal setup: {}", sub0protocol::describe(table.error())); std::exit(2); }
            std::uint64_t weight = 0;
            const auto count = table->blockCount();
            for (std::size_t i = 0; i < count; ++i) weight += rowWeight(*table->block(i));
            const auto allocs = gAllocations - a0;
            nativeMetrics([&] {
                metricsOf(runner, prefix + " traverse", allocs);
                runner.metric((prefix + ": native row weight").c_str(), static_cast<double>(weight), "n");
            });
            ankerl::nanobench::doNotOptimizeAway(weight);
        });

        std::string legacy;
        runner.setup(portable.c_str(), [&] {
            auto output = writeBlockTable("requested", prepareState());
            if (!output) { std::println(stderr, "portable protocol setup: {}", output.error()); std::exit(2); }
            legacy = std::move(*output);
        });
        Once portableMetrics;
        runner.run(portable.c_str(), [&] {
            const auto table = readBlockTable(legacy);
            if (!table) { std::println(stderr, "portable protocol traversal setup: {}", table.error()); std::exit(2); }
            std::uint64_t weight = 0;
            for (const auto& row : table->blocks) weight += rowWeight(row);
            portableMetrics([&] { runner.metric((prefix + ": portable row weight").c_str(), static_cast<double>(weight), "n"); });
            ankerl::nanobench::doNotOptimizeAway(weight);
        });
    }
}

/// Time the codec on the same shape a native client receives. Git and block discovery are outside the timed operation.
void binaryBenchmarks(sub0bench::BenchRunner& runner)
{
    for (const bool large : {false, true}) {
        const std::string scale = large ? "4,800 rows" : "one row";
        const std::string prefix = large ? "block table 4800" : "block table 1";
        const std::size_t expectedRows = large ? 4'800 : 1;
        const std::string encode = "block table encode, " + scale;
        const std::string decode = "block table decode, " + scale;
        const auto stateOf = [large] { return binaryFixture(large); };
        std::optional<Replayed> state;
        runner.setup(encode.c_str(), [&] { state = stateOf(); });
        runner.bench().warmup(large ? 1 : 100).epochs(9).minEpochIterations(large ? 1 : 10);
        Once encodeMetrics;
        runner.run(encode.c_str(), [&] {
            const auto a0 = gAllocations;
            const auto output = writeBlockTable("requested", *state);
            const auto allocs = gAllocations - a0;
            if (!output) { std::println(stderr, "block table encode: {}", output.error()); std::exit(2); }
            encodeMetrics([&] {
                runner.metric((prefix + ": bytes").c_str(), static_cast<double>(output->size()), "B");
                metricsOf(runner, prefix + " encode", allocs);
            });
            ankerl::nanobench::doNotOptimizeAway(output);
        });

        std::string bytes;
        runner.setup(decode.c_str(), [&] {
            const auto source = state ? std::move(*state) : stateOf();
            auto output = writeBlockTable("requested", source);
            if (!output) { std::println(stderr, "block table setup: {}", output.error()); std::exit(2); }
            bytes = std::move(*output);
        });
        Once decodeMetrics;
        runner.run(decode.c_str(), [&] {
            const auto a0 = gAllocations;
            const auto table = readBlockTable(bytes);
            const auto allocs = gAllocations - a0;
            if (!table) { std::println(stderr, "block table decode: {}", table.error()); std::exit(2); }
            decodeMetrics([&] {
                if (table->blocks.size() != expectedRows || table->requestedRevision != "requested" || table->indexedRevision != "indexed") {
                    std::println(stderr, "block table workload did not decode the expected rows or revisions");
                    std::exit(2);
                }
                runner.metric((prefix + ": rows decoded").c_str(), static_cast<double>(table->blocks.size()), "blocks");
                metricsOf(runner, prefix + " decode", allocs);
            });
            ankerl::nanobench::doNotOptimizeAway(table);
        });
    }
}

}  // namespace

void historyBenchmarks(sub0bench::BenchRunner& runner);   // bench_history.cpp
void gitBenchmarks(sub0bench::BenchRunner& runner);       // bench_git.cpp
void rooflineBenchmarks(sub0bench::BenchRunner& runner);  // bench_roofline.cpp
void runOutlinerBenchmarks(sub0bench::BenchRunner& runner);

int main(int argc, char** argv)
{
    sub0bench::BenchRunner runner(argc, argv, "sub0canvas");
    ankerl::nanobench::Bench& bench = runner.bench();
    // The heavy rows: one operation is milliseconds to a second, so few iterations per epoch.
    auto heavy = [&](std::size_t epochs) { bench.warmup(1).epochs(epochs).minEpochIterations(1); };
    auto light = [&] { bench.warmup(100).epochs(11).minEpochIterations(10); };

    // A cheap sibling of the large index build. Corpus generation stays outside the timed operation.
    {
        const Fixture* fixture = nullptr;
        const char* name = "index cold build 1e3 lines";
        runner.setup(name, [&] { fixture = &fixture1e3(); });
        heavy(5);
        Once once;
        runner.run(name, [&] {
            const auto a0 = gAllocations;
            const auto index = fixture->lazyColdIndex();
            const auto allocs = gAllocations - a0;
            once([&] {
                if (index.liveCount() != fixture->corpus.stats.blocks) {
                    std::println(stderr, "small index build did not find the corpus blocks");
                    std::exit(2);
                }
                runner.metric("index cold 1e3: blocks found", static_cast<double>(index.liveCount()), "blocks");
                metricsOf(runner, "index cold 1e3", allocs);
            });
            ankerl::nanobench::doNotOptimizeAway(index);
        });
    }

    // BlockIndex cold build over every file of a corpus of about 1e5 lines.
    {
        heavy(5);
        Once once;
        runner.run("index cold build 1e5 lines", [&] {
            const Fixture& f = fixture1e5();
            once([&] {
                const std::size_t a0 = gAllocations, live0 = gLiveBytes;
                const BlockIndex index = f.lazyColdIndex();
                const std::size_t allocs = gAllocations - a0, live = gLiveBytes - live0;
                const std::size_t blocks = index.all().size();
                runner.metric("corpus 1e5: lines", static_cast<double>(f.corpus.stats.codeLines), "lines");
                runner.metric("corpus 1e5: code files", static_cast<double>(f.corpus.stats.codeFiles), "files");
                runner.metric("corpus 1e5: blocks (generator truth)", static_cast<double>(f.corpus.stats.blocks), "blocks");
                runner.metric("index cold 1e5: blocks found", static_cast<double>(blocks), "blocks");
                runner.metric("index cold 1e5: events", static_cast<double>(index.events().size()), "n");
                metricsOf(runner, "index cold 1e5", allocs);
                runner.metric("index cold 1e5: live heap bytes", static_cast<double>(live), "B", MetricKind::max);
                // The index holds no text (its source does), so the whole live heap is the index's: per block.
                runner.metric("index cold 1e5: live heap bytes per block", static_cast<double>(live) / static_cast<double>(blocks), "B/block", MetricKind::max);
            });
            const BlockIndex index = f.lazyColdIndex();
            ankerl::nanobench::doNotOptimizeAway(index);
        });
    }

    // BlockIndex incremental update: commits of an edit stream (1-4 edits to a few files each), kBatch per iteration so that one unusually large commit does not
    // dominate; the stream cycles after kCommits commits, and an epoch is whole laps (a later lap writes earlier texts back, which the index sees as changes like any other).
    {
        heavy(7);
        bench.minEpochIterations(kCommits / kBatch).batch(kBatch).unit("commit");   // an epoch is one whole lap of the stream: the same work every epoch
        Once once;
        runner.run("index incremental update, 1e5 lines, per commit", [&] {
            Incremental& inc = incremental();
            once([&] {
                BlockIndex copy = inc.index;
                const std::size_t events0 = copy.events().size(), a0 = gAllocations;
                std::size_t files = 0;
                for (const auto& commit : inc.commits) { applyCommit(copy, commit); files += commit.changes.size(); }
                runner.metric("incremental 100 commits: files changed", static_cast<double>(files), "files");
                runner.metric("incremental 100 commits: events", static_cast<double>(copy.events().size() - events0), "n");
                runner.metric("incremental 100 commits: live blocks after", static_cast<double>(copy.all().size()), "blocks");
                metricsOf(runner, "incremental 100 commits", gAllocations - a0);
            });
            for (std::size_t i = 0; i < kBatch; ++i)
            {
                applyCommit(inc.index, inc.commits[inc.next]);
                inc.next = (inc.next + 1) % inc.commits.size();
            }
        });
        bench.batch(1).unit("op");
    }

    // Warm resolve: ids and (path, line) pairs against a built index (built on first use, so a filtered run does not pay for it).
    {
        light();
        struct Warm
        {
            BlockIndex index = fixture1e5().coldIndex();
            std::vector<std::string> ids;
            Warm()
            {
                const auto all = index.all();
                for (std::size_t i = 0; i < all.size() && ids.size() < 1000; i += std::max<std::size_t>(1, all.size() / 1000)) ids.push_back(all[i]->id);
            }
        };
        static std::unique_ptr<Warm> warm;
        Once once;
        bench.batch(1000).unit("resolve");
        runner.run("index warm resolve and at, x1000", [&] {
            if (!warm) warm = std::make_unique<Warm>();
            once([&] {
                std::size_t found = 0;
                for (const auto& id : warm->ids) found += warm->index.resolve(id) != nullptr;
                runner.metric("warm resolve: ids sampled", static_cast<double>(warm->ids.size()), "n");
                runner.metric("warm resolve: ids resolved", static_cast<double>(found), "n");
            });
            std::size_t sum = 0;
            for (const auto& id : warm->ids)
            {
                const Block* b = warm->index.resolve(id);
                const Block* at = warm->index.at(std::string{b->path}, (b->first + b->last) / 2);
                sum += static_cast<std::size_t>(b->first) + (at ? 1U : 0U);
            }
            ankerl::nanobench::doNotOptimizeAway(sum);
        });
        bench.batch(1).unit("op");
    }

    // foldRegions over every file of one language of the 1e5 corpus, each paired with a hand-written scan of the same text (the environment controls).
    {
        heavy(11);
        bench.minEpochIterations(3);
        Once onceCpp, oncePy;
        runner.run("foldRegions C++ 1e5 lines, hand-written brace scan", [&] {
            std::size_t r = braceScan(fixture1e5());
            ankerl::nanobench::doNotOptimizeAway(r);
        });
        runner.run("foldRegions C++ 1e5 lines, foldRegions()", [&] {
            const Fixture& f = fixture1e5();
            std::size_t regions = 0;
            for (const auto& path : f.cppPaths) regions += foldRegionsFor(path, f.corpus.files.at(path), true).size();
            onceCpp([&] {
                runner.metric("foldRegions C++ 1e5: files", static_cast<double>(f.cppPaths.size()), "files");
                runner.metric("foldRegions C++ 1e5: regions", static_cast<double>(regions), "n");
            });
            ankerl::nanobench::doNotOptimizeAway(regions);
        });
        runner.run("foldRegions Python 1e5 lines, hand-written def scan", [&] {
            std::size_t r = defScan(fixture1e5());
            ankerl::nanobench::doNotOptimizeAway(r);
        });
        runner.run("foldRegions Python 1e5 lines, foldRegions()", [&] {
            const Fixture& f = fixture1e5();
            std::size_t regions = 0;
            for (const auto& path : f.pyPaths) regions += foldRegionsFor(path, f.corpus.files.at(path), true).size();
            oncePy([&] {
                runner.metric("foldRegions Python 1e5: files", static_cast<double>(f.pyPaths.size()), "files");
                runner.metric("foldRegions Python 1e5: regions", static_cast<double>(regions), "n");
            });
            ankerl::nanobench::doNotOptimizeAway(regions);
        });
    }

    // The same calls against the parse they are built on: what lies above it is ours (the scans above are the environment's controls, not a bar a parser
    // could meet).
    {
        heavy(11);
        bench.minEpochIterations(3);
        const auto parseAll = [](const std::vector<std::string>& paths, const TSLanguage* language) {
            const Fixture& f = fixture1e5();
            std::size_t nodes = 0;
            for (const auto& path : paths)
            {
                const auto tree = detail::syntax::parse(detail::syntax::parserFor(language).get(), f.corpus.files.at(path));
                nodes += ts_node_named_child_count(ts_tree_root_node(tree.get()));
            }
            return nodes;
        };
        const auto foldAll = [](const std::vector<std::string>& paths) {
            const Fixture& f = fixture1e5();
            std::size_t regions = 0;
            for (const auto& path : paths) regions += foldRegionsFor(path, f.corpus.files.at(path), true).size();
            return regions;
        };
        runner.run("foldRegions over the parser C++ 1e5 lines, hand-written tree-sitter parse",
                   [&] { ankerl::nanobench::doNotOptimizeAway(parseAll(fixture1e5().cppPaths, tree_sitter_cpp())); });
        runner.run("foldRegions over the parser C++ 1e5 lines, foldRegions()", [&] { ankerl::nanobench::doNotOptimizeAway(foldAll(fixture1e5().cppPaths)); });
        runner.run("foldRegions over the parser Python 1e5 lines, hand-written tree-sitter parse",
                   [&] { ankerl::nanobench::doNotOptimizeAway(parseAll(fixture1e5().pyPaths, tree_sitter_python())); });
        runner.run("foldRegions over the parser Python 1e5 lines, foldRegions()", [&] { ankerl::nanobench::doNotOptimizeAway(foldAll(fixture1e5().pyPaths)); });
    }

    // The marker reader and the region view over the C++ files of the 1e5 corpus as one page, each file its own region.
    {
        heavy(11);
        bench.minEpochIterations(3);
        const auto page = [] {
            static const std::string text = [] {
                const Fixture& f = fixture1e5();
                std::string out;
                std::size_t k = 0;
                for (const auto& path : f.cppPaths) {
                    out += "// #region f" + std::to_string(k++) + "\n" + f.corpus.files.at(path);
                    if (!out.ends_with('\n')) out += '\n';
                    out += "// #endregion\n";
                }
                return out;
            }();
            return &text;
        };
        runner.run("marker read, 1e5 C++ lines in regions", [&] {
            const Outline o = nestInMarkerRegions({}, *page(), "page.cpp");
            ankerl::nanobench::doNotOptimizeAway(o.nodes.size());
        });
        runner.run("fold view, 1e5 C++ lines in regions, one open", [&] {
            const std::vector<std::string> open{"f1"};
            const std::string view = renderFoldView(foldText("page.cpp", *page(), {FoldLevel::declarations, openNamed("page.cpp", *page(), open)}));
            ankerl::nanobench::doNotOptimizeAway(view.size());
        });
    }

    {
        heavy(11);
        bench.minEpochIterations(3);
        const ViewFileKey file{"game", "pin", "geometry.cpp"};
        const std::vector<ViewSpan> a{{file, 1, 64, FoldLevel::full}};
        const std::vector<ViewSpan> b{{file, 8, 16, FoldLevel::names}};
        runner.run("saved view primitive, additive and ordered detail", [&] {
            const auto result = combineViewSpans(a, b, ViewSetOp::overlay);
            ankerl::nanobench::doNotOptimizeAway(result.data());
        });
        std::vector<ViewStackLayer> layers(65);
        std::vector<ViewSpan> baseline;
        for (int i = 0; i < 64; ++i) {
            for (int j = 0; j < 128; ++j) {
                const int line = (i * 128 + j) * 3 + 1;
                const ViewSpan span{file, line, line + 1, FoldLevel::full};
                layers[static_cast<std::size_t>(i)].selection.push_back(span);
                baseline.push_back(span);
            }
        }
        layers.back().exclude = layers.front().selection;
        const auto effective = stackViewSpans(layers);
        Once stackMetrics;
        // The least that gives the same spans from this input (one file): sort every span's two ends as integers, then one pass with the open priorities as bits.
        const auto bySweep = [&] {
            struct End { std::uint32_t line, priority; bool open; FoldLevel level; };
            std::vector<End> ends;
            ends.reserve(2 * (baseline.size() + layers.back().exclude.size()));
            for (std::uint32_t i = 0; i < layers.size(); ++i) {
                const auto add = [&](const std::vector<ViewSpan>& spans, std::uint32_t priority) {
                    for (const ViewSpan& span : spans) {
                        ends.push_back({static_cast<std::uint32_t>(span.first), priority, true, span.level});
                        ends.push_back({static_cast<std::uint32_t>(span.last + 1), priority, false, span.level});
                    }
                };
                add(layers[i].exclude, i * 2);
                add(layers[i].selection, i * 2 + 1);
            }
            std::ranges::sort(ends, [](const End& x, const End& y) { return x.line != y.line ? x.line < y.line : x.open < y.open; });
            std::bitset<130> open;
            std::array<FoldLevel, 130> levels{};
            std::vector<ViewSpan> out;
            for (std::size_t i = 0; i + 1 < ends.size(); ++i) {
                open.set(ends[i].priority, ends[i].open);
                if (ends[i].open) levels[ends[i].priority] = ends[i].level;
                if (ends[i].line == ends[i + 1].line) continue;
                std::size_t top = open.size();
                while (top > 0 && !open.test(top - 1)) --top;
                if (top == 0 || (top - 1) % 2 == 0) continue;   // nothing, or an exclusion, wins
                const int first = static_cast<int>(ends[i].line), last = static_cast<int>(ends[i + 1].line) - 1;
                if (!out.empty() && out.back().last + 1 == first && out.back().level == levels[top - 1]) out.back().last = last;
                else out.push_back({file, first, last, levels[top - 1]});
            }
            return out;
        };
        if (bySweep() != effective) { std::println(stderr, "the saved view stack's reference disagrees with stackViewSpans"); std::exit(1); }
        runner.run("saved view stack, hand-written sort and sweep of the same ends", [&] {
            const auto result = bySweep();
            ankerl::nanobench::doNotOptimizeAway(result.data());
        });
        runner.run("saved view stack, 64 layers and 8192 spans", [&] {
            const auto result = stackViewSpans(layers);
            ankerl::nanobench::doNotOptimizeAway(result.data());
            stackMetrics([&] { runner.metric("saved view stack: retained spans", static_cast<double>(result.size()), "n"); });
        });
        Once deltaMetrics;
        runner.run("saved view delta, sparse removal from 8192 spans", [&] {
            const auto result = compareViewSpans(baseline, effective);
            ankerl::nanobench::doNotOptimizeAway(result.data());
            deltaMetrics([&] { runner.metric("saved view delta: changed spans", static_cast<double>(result.size()), "n"); });
        });
    }

    // Separate source planning and allocation-free byte counting on the same pinned language mix.
    {
        heavy(11);
        bench.minEpochIterations(3);
        const auto refs = []() -> const std::vector<FileRef>& {
            static const auto files = [] {
                std::vector<FileRef> paths;
                const auto& fixture = fixture1e5();
                for (const auto& path : fixture.cppPaths) paths.push_back({kWorktreeRevision, path});
                for (const auto& path : fixture.pyPaths) paths.push_back({kWorktreeRevision, path});
                return paths;
            }();
            return files;
        };
        runner.run("fold view, 1e5 lines, plan pinned files", [&] {
            const MemorySource source(fixture1e5().corpus.files);
            const auto views = foldView(source, refs());
            ankerl::nanobench::doNotOptimizeAway(views.data());
        });
        runner.run("fold view, 1e5 lines, count rendered bytes", [&] {
            static const auto views = foldView(MemorySource(fixture1e5().corpus.files), refs());
            std::size_t bytes = 0;
            for (const auto& file : views) bytes += foldViewCost(file.view);
            ankerl::nanobench::doNotOptimizeAway(bytes);
        });
    }

    {
        heavy(11);
        bench.minEpochIterations(3);
        Once budgetMetrics;
        runner.run("fold view, 1e3 files, fit a requested range", [&] {
            static const auto fixture = [] {
                MemorySource::Files files;
                std::vector<FileRef> refs;
                std::string text;
                for (int line = 0; line < 100; ++line) text += "a visible line with source context\n";
                for (int index = 0; index < 1000; ++index) {
                    auto path = "workspace/file-" + std::to_string(index) + ".txt";
                    refs.push_back({kWorktreeRevision, path});
                    files.emplace(std::move(path), text);
                }
                return std::pair(std::move(files), std::move(refs));
            }();
            const auto& [files, refs] = fixture;
            const MemorySource source(files);
            FoldSpec spec{FoldLevel::full, {{refs.back().path, "55-60", FoldRequestKind::revealRange, {}}}};
            spec.workspaceBudget = 48 * 1024;
            spec.textOptions.format = FoldTextFormat::ranges;
            FoldBudgetAudit audit;
            const auto views = foldView(source, refs, spec, &audit);
            budgetMetrics([&] {
                const auto kept = std::ranges::count_if(views.back().view.rows, [](const auto& row) {
                    return row.kind == FoldRowKind::source && row.number >= 55 && row.number <= 60;
                });
                runner.metric("fold workspace budget: source rows examined", static_cast<double>(audit.rowsExamined), "n");
                runner.metric("fold workspace budget: candidates", static_cast<double>(audit.candidates), "n");
                runner.metric("fold workspace budget: content bytes", static_cast<double>(audit.finalBytes), "B");
                runner.metric("fold workspace budget: requested rows retained", static_cast<double>(kept), "n");
            });
            ankerl::nanobench::doNotOptimizeAway(views.data());
        });
    }

    // applyReply: a canvas of five corpus files (copied each iteration, so the copy is in the time), a reply of N single-line replaceLines operations.
    for (const int ops : {1, 10, 50})
    {
        light();
        bench.minEpochIterations(5);
        Once once;
        const std::string name = "applyReply " + std::to_string(ops) + " ops";
        runner.run(name.c_str(), [&, ops] {
            Replies& r = replies();
            once([&] {
                Canvas canvas = r.canvas;
                ApplyOptions options;
                options.allowed = r.allowed;
                options.by = "bench";
                const std::size_t a0 = gAllocations;
                const auto applied = applyReply(canvas, r.byOps.at(ops), options);
                const std::string prefix = "applyReply " + std::to_string(ops) + " ops";
                metricsOf(runner, prefix, gAllocations - a0);
                runner.metric((prefix + ": applied").c_str(), applied ? 1.0 : 0.0, "bool");
                runner.metric((prefix + ": log entries").c_str(), static_cast<double>(canvas.log().size()), "n");
            });
            Canvas canvas = r.canvas;
            ApplyOptions options;
            options.allowed = r.allowed;
            options.by = "bench";
            auto applied = applyReply(canvas, r.byOps.at(ops), options);
            ankerl::nanobench::doNotOptimizeAway(applied);
        });
    }

    // applyReply as the canvas grows: one single-line operation on a file with this many revisions behind it or this many files beside it, rewound each time.
    // The reference is a copy of the file, the least an accepted edit that keeps whole revisions can do.
    for (const auto& [depth, width] : {std::pair{10, 1}, std::pair{1000, 1}, std::pair{10, 1000}})
    {
        light();
        bench.minEpochIterations(5);
        const std::string group = width == 1 ? "applyReply 1 op over " + std::to_string(depth) + " revisions, "
                                             : "applyReply 1 op beside " + std::to_string(width) + " files, ";
        runner.run((group + "hand-written copy of the file").c_str(), [&, depth, width] {
            Deep& h = history(depth, width);
            std::string copy = h.canvas.text(h.path);
            ankerl::nanobench::doNotOptimizeAway(copy);
        });
        runner.run((group + "applyReply()").c_str(), [&, depth, width] {
            Deep& h = history(depth, width);
            const Canvas::Mark mark = h.canvas.mark();
            auto applied = applyReply(h.canvas, h.reply, h.options);
            ankerl::nanobench::doNotOptimizeAway(applied);
            h.canvas.rewind(mark);
        });
    }

    {
        light();
        bench.minEpochIterations(5);
        runner.run("applyReply 1 SEARCH beside 1000 files, hand-written copy of the file", [&] {
            Deep& h = history(10, 1000);
            std::string copy = h.canvas.text(h.path);
            ankerl::nanobench::doNotOptimizeAway(copy);
        });
        runner.run("applyReply 1 SEARCH beside 1000 files, applyReply()", [&] {
            Deep& h = history(10, 1000);
            const Canvas::Mark mark = h.canvas.mark();
            auto applied = applyReply(h.canvas, h.search, h.options);
            ankerl::nanobench::doNotOptimizeAway(applied);
            h.canvas.rewind(mark);
        });
    }

    // The stream guard: a reply of 1000 lines of corpus code as one whole file, arriving 64 bytes at a time and judged after every piece. The reference is
    // the least that finds a loop: each complete line's hash compared with the 80 before it, the run of equal ones counted for each distance.
    {
        light();
        const auto reply = [] {
            static const std::string text = [] {
                const Fixture& f = fixture1e5();
                std::string out = "=== FILE: new.cpp ===\n";
                for (const auto& path : f.cppPaths) {
                    out += f.corpus.files.at(path);
                    if (std::ranges::count(out, '\n') >= 1000) break;
                }
                return out;
            }();
            return &text;
        };
        const auto pieces = [reply](auto&& take) {
            const std::string_view text = *reply();
            for (std::size_t at = 0; at < text.size(); at += 64) take(text.substr(at, 64));
        };
        runner.run("stream guard, 1000 lines in 64 B pieces, hand-written cycle count", [&] {
            std::string partial;
            std::array<std::size_t, 128> recent{};
            std::array<std::uint32_t, 81> periodic{};
            std::size_t lines = 0;
            pieces([&](std::string_view piece) {
                partial += piece;
                std::size_t from = 0;
                for (std::size_t nl = partial.find('\n'); nl != std::string::npos; from = nl + 1, nl = partial.find('\n', from)) {
                    const std::size_t hash = std::hash<std::string_view>{}(std::string_view{partial}.substr(from, nl - from));
                    for (std::size_t k = 1; k <= 80 && k <= lines; ++k) periodic[k] = recent[(lines - k) % recent.size()] == hash ? periodic[k] + 1 : 0;
                    recent[lines++ % recent.size()] = hash;
                }
                partial.erase(0, from);
                ankerl::nanobench::doNotOptimizeAway(periodic.data());
            });
        });
        const std::map<std::string, std::string> drafts;
        runner.run("stream guard, 1000 lines in 64 B pieces, RunawayGuard", [&] {
            RunawayGuard guard(drafts);
            pieces([&](std::string_view piece) { ankerl::nanobench::doNotOptimizeAway(guard.take(piece).kind.size()); });
        });
    }

    // layeredJson: one turn, and eight turns written per-turn (events from the previous snapshot on, each text once by content id).
    {
        heavy(7);
        Once once;
        runner.run("layeredJson 1 turn 2e4 lines", [&] {
            Turns& t = turns2e4();
            once([&] {
                const std::size_t a0 = gAllocations;
                SnapshotSpec spec = t.specs[0];
                const std::string out = layeredJson(spec, t.indexes[0]);
                metricsOf(runner, "layeredJson 1 turn 2e4", gAllocations - a0);
                runner.metric("layeredJson 1 turn 2e4: output bytes", static_cast<double>(out.size()), "B");
                runner.metric("layeredJson 1 turn 2e4: files", static_cast<double>(t.specs[0].files.size()), "files");
                runner.metric("layeredJson 1 turn 2e4: blocks", static_cast<double>(t.indexes[0].all().size()), "blocks");
            });
            auto out = layeredJson(t.specs[0], t.indexes[0]);
            ankerl::nanobench::doNotOptimizeAway(out);
        });
        Once once8a;
        runner.run("layeredJson 8 turns 2e4 lines, per-turn events and texts by id", [&] {
            Turns& t = turns2e4();
            once8a([&] {
                const std::size_t a0 = gAllocations;
                const std::size_t bytes = allTurnsBytes(t);
                metricsOf(runner, "layeredJson 8 turns 2e4 per-turn", gAllocations - a0);
                runner.metric("layeredJson 8 turns 2e4: bytes, per-turn events, texts by id", static_cast<double>(bytes), "B");
                runner.metric("layeredJson 8 turns 2e4: files changed over the turns", static_cast<double>(t.filesChanged), "files");
            });
            auto bytes = allTurnsBytes(t);
            ankerl::nanobench::doNotOptimizeAway(bytes);
        });
    }

    // None of the novel functions revives a retired block. Each update mutates the index, so time the index copy separately as a control.
    const std::pair<std::string_view, Revive& (*)()> reviveFixtures[] = {
        {"1e3", revive1e3}, {"1e4", revive1e4}, {"1e5", revive1e5}
    };
    for (const auto& [scale, rv] : reviveFixtures)
    {
        heavy(scale == "1e5" ? 5 : 7);
        Once once;
        const std::string label = std::string(scale) + " lines";
        const std::string copyName = "revive scan " + label + ", copy of the retired index only";
        const std::string scanName = "revive scan " + label + ", update of a file of novel blocks";
        runner.run(copyName.c_str(), [&] {
            BlockIndex copy = rv().index;
            ankerl::nanobench::doNotOptimizeAway(copy);
        });
        runner.run(scanName.c_str(), [&] {
            Revive& r = rv();
            once([&] {
                BlockIndex copy = r.index;
                const std::size_t events0 = copy.events().size(), a0 = gAllocations;
                copy.update(r.novelPath, r.novelText);
                const std::string prefix = std::string("revive scan ") + std::string(scale);
                runner.metric((prefix + ": retired blocks").c_str(), static_cast<double>(r.retired), "blocks");
                runner.metric((prefix + ": novel blocks indexed").c_str(), static_cast<double>(r.novelBlocks), "blocks");
                runner.metric((prefix + ": events from the update").c_str(), static_cast<double>(copy.events().size() - events0), "n");
                metricsOf(runner, prefix, gAllocations - a0);
            });
            BlockIndex copy = r.index;
            copy.update(r.novelPath, r.novelText);
            ankerl::nanobench::doNotOptimizeAway(copy);
        });
    }
    light();

    historyBenchmarks(runner);   // bench_history.cpp (G1): the revision index
    gitBenchmarks(runner);       // bench_git.cpp: what the app asks git, per backend
    rooflineBenchmarks(runner);  // bench_roofline.cpp: this host's own limits
    runStoreBenchmarks(runner, gAllocations, gLiveBytes);
    runClaimsBenchmarks(runner, gAllocations, gLiveBytes);
    runInboxBenchmarks(runner, gAllocations, gLiveBytes);
    runResolverBenchmarks(runner, gAllocations, gLiveBytes);
    runQueryBenchmarks(runner, gAllocations, gLiveBytes);
    runSessionBenchmarks(runner, gAllocations, gLiveBytes);
    binaryBenchmarks(runner);
    nativeProtocolBenchmarks(runner);
    runOutlinerBenchmarks(runner);

    return runner.finish();
}

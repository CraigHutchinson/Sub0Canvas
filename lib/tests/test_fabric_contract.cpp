// Sub0Canvas against Sub0Fabric's shared contracts (docs/CONTRACTS.md there): the canvas-event-1, frontier-1 and writer-name vectors, and the log contract
// (`checkLogContract`, clauses L0 to L9) run on the core's MemoryLog and on the git-ref store. Fabric is a dependency of this test alone: its contract
// header, its vectors and its pure layer. The adapters below only translate types; they add no behaviour a clause could pass on.
#include "sub0platform/testing/check.hpp"
#include "git_ref_log.hpp"
#include "temp_repo.hpp"
#include "sub0canvas/event.hpp"
#include "sub0canvas/frontier.hpp"

#include "sub0fabric/testing/log_contract.hpp"

#include <cstdint>
#include <simdjson.h>

#include <filesystem>
#include <memory>
#include <print>
#include <string>

using namespace sub0canvas;

namespace {

Event toEvent(const sub0fabric::Record& r)
{
    return {r.kind, {r.writer.ns, r.writer.writer}, r.lamport, r.subject, r.time, r.payload, r.extra};
}

sub0fabric::Record toRecord(const Event& e, std::uint64_t position)
{
    sub0fabric::Record r;
    r.kind = e.kind;
    r.writer = {e.writer.ns, e.writer.writer};
    r.lamport = e.lamport;
    r.subject = e.subject;
    r.time = e.time;
    r.payload = e.payload;
    r.extra = e.extra;
    r.seq = position;
    return r;
}

/// The batch as events of `writer`'s stream: a record that names no writer is that writer's; one that names another stays another's.
std::vector<Event> eventsOf(const sub0fabric::WriterId& writer, std::span<sub0fabric::Record> batch)
{
    std::vector<Event> out;
    for (sub0fabric::Record r : batch) {
        if (r.writer == sub0fabric::WriterId{}) r.writer = writer;
        out.push_back(toEvent(r));
    }
    return out;
}

/// The core's MemoryLog in the contract's shape: a log of positions, read with a position per writer. MemoryLog itself reports no refusal, so the adapter holds
/// the one rule a backend needs before appending (a batch is of one writer).
class MemoryBackend
{
public:
    std::expected<void, std::string> append(const sub0fabric::WriterId& writer, std::span<sub0fabric::Record> batch)
    {
        const std::vector<Event> events = eventsOf(writer, batch);
        for (const Event& e : events)
            if (e.writer != WriterId{writer.ns, writer.writer}) return std::unexpected("another writer's event");
        for (const Event& e : events) log_.append(e);
        return {};
    }
    std::expected<std::vector<sub0fabric::Record>, std::string> read(const sub0fabric::Cursor& cursor)
    {
        std::map<WriterId, std::uint64_t> held;
        std::vector<std::pair<Event, std::uint64_t>> found;
        for (const Event& e : log_.since(0)) {
            const std::uint64_t position = ++held[e.writer];
            if (position > cursor.position({e.writer.ns, e.writer.writer})) found.emplace_back(e, position);
        }
        for (const auto& [writer, position] : cursor.positions()) {
            const auto it = held.find({writer.ns, writer.writer});
            if (it == held.end() || position > it->second) return std::unexpected("cursor is ahead of the store");
        }
        std::ranges::stable_sort(found, [](const auto& a, const auto& b) { return eventOrder(a.first, b.first) < 0; });
        std::vector<sub0fabric::Record> out;
        for (const auto& [e, position] : found) out.push_back(toRecord(e, position));
        return out;
    }
    void reopen() {}

private:
    MemoryLog log_;
};

class RefBackend
{
public:
    RefBackend(std::string repo, std::string prefix) : repo_(std::move(repo)), prefix_(std::move(prefix)), log_(std::make_unique<app::GitRefLog>(repo_, prefix_)) {}
    std::expected<void, std::string> append(const sub0fabric::WriterId& writer, std::span<sub0fabric::Record> batch)
    {
        return log_->append({writer.ns, writer.writer}, eventsOf(writer, batch));
    }
    std::expected<std::vector<sub0fabric::Record>, std::string> read(const sub0fabric::Cursor& cursor)
    {
        app::StreamCursor positions;
        for (const auto& [writer, position] : cursor.positions()) positions[{writer.ns, writer.writer}] = position;
        const auto records = log_->read(positions);
        if (!records) return std::unexpected(records.error());
        std::vector<sub0fabric::Record> out;
        for (const app::StreamRecord& r : *records) out.push_back(toRecord(r.event, r.position));
        return out;
    }
    void reopen() { log_ = std::make_unique<app::GitRefLog>(repo_, prefix_); }

private:
    std::string repo_, prefix_;
    std::unique_ptr<app::GitRefLog> log_;
};

simdjson::padded_string vectors(const char* name)
{
    auto text = simdjson::padded_string::load(std::string{SUB0FABRIC_CONFORMANCE_DIR} + "/" + name);
    if (text.error() != simdjson::SUCCESS) {
        std::println(stderr, "cannot read {}", name);
        std::exit(2);
    }
    return std::move(text).value();
}

std::string str(simdjson::dom::element e) { return std::string{std::string_view{e.get_string().value()}}; }

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    simdjson::dom::parser parser;
    {   // canvas-event-1: the core's own codec
        const auto bytes = vectors("canvas-event-1.json");
        const simdjson::dom::element doc = parser.parse(bytes);
        const auto rewrite = [](const std::string& in) {
            const auto e = parseEvent(in);
            return e ? eventJson(*e) : "refused: " + e.error();
        };
        std::size_t cases = 0;
        for (const simdjson::dom::element line : doc["same"].get_array()) { CHECK_EQ(rewrite(str(line)), str(line)); ++cases; }
        for (const simdjson::dom::element pair : doc["rewritten"].get_array()) { CHECK_EQ(rewrite(str(pair.at(0).value())), str(pair.at(1).value())); ++cases; }
        for (const simdjson::dom::element line : doc["refused"].get_array()) { CHECK(!parseEvent(str(line)).has_value()); ++cases; }
        CHECK_EQ(cases, std::size_t{13});
    }
    {   // frontier-1: join in either order, covers, and what is not a frontier
        const auto bytes = vectors("frontier-1.json");
        const simdjson::dom::element doc = parser.parse(bytes);
        for (const simdjson::dom::element c : doc["join"].get_array()) {
            const auto a = Frontier::fromJson(str(c["a"].value())), b = Frontier::fromJson(str(c["b"].value()));
            CHECK(a.has_value() && b.has_value());
            if (!a || !b) continue;
            Frontier ab = *a, ba = *b;
            ab.join(*b);
            ba.join(*a);
            CHECK_EQ(ab.toJson(), str(c["result"].value()));
            CHECK_EQ(ba.toJson(), str(c["result"].value()));
        }
        const auto f = Frontier::fromJson(str(doc["covers"]["frontier"].value()));
        CHECK(f.has_value());
        for (const simdjson::dom::element c : doc["covers"]["cases"].get_array()) {
            Event e;
            e.writer = {str(c["namespace"].value()), str(c["writer"].value())};
            e.lamport = c["lamport"].get_uint64().value();
            const bool covered = c["covered"].get_bool().value();   // a copy: CHECK_EQ binds references, and value() answers into a temporary
            CHECK_EQ(f->covers(e), covered);
        }
        for (const simdjson::dom::element text : doc["refused"].get_array()) CHECK(!Frontier::fromJson(str(text)).has_value());
    }
    {   // writer names (contract section 5)
        const auto bytes = vectors("writer-names.json");
        const simdjson::dom::element doc = parser.parse(bytes);
        for (const simdjson::dom::element pair : doc["names"].get_array()) CHECK_EQ(app::encodeRefName(str(pair.at(0).value())), str(pair.at(1).value()));
    }
    {   // the log contract, L0 to L9
        const auto report = [](const char* backend, const std::vector<std::string>& broken) {
            for (const std::string& clause : broken) std::println(stderr, "{}: {}", backend, clause);
            CHECK_EQ(broken.size(), std::size_t{0});
        };
        report("MemoryLog", sub0fabric::testing::checkLogContract([] { return MemoryBackend{}; }));
        const testsupport::TempRepo repo(argv[1]);
        int store = 0;
        report("git-ref log", sub0fabric::testing::checkLogContract(
                                  [&] { return RefBackend{repo.path(), "refs/contract/s" + std::to_string(++store)}; }));
    }
    return finish();
}

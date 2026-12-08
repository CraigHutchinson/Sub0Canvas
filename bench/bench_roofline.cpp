// This host's own limits, measured in the run that judges against them (docs/TESTING.md "Performance"): what moving and searching bytes costs, and what one
// message each way over loopback costs. A row's roofline is its bytes or its round trips against these.
#include "bench_runner.hpp"

#include "sub0platform/net.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <print>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr std::size_t kBytes = std::size_t{64} << 20;   ///< far past every cache of a desktop core
constexpr std::size_t kMessage = 1024;

void require(bool ok, const char* what)
{
    if (ok) return;
    std::println(stderr, "roofline benchmark: {}", what);
    std::exit(2);
}

/// Two buffers of `kBytes`, the first with no newline in it.
struct Buffers
{
    std::vector<char> from = std::vector<char>(kBytes, 'x');
    std::vector<char> to = std::vector<char>(kBytes, 'y');
};

Buffers& buffers()
{
    static Buffers held;
    return held;
}

/// A connection to a thread of this process that sends back what it is sent.
class Echo
{
public:
    Echo()
    {
        auto listener = sub0platform::listenLoopback(0);
        require(listener.has_value(), "listen on loopback");
        auto connected = sub0platform::connectTcp("127.0.0.1", listener->port());
        require(connected.has_value(), "connect to loopback");
        auto accepted = listener->accept();
        require(accepted.has_value() && accepted->has_value(), "accept");
        here_ = std::move(*connected);
        server_ = std::thread([there = std::move(**accepted)]() mutable {
            char buffer[kMessage];
            for (;;) {
                const auto got = there.readSome(buffer, sizeof buffer);
                if (!got || !*got || **got == 0) return;
                if (!there.writeAll({buffer, **got})) return;
            }
        });
    }
    ~Echo()
    {
        here_ = {};   // the thread's read ends
        server_.join();
    }
    Echo(const Echo&) = delete;
    Echo& operator=(const Echo&) = delete;

    std::size_t roundTrip()
    {
        require(here_.writeAll(message_).has_value(), "send");
        char buffer[kMessage];
        std::size_t got = 0;
        while (got < message_.size()) {
            const auto read = here_.readSome(buffer, sizeof buffer);
            require(read.has_value() && read->has_value() && **read > 0, "receive");
            got += **read;
        }
        return got;
    }

private:
    sub0platform::SocketStream here_;
    std::thread server_;
    std::string message_ = std::string(kMessage, 'm');
};

Echo& echo()
{
    static Echo held;
    return held;
}

}  // namespace

void rooflineBenchmarks(sub0bench::BenchRunner& runner)
{
    runner.bench().warmup(1).epochs(7).minEpochIterations(3);
    const auto row = [&](const char* name, auto&& ready, auto&& body) {
        runner.setup(name, ready);
        runner.run(name, body);
    };
    row("roofline copy 64 MiB, memcpy", [] { (void)buffers(); }, [] {
        Buffers& held = buffers();
        std::memcpy(held.to.data(), held.from.data(), kBytes);
        ankerl::nanobench::doNotOptimizeAway(held.to.data());
    });
    row("roofline search 64 MiB, memchr", [] { (void)buffers(); }, [] {
        ankerl::nanobench::doNotOptimizeAway(std::memchr(buffers().from.data(), '\n', kBytes));
    });
    row("roofline loopback round trip, 1 KiB each way", [] { (void)echo(); }, [] { ankerl::nanobench::doNotOptimizeAway(echo().roundTrip()); });
}

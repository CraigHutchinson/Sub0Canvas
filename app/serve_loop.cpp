// The server's transport (serve_loop.hpp).
#include "serve_loop.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace sub0canvas::io {

namespace {

constexpr std::size_t kWaiting = 64;
constexpr std::size_t kWaitingBytes = 16 * 1024 * 1024;

struct Waiting
{
    std::size_t number;
    std::string lane, line;
};

/// What the reader hands the workers.
struct Queue
{
    std::mutex mutex;
    std::condition_variable work, room;
    std::deque<Waiting> waiting;
    std::set<std::string> busy;   ///< the lanes a worker holds
    std::size_t bytes = 0;
    bool ended = false;

    [[nodiscard]] std::deque<Waiting>::iterator next()
    {
        // The first of its lane that is free: those behind it in the same lane stay behind it.
        return std::ranges::find_if(waiting, [this](const Waiting& w) { return w.lane.empty() || !busy.contains(w.lane); });
    }
};

void answerFrom(Queue& queue, std::ostream& output, std::mutex& writing, ServeHost& host)
{
    std::unique_lock lock(queue.mutex);
    for (;;) {
        queue.work.wait(lock, [&] { return queue.next() != queue.waiting.end() || (queue.ended && queue.waiting.empty()); });
        const auto at = queue.next();
        if (at == queue.waiting.end()) return;
        const Waiting taken = std::move(*at);
        queue.waiting.erase(at);
        queue.bytes -= taken.line.size();
        if (!taken.lane.empty()) queue.busy.insert(taken.lane);
        queue.room.notify_one();
        lock.unlock();
        const std::string answer = host.handle(taken.line);
        {
            const std::scoped_lock out(writing);
            output << taken.number << ' ' << answer << '\n' << std::flush;
        }
        lock.lock();
        if (!taken.lane.empty()) queue.busy.erase(taken.lane);
        queue.work.notify_all();   // a lane came free, or this was the last
    }
}

/// Restores what the stream was tied to, however the loop is left.
struct Untied
{
    explicit Untied(std::istream& stream) : input(stream), tied(stream.tie(nullptr)) {}
    ~Untied() { input.tie(tied); }
    Untied(const Untied&) = delete;
    Untied& operator=(const Untied&) = delete;
    std::istream& input;
    std::ostream* tied;
};

/// Tells the workers that nothing more will come, also when reading threw: they would otherwise wait for ever, and joining them with it.
struct Ending
{
    Queue& queue;
    ~Ending()
    {
        {
            const std::scoped_lock lock(queue.mutex);
            queue.ended = true;
        }
        queue.work.notify_all();
    }
};

}  // namespace

void serveLoop(std::istream& input, std::ostream& output, ServeHost& host, unsigned workers)
{
    std::string line;
    if (workers == 0) {
        while (readRequestLine(input, line, host.maxRequestBytes())) output << host.handle(line) << '\n' << std::flush;
        return;
    }
    // `std::cin` flushes `std::cout` before it reads, which would be a write of the reading thread's beside a worker's.
    const Untied untied(input);
    Queue queue;
    std::mutex writing;
    std::vector<std::jthread> pool;
    pool.reserve(workers);
    const Ending ending{queue};   // destroyed before `pool`, whose destruction joins the workers once they have answered everything read
    for (unsigned i = 0; i < workers; ++i) pool.emplace_back([&] { answerFrom(queue, output, writing, host); });
    for (std::size_t number = 1; readRequestLine(input, line, host.maxRequestBytes()); ++number) {
        Waiting request{number, host.laneOf(line), line};
        std::unique_lock lock(queue.mutex);
        queue.room.wait(lock, [&] { return queue.waiting.size() < kWaiting && queue.bytes < kWaitingBytes; });
        queue.bytes += request.line.size();
        queue.waiting.push_back(std::move(request));
        queue.work.notify_one();
    }
}

}  // namespace sub0canvas::io

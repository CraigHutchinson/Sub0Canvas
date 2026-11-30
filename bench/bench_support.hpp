#pragma once
// What the benchmark files share.

namespace benchsupport {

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

#pragma once
// The standard-input transport of the server (docs/QUERY.md section 10): one request per line until the input ends.
#include "serve_host.hpp"

#include <istream>
#include <ostream>

namespace sub0canvas::io {

/// With no workers each request is answered before the next is read, one answer line each, in order.
///
/// With `workers`, a slow request does not hold those behind it: each answer is written when it is ready, as `<n> <answer>`, where n counts the request
/// lines from 1. Requests of one lane (`ServeHost::laneOf`) run in the order read, one at a time; between lanes there is no order, so a client that needs
/// one request done before another of a different lane (a `query-1` before the `view.close` of its view) waits for the first answer. At most 64 requests
/// and 16 MiB of them wait; past that nothing more is read until one is taken.
void serveLoop(std::istream& input, std::ostream& output, ServeHost& host, unsigned workers = 0);

}  // namespace sub0canvas::io
